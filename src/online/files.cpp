#include "online/files.h"

#include <algorithm>
#include <cstdio>
#include <span>
#include <utility>

#include "online/boards.h"
#include "online/service.h"
#include "online/xbox_order.h"
#include "xam/xam.h"

namespace online
{
namespace
{
constexpr const char* kNothing = "-"; // where a path has no owner or info
constexpr uint32_t kMostListed = 100;
constexpr size_t kPathParts = 5; // the slashes of a whole one

bool IsReplay(std::string_view path)
{
    return path.starts_with("rxl/1/");
}

// The game takes what follows a path's fourth slash for the name, so its paths go without an info that says nothing.
std::string WholePath(const std::string& path)
{
    const auto parts = static_cast<size_t>(std::count(path.begin(), path.end(), '/'));
    const size_t name = path.rfind('/');
    if (parts + 1 != kPathParts || name == std::string::npos)
        return path;
    return path.substr(0, name) + '/' + kNothing + path.substr(name);
}

std::string ShortPath(const std::string& path)
{
    const size_t name = path.rfind('/');
    const std::string info = std::string("/") + kNothing;
    if (name == std::string::npos || name < info.size() || path.compare(name - info.size(), info.size(), info) != 0)
        return path;
    return path.substr(0, name - info.size()) + path.substr(name);
}

bool TurnReplayFile(std::string* bytes, Order order)
{
    std::vector<uint8_t> turned;
    if (!TurnClip({reinterpret_cast<const uint8_t*>(bytes->data()), bytes->size()}, order, &turned))
        return false;
    bytes->assign(turned.begin(), turned.end());
    return true;
}

uint64_t BigEndian(std::string_view bytes)
{
    uint64_t number = 0;
    for (const char byte : bytes)
        number = number << 8 | static_cast<uint8_t>(byte);
    return number;
}

std::string Send(const std::string& path, std::string bytes)
{
    const rexglue_guide::LiveSnapshot account = rexglue_guide::live::Snapshot();
    if (!account.signed_in)
        return "You aren't signed in.";
    if (IsReplay(path))
    {
        if (std::string why = WhyNotPosted(); !why.empty())
            return why;
        if (!TurnReplayFile(&bytes, Order::ToXbox))
            return "The replay is damaged.";
    }
    const std::string where = "/api/storage/file?path=" + UrlOf(WholePath(path)) + "&build=" + UrlOf(kBuild);
    return Store(account, where, bytes).problem;
}

std::optional<File> Receive(const std::string& path)
{
    constexpr size_t kHead = 16; // the owner and the time, before the file
    const rexglue_guide::LiveSnapshot account = rexglue_guide::live::Snapshot();
    if (!account.signed_in)
        return std::nullopt;
    const FileReply reply = Fetch(account, "/api/storage/file?path=" + UrlOf(WholePath(path)));
    if (!reply.problem.empty() || reply.bytes.size() < kHead)
        return std::nullopt;
    const std::string_view bytes = reply.bytes;
    File file;
    file.owner = BigEndian(bytes.substr(0, 8));
    file.created = static_cast<int64_t>(BigEndian(bytes.substr(8, 8)));
    file.bytes = bytes.substr(kHead);
    if (IsReplay(path) && !TurnReplayFile(&file.bytes, Order::FromXbox))
        return std::nullopt;
    return file;
}

std::optional<FileList> List(const std::string& path, uint32_t first, uint32_t most)
{
    const rexglue_guide::LiveSnapshot account = rexglue_guide::live::Snapshot();
    if (!account.signed_in)
        return std::nullopt;
    Json body = Json::Object();
    body.Set("path", Json::String(WholePath(path)));
    body.Set("start", Json::Unsigned(first));
    body.Set("max", Json::Unsigned(std::min(most, kMostListed)));
    const Reply reply = Ask(account, "POST", "/api/storage/enumerate", body.Dump());
    if (!reply.problem.empty())
        return std::nullopt;
    FileList list;
    list.total = static_cast<uint32_t>(Number(reply.body, "total"));
    ForEach(reply.body, "items", [&](const Json& item) {
        list.files.push_back({ShortPath(Text(item, "path")), static_cast<uint32_t>(Number(item, "size"))});
    });
    return list;
}
} // namespace

std::string FilePath(uint32_t kind, uint64_t owner, std::string_view info, std::string_view name)
{
    char title[16];
    std::snprintf(title, sizeof(title), "%08X", xam::kTitleId);
    std::string path = "rxl/" + std::to_string(kind) + '/' + title + '/';
    path += kind == kTitleFiles ? std::string(kNothing) : HexOf(owner);
    if (!info.empty())
        path += '/' + std::string(info);
    return path + '/' + std::string(name);
}

void Upload(std::string path, std::string bytes, std::function<void(const std::string& problem)> done)
{
    Transfers().Do([path = std::move(path), bytes = std::move(bytes), done = std::move(done)] { done(Send(path, bytes)); });
}

void Download(std::string path, std::function<void(const std::optional<File>& file)> done)
{
    Transfers().Do([path = std::move(path), done = std::move(done)] { done(Receive(path)); });
}

void ListFiles(std::string path, uint32_t first, uint32_t most,
               std::function<void(const std::optional<FileList>& list)> done)
{
    Reads().Do([path = std::move(path), first, most, done = std::move(done)] { done(List(path, first, most)); });
}
} // namespace online
