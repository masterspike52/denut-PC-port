#include "online/content.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <concepts>
#include <cstring>
#include <mutex>
#include <string_view>
#include <utility>

#include "net/tcp.h"
#include "online/service.h"
#include "xam/xam.h"

namespace online::content
{
namespace
{
constexpr uint32_t kTimeLimit = 15'000;
constexpr size_t kLargestAnswer = 16 << 20;
constexpr uint32_t kLargestFile = 4 << 20; // which the server takes
constexpr uint32_t kChunk = 128 << 10;
constexpr uint32_t kLargestBlob = 0x19000; // that the game has room for
constexpr uint32_t kMostAtOnce = 100;

constexpr const char* kItems = "SearchableContent";
constexpr const char* kAnyItem = "Content";

// The server's own searches.
constexpr int32_t kPhotoQuery = 1;
constexpr int32_t kReplayInboxQuery = 3;
constexpr int32_t kBlueprintInboxQuery = 4;
constexpr int32_t kReplayPlayerParam = 10;
constexpr int32_t kBlueprintPlayerParam = 12;

// Numbers and texts as the server has them, big-endian and with their length before them.
class Writer
{
public:
    template <std::unsigned_integral Number>
    void Unsigned(Number number)
    {
        for (int shift = static_cast<int>(sizeof(Number)) * 8 - 8; shift >= 0; shift -= 8)
            m_bytes += static_cast<char>(number >> shift & 0xFF);
    }
    void Int(int32_t number) { Unsigned(static_cast<uint32_t>(number)); }
    void Block(const void* data, size_t size)
    {
        Unsigned(static_cast<uint32_t>(size));
        m_bytes.append(static_cast<const char*>(data), size);
    }
    void Text(std::string_view text) { Block(text.data(), text.size()); }
    template <typename Item, typename Write>
    void Array(const std::vector<Item>& items, Write&& write)
    {
        Unsigned(static_cast<uint32_t>(items.size()));
        for (const Item& item : items)
            write(item);
    }
    const std::string& Bytes() const { return m_bytes; }

private:
    std::string m_bytes;
};

// Gives zeros from where the answer ends too early on.
class Reader
{
public:
    explicit Reader(std::string_view bytes) : m_left(bytes) {}

    template <std::unsigned_integral Number>
    Number Unsigned()
    {
        uint64_t number = 0;
        for (const char byte : Take(sizeof(Number)))
            number = number << 8 | static_cast<uint8_t>(byte);
        return static_cast<Number>(number);
    }
    int32_t Int() { return static_cast<int32_t>(Unsigned<uint32_t>()); }
    float Float() { return std::bit_cast<float>(Unsigned<uint32_t>()); }
    std::string_view Block() { return Take(Unsigned<uint32_t>()); }
    template <typename Read>
    auto Array(Read&& read)
    {
        std::vector<decltype(read())> items;
        const auto count = Unsigned<uint32_t>();
        for (uint32_t i = 0; i < count && m_isGood; ++i)
            items.push_back(read());
        return items;
    }
    bool IsGood() const { return m_isGood; }

private:
    std::string_view Take(size_t size)
    {
        if (size > m_left.size())
        {
            m_isGood = false;
            m_left = {};
            return {};
        }
        const std::string_view taken = m_left.substr(0, size);
        m_left.remove_prefix(size);
        return taken;
    }

    std::string_view m_left;
    bool m_isGood = true;
};

// A connection as the player, which speaks HTTP. Several requests may go out before the first answer is read.
class Link
{
public:
    Link()
    {
        const rexglue_guide::LiveSnapshot account = rexglue_guide::live::Snapshot();
        uint8_t key[16];
        if (!account.signed_in || !account.xts_port || !ReadHex(account.relay_key, key, sizeof(key)))
            return;
        const uint32_t address = net::udp::Resolve(account.server_host.c_str());
        m_socket = address ? net::tcp::Connect({address, account.xts_port}, kTimeLimit) : nullptr;
        Writer hello;
        hello.Unsigned(account.me.xuid);
        Put("RXAU" + hello.Bytes() + std::string(reinterpret_cast<const char*>(key), sizeof(key)));
    }
    ~Link() { Drop(); }
    Link(const Link&) = delete;
    Link& operator=(const Link&) = delete;

    void Ask(std::string_view verb, const std::string& target, const std::string& headers, std::string_view body)
    {
        std::string head = std::string(verb) + ' ' + target + " HTTP/1.1\r\nHost: content\r\n" + headers;
        head += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        Put(head.append(body));
    }

    std::optional<std::string> Answer()
    {
        size_t end = 0;
        while ((end = m_arrived.find("\r\n\r\n")) == std::string::npos)
        {
            if (!Get())
                return std::nullopt;
        }
        const std::string head = m_arrived.substr(0, end + 2);
        m_arrived.erase(0, end + 4);
        const size_t size = LengthOf(head);
        if (size > kLargestAnswer)
            Drop();
        while (m_arrived.size() < size)
        {
            if (!Get())
                return std::nullopt;
        }
        std::string body = m_arrived.substr(0, size);
        m_arrived.erase(0, size);
        const bool isGood = head.size() > 12 && head.compare(8, 4, " 200") == 0;
        return isGood ? std::optional(std::move(body)) : std::nullopt;
    }

    void Call(const char* service, const char* method, const Writer& values)
    {
        const std::string headers = "Content-Type: bin/xtsw\r\nX-ClassName: Microsoft.Xna.LiveServer.ContentServer."
                                    "WebServices." + std::string(service) + "\r\nX-Method: " + method +
                                    "\r\nX-TitleId: " + std::to_string(xam::kTitleId) + "\r\n";
        Ask("POST", "/content", headers, values.Bytes());
    }

    // What the call gives; nothing when it failed.
    std::optional<std::string> Result()
    {
        constexpr size_t kHead = 20; // whether it worked, a code, the length of what's wrong and how long it stays true
        std::optional<std::string> answer = Answer();
        if (!answer || answer->size() < kHead || Reader(*answer).Unsigned<uint32_t>())
            return std::nullopt;
        answer->erase(0, kHead);
        return answer;
    }

private:
    static size_t LengthOf(std::string_view head)
    {
        constexpr std::string_view kName = "\r\nContent-Length: ";
        const size_t at = head.find(kName);
        size_t length = 0;
        for (size_t i = at + kName.size(); at != std::string_view::npos && head[i] >= '0' && head[i] <= '9'; ++i)
            length = std::min(length * 10 + static_cast<size_t>(head[i] - '0'), kLargestAnswer + 1);
        return length;
    }
    void Put(std::string_view bytes)
    {
        if (m_socket && !net::tcp::Send(m_socket, bytes.data(), bytes.size()))
            Drop();
    }
    bool Get()
    {
        char bytes[16384];
        const size_t size = m_socket ? net::tcp::Receive(m_socket, bytes, sizeof(bytes)) : 0;
        m_arrived.append(bytes, size);
        if (!size)
            Drop();
        return size != 0;
    }
    void Drop() { net::tcp::Close(std::exchange(m_socket, nullptr)); }

    net::tcp::Socket* m_socket = nullptr;
    std::string m_arrived;
};

struct Shape // how many values each item of a kind has, which the server gives in one row for them all
{
    uint32_t numbers = 1;
    uint32_t players = 1;
    uint32_t texts = 2;
    uint32_t blobs = 1;
};
constexpr Shape kSent = {};
constexpr Shape kPhotoAbout = {.numbers = 3, .players = 0, .blobs = 0};

struct Search
{
    int32_t query = kPhotoQuery;
    int32_t param = 0;
    uint64_t player = 0; // the param's value
    std::optional<std::vector<uint64_t>> senders;
    Shape shape;
};

void WriteValues(Writer& writer, const Values& values)
{
    const auto writeInt = [&](int32_t number) { writer.Int(number); };
    writer.Array(values.fields, writeInt);
    writer.Array(values.numbers, writeInt);
    writer.Int(0); // floats
    writer.Array(values.players, [&](uint64_t player) { writer.Unsigned(player); });
    writer.Array(values.texts, [&](const std::string& text) { writer.Text(text); });
    writer.Int(0); // dates
    writer.Block(values.blob.data(), values.blob.size());
    writer.Int(0); // two more blobs
    writer.Int(0);
}

struct Lists // the values of one item or several
{
    std::vector<int32_t> numbers;
    std::vector<uint64_t> players;
    std::vector<std::string> texts;
    std::vector<Bytes> blobs;
};

Lists ReadLists(Reader& reader)
{
    const auto readInt = [&] { return reader.Int(); };
    const auto readText = [&] { return std::string(reader.Block()); };
    Lists lists;
    reader.Array(readInt); // the fields' ids
    lists.numbers = reader.Array(readInt);
    reader.Array(readInt); // floats
    lists.players = reader.Array([&] { return reader.Unsigned<uint64_t>(); });
    lists.texts = reader.Array(readText);
    reader.Array(readText); // dates
    lists.blobs = reader.Array([&] {
        reader.Int(); // which of the three
        reader.Int(); // its size, which comes again
        const std::string_view blob = reader.Block();
        return Bytes(blob.begin(), blob.end());
    });
    return lists;
}

Item ReadItem(Reader& reader)
{
    Item item;
    item.id = reader.Int();
    item.sender = reader.Unsigned<uint64_t>();
    item.date = reader.Block();
    item.size = reader.Unsigned<uint32_t>();
    reader.Unsigned<uint8_t>(); // whether its file is there
    item.downloads = reader.Unsigned<uint32_t>();
    item.rating = reader.Float();
    item.ratings = reader.Unsigned<uint32_t>();
    return item;
}

std::optional<Page> Find(Link& link, const Search& search, uint32_t first, uint32_t count)
{
    const Shape& shape = search.shape;
    Writer writer;
    writer.Int(search.query);
    writer.Int(search.param ? 1 : 0);
    if (search.param)
    {
        writer.Int(0);
        writer.Int(0); // a float
        writer.Unsigned(search.player);
        writer.Text({}); // a date
        writer.Text({});
        writer.Int(search.param);
    }
    writer.Unsigned(static_cast<uint8_t>(search.senders ? 1 : 0));
    writer.Array(search.senders.value_or(std::vector<uint64_t>()), [&](uint64_t player) { writer.Unsigned(player); });
    writer.Unsigned(first);
    // At most this many of the fields' ids, numbers, floats, players, texts, dates and blobs.
    for (const uint32_t most : {0u, shape.numbers, 0u, shape.players, shape.texts, 0u, shape.blobs})
        writer.Unsigned(most * count);
    writer.Unsigned(count);
    link.Call(kItems, "Search", writer);
    const std::optional<std::string> result = link.Result();
    if (!result)
        return std::nullopt;

    Reader reader(*result);
    Lists lists = ReadLists(reader);
    Page page;
    page.items = reader.Array([&] { return ReadItem(reader); });
    reader.Int(); // how many these are
    page.total = reader.Unsigned<uint32_t>();
    if (!reader.IsGood())
        return std::nullopt;

    // One with the wrong number of values, which only another program can have sent, puts all others out of step.
    const size_t items = page.items.size();
    const uint32_t expected = std::min(count, page.total - std::min(first, page.total));
    if (items < expected || lists.numbers.size() != items * shape.numbers ||
        lists.players.size() != items * shape.players || lists.texts.size() != items * shape.texts ||
        lists.blobs.size() != items * shape.blobs)
    {
        if (count < 2)
            return Page{{}, page.total};
        std::optional<Page> start = Find(link, search, first, count / 2);
        const std::optional<Page> rest = Find(link, search, first + count / 2, count - count / 2);
        if (!start || !rest)
            return std::nullopt;
        start->items.insert(start->items.end(), rest->items.begin(), rest->items.end());
        return start;
    }
    for (size_t i = 0; i < items; ++i)
    {
        Values& values = page.items[i].values;
        const auto take = [i](auto& from, uint32_t each, auto* to) {
            const auto start = from.begin() + static_cast<ptrdiff_t>(i * each);
            to->assign(std::make_move_iterator(start), std::make_move_iterator(start + each));
        };
        take(lists.numbers, shape.numbers, &values.numbers);
        take(lists.players, shape.players, &values.players);
        take(lists.texts, shape.texts, &values.texts);
        if (shape.blobs && lists.blobs[i].size() <= kLargestBlob)
            values.blob = std::move(lists.blobs[i]);
    }
    return page;
}

char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool Contains(std::string_view text, std::string_view part)
{
    return std::search(text.begin(), text.end(), part.begin(), part.end(),
                       [](char a, char b) { return Lower(a) == Lower(b); }) != text.end();
}

// The server leaves the choice to the game, but for who sent it.
bool Fits(const Item& photo, const PhotoFilter& filter)
{
    const Values& values = photo.values;
    const std::optional<int32_t> wanted[] = {filter.picture, filter.vehicle, filter.level};
    for (size_t i = 0; i < std::size(wanted); ++i)
    {
        if (wanted[i] && *wanted[i] != values.numbers[i])
            return false;
    }
    if (!filter.text.empty() && !Contains(values.texts[0], filter.text) && !Contains(values.texts[1], filter.text))
        return false;
    if (photo.date < filter.since)
        return false;
    return (!filter.lowest || photo.rating >= *filter.lowest) && (!filter.highest || photo.rating <= *filter.highest);
}

std::optional<std::vector<Item>> ReadPhotos(Link& link, const PhotoFilter& filter)
{
    std::vector<Item> photos;
    const Search search = {.senders = filter.senders, .shape = kPhotoAbout};
    for (uint32_t first = 0, total = 1; first < total; first += kMostAtOnce)
    {
        std::optional<Page> page = Find(link, search, first, kMostAtOnce);
        if (!page)
            return std::nullopt;
        total = page->total;
        std::copy_if(std::make_move_iterator(page->items.begin()), std::make_move_iterator(page->items.end()),
                     std::back_inserter(photos), [&](const Item& photo) { return Fits(photo, filter); });
    }
    return photos;
}

// The pictures aren't in the search, as only the few on the page are needed.
void ReadPictures(Link& link, std::vector<Item>* photos)
{
    for (const Item& photo : *photos)
    {
        Writer writer;
        writer.Int(photo.id);
        for (const int32_t most : {0, 0, 0, 0, 0, 0, 1}) // only a blob
            writer.Int(most);
        link.Call(kItems, "Get", writer);
    }
    for (Item& photo : *photos)
    {
        const std::optional<std::string> result = link.Result();
        if (!result)
            continue;
        Reader reader(*result);
        Lists lists = ReadLists(reader);
        if (reader.IsGood() && !lists.blobs.empty() && lists.blobs[0].size() <= kLargestBlob)
            photo.values.blob = std::move(lists.blobs[0]);
    }
}

std::string FileTarget(const char* name, int32_t id, size_t offset, size_t size)
{
    return std::string("/content/") + name + "?ContentId=" + std::to_string(id) +
           "&PayloadOffset=" + std::to_string(offset) + "&PayloadSize=" + std::to_string(size);
}

bool CallWith(const char* service, const char* method, const Writer& values)
{
    Link link;
    link.Call(service, method, values);
    return link.Result().has_value();
}
} // namespace

std::optional<int32_t> Create(Kind kind, const Values& values, uint32_t fileSize)
{
    if (fileSize > kLargestFile)
        return std::nullopt;
    Writer writer;
    writer.Unsigned(fileSize);
    writer.Int(static_cast<int32_t>(kind));
    WriteValues(writer, values);
    Link link;
    link.Call(kItems, "Create", writer);
    const std::optional<std::string> result = link.Result();
    if (!result)
        return std::nullopt;
    Reader reader(*result);
    const int32_t id = reader.Int();
    return reader.IsGood() ? std::optional(id) : std::nullopt;
}

bool SendFile(int32_t id, const Bytes& file, std::atomic<uint32_t>* moved)
{
    Link link;
    for (size_t at = 0; at < file.size(); at += kChunk)
    {
        const size_t size = std::min<size_t>(kChunk, file.size() - at);
        link.Ask("POST", FileTarget("o.xtsu", id, at, size), {}, {reinterpret_cast<const char*>(file.data()) + at, size});
        if (!link.Answer())
            return false;
        *moved += static_cast<uint32_t>(size);
    }
    return true;
}

std::optional<Bytes> GetFile(int32_t id, uint32_t size, std::atomic<uint32_t>* moved)
{
    if (!size || size > kLargestFile)
        return std::nullopt;
    Bytes file;
    Link link;
    while (file.size() < size)
    {
        const size_t wanted = std::min<size_t>(kChunk, size - file.size());
        link.Ask("GET", FileTarget("o.xtsd", id, file.size(), wanted), {}, {});
        const std::optional<std::string> chunk = link.Answer();
        if (!chunk || chunk->size() != wanted)
            return std::nullopt;
        file.insert(file.end(), chunk->begin(), chunk->end());
        *moved += static_cast<uint32_t>(wanted);
    }
    return file;
}

std::optional<Page> Inbox(Kind kind, uint64_t player, uint32_t first, uint32_t count)
{
    const bool isReplays = kind == Kind::Replay;
    const Search search = {.query = isReplays ? kReplayInboxQuery : kBlueprintInboxQuery,
                           .param = isReplays ? kReplayPlayerParam : kBlueprintPlayerParam,
                           .player = player,
                           .senders = std::nullopt,
                           .shape = kSent};
    Link link;
    return Find(link, search, first, std::clamp(count, 1u, kMostAtOnce));
}

std::optional<Page> Photos(const PhotoFilter& filter, uint32_t first, uint32_t count)
{
    using Clock = std::chrono::steady_clock;
    constexpr auto kKept = std::chrono::minutes(2);
    static std::mutex s_mutex;
    static std::vector<Item> s_photos; // of the last first page, which the pages after it go on with
    static PhotoFilter s_filter;
    static Clock::time_point s_read;

    const std::lock_guard lock(s_mutex);
    Link link;
    if (!first || filter != s_filter || Clock::now() - s_read > kKept)
    {
        std::optional<std::vector<Item>> photos = ReadPhotos(link, filter);
        if (!photos)
            return std::nullopt;
        s_photos = std::move(*photos);
        s_filter = filter;
        s_read = Clock::now();
    }
    const size_t start = std::min<size_t>(first, s_photos.size());
    const size_t end = std::min(start + count, s_photos.size());
    Page page;
    page.total = static_cast<uint32_t>(s_photos.size());
    page.items.assign(s_photos.begin() + static_cast<ptrdiff_t>(start), s_photos.begin() + static_cast<ptrdiff_t>(end));
    ReadPictures(link, &page.items);
    return page;
}

bool Take(Kind kind, int32_t id)
{
    const bool isReplay = kind == Kind::Replay;
    Values taken;
    taken.fields = {isReplay ? 25 : 36};
    taken.numbers = {1};
    Writer writer;
    writer.Int(id);
    writer.Int(isReplay ? 2 : 4); // the update's id
    WriteValues(writer, taken);
    return CallWith(kItems, "Update", writer);
}

bool Rate(int32_t id, int32_t score)
{
    Writer writer;
    writer.Int(id);
    writer.Int(score);
    return CallWith(kAnyItem, "SubmitRating", writer);
}

bool Report(int32_t id)
{
    Writer writer;
    writer.Int(id);
    return CallWith(kAnyItem, "FlagForAdminInvestigation", writer);
}
} // namespace online::content
