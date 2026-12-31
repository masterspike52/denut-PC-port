#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "game/content_albums.h"
#include "libraries/xnet.h"
#include "net/live_calls.h"
#include "online/client.h"
#include "online/content.h"
#include "online/service.h"
#include "online/xbox_order.h"
#include "xam/text.h"

// The game's content manager, over the online service's content server (src/online/content.h). Its calls run on the
// online threads; what they found reaches the game's memory and callbacks on its own thread, when it asks for a state.
namespace content = online::content;
using content::Bytes;
using content::Kind;

namespace
{
constexpr int32_t kNoTask = static_cast<int32_t>(0x80500003);     // what the library says of a task it doesn't know
constexpr int32_t kBadArgument = static_cast<int32_t>(0x80500004); // and of a missing output
constexpr int32_t kFailed = static_cast<int32_t>(0x80004005);      // E_FAIL
constexpr int32_t kTaskRunning = 2;
constexpr uint32_t kManagerTask = 1;
constexpr uint32_t kFetched = 4;    // the state of an item whose file is here
constexpr size_t kThumbnailSize = 0x4000;
constexpr size_t kNameLength = 128;

// One item as the game lists it. How many bytes there are and what they start with is the same for every kind.
struct ListedHead
{
    uint32_t id;
    uint8_t unk04[0x4];
    uint64_t sender;
    XSystemTime date;
    uint32_t size;
    uint32_t downloads;
    float rating;
    uint32_t ratings;
};
static_assert(sizeof(ListedHead) == 0x30);

struct ListedPhoto
{
    ListedHead head;
    int32_t pictureType;
    int32_t vehicleType;
    int32_t level;
    char16_t author[129];
    char16_t description[129];
    uint32_t thumbnailSize;
    uint8_t thumbnail[kThumbnailSize];
    uint8_t unk4244[0x15004];
};
struct ListedReplay
{
    ListedHead head;
    char16_t author[129];
    char16_t recipientName[129];
    uint64_t recipient;
    uint32_t thumbnailSize;
    uint8_t thumbnail[kThumbnailSize];
    uint8_t unk4244[0x15000];
    int32_t number;
};
struct ListedBlueprint
{
    ListedHead head;
    char16_t author[129];
    char16_t recipientName[129];
    uint64_t recipient;
    int32_t number;
    uint32_t blueprintSize;
    uint8_t blueprint[0x19000];
};
static_assert(sizeof(ListedPhoto) == sizeof(SharedContentEntry) && offsetof(ListedPhoto, thumbnail) == 0x244);
static_assert(sizeof(ListedReplay) == sizeof(SharedContentEntry) && offsetof(ListedReplay, number) == 0x19244);
static_assert(sizeof(ListedBlueprint) == sizeof(SharedContentEntry) && offsetof(ListedBlueprint, blueprint) == 0x248);

using Fill = std::function<void()>; // puts what a call found in the game's memory
using Job = std::function<Fill()>;  // none when it failed

struct Task
{
    std::atomic<bool> isDone{false};
    Fill fill;
    bool worked = false;
    const void* into = nullptr; // the list it fills, if any
    bool isOutdated = false;    // the list is a newer call's
};

struct Upload // what waits for its file
{
    Kind kind;
    content::Values values;
};

struct Transfer
{
    uint32_t id = 0; // the item's for a download, else the upload's
    bool isUpload = false;
    std::atomic<uint32_t> moved{0};
    std::atomic<bool> isDone{false};
    std::optional<Bytes> file; // what came down
    bool worked = false;
};

struct Listed // an item the game has seen, whose file it may ask for
{
    Kind kind;
    uint32_t size;
};

struct Fetched
{
    uint32_t id = 0;
    Bytes file;
};

std::atomic<bool> s_managerRuns{false};
ContentTaskCallback s_onFetched = nullptr;
ContentNotifyCallback s_onSent = nullptr;

std::mutex s_mutex; // for all of these
uint32_t s_lastId = kManagerTask;
std::map<uint32_t, std::shared_ptr<Task>> s_tasks;
std::map<uint32_t, Upload> s_uploads;
std::vector<std::shared_ptr<Transfer>> s_transfers;
std::map<uint32_t, Listed> s_listed;
std::vector<Fetched> s_fetched;

int32_t NotLoggedOn()
{
    return static_cast<int32_t>(xam::HResultOf(net::kErrorNotLoggedOn));
}

int32_t RefuseTask(uint32_t* task, uint32_t* transfer = nullptr)
{
    if (transfer)
        *transfer = 0;
    if (!task)
        return kBadArgument;
    *task = 0;
    return NotLoggedOn();
}

int32_t AddTask(std::shared_ptr<Task> added, uint32_t* task)
{
    const std::lock_guard lock(s_mutex);
    *task = ++s_lastId;
    s_tasks[*task] = std::move(added);
    return 0;
}

// The list, if there is one, is this call's from now on: what an earlier one still finds doesn't go in it.
int32_t StartTask(online::Worker& worker, uint32_t* task, const void* into, Job job)
{
    const auto started = std::make_shared<Task>();
    started->into = into;
    if (into)
    {
        const std::lock_guard lock(s_mutex);
        for (const auto& [id, other] : s_tasks)
        {
            if (other->into == into)
                other->isOutdated = true;
        }
    }
    worker.Do([started, job = std::move(job)] {
        started->fill = job();
        started->worked = started->fill != nullptr;
        started->isDone.store(true, std::memory_order_release);
    });
    return AddTask(started, task);
}

int32_t StartCall(uint32_t* task, std::function<bool()> call)
{
    if (!task || !online::IsOnline())
        return RefuseTask(task);
    return StartTask(online::Reads(), task, nullptr, [call = std::move(call)]() -> Fill {
        return call() ? Fill([] {}) : nullptr;
    });
}

std::string TextOf(const char16_t* text)
{
    return text ? xam::ToUtf8(xam::FromWide(text, kNameLength)) : std::string();
}

XSystemTime TimeOf(const std::string& date)
{
    int parts[7] = {};
    std::sscanf(date.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d.%3d", &parts[0], &parts[1], &parts[2], &parts[3], &parts[4],
                &parts[5], &parts[6]);
    XSystemTime time{};
    time.year = static_cast<uint16_t>(parts[0]);
    time.month = static_cast<uint16_t>(parts[1]);
    time.day = static_cast<uint16_t>(parts[2]);
    time.hour = static_cast<uint16_t>(parts[3]);
    time.minute = static_cast<uint16_t>(parts[4]);
    time.second = static_cast<uint16_t>(parts[5]);
    time.milliseconds = static_cast<uint16_t>(parts[6]);
    return time;
}

std::string DateOf(const XSystemTime& time) // to the hour
{
    char text[32];
    std::snprintf(text, sizeof(text), "%04u-%02u-%02uT%02u", time.year, time.month, time.day, time.hour);
    return text;
}

void FillEntry(const content::Item& item, ListedPhoto* entry)
{
    const content::Values& values = item.values;
    entry->pictureType = values.numbers[0];
    entry->vehicleType = values.numbers[1];
    entry->level = values.numbers[2];
    xam::CopyWide(xam::ToUtf16(values.texts[0]), entry->author, kNameLength);
    xam::CopyWide(xam::ToUtf16(values.texts[1]), entry->description, kNameLength);
    entry->thumbnailSize = static_cast<uint32_t>(std::min(values.blob.size(), kThumbnailSize));
    std::copy_n(values.blob.begin(), entry->thumbnailSize, entry->thumbnail);
}

void FillEntry(const content::Item& item, ListedReplay* entry)
{
    const content::Values& values = item.values;
    entry->number = values.numbers[0];
    entry->recipient = values.players[0];
    xam::CopyWide(xam::ToUtf16(values.texts[0]), entry->author, kNameLength);
    xam::CopyWide(xam::ToUtf16(values.texts[1]), entry->recipientName, kNameLength);
    entry->thumbnailSize = static_cast<uint32_t>(std::min(values.blob.size(), kThumbnailSize));
    std::copy_n(values.blob.begin(), entry->thumbnailSize, entry->thumbnail);
}

void FillEntry(const content::Item& item, ListedBlueprint* entry)
{
    const content::Values& values = item.values;
    entry->number = values.numbers[0];
    entry->recipient = values.players[0];
    xam::CopyWide(xam::ToUtf16(values.texts[0]), entry->author, kNameLength);
    xam::CopyWide(xam::ToUtf16(values.texts[1]), entry->recipientName, kNameLength);
    entry->blueprintSize = static_cast<uint32_t>(std::min(values.blob.size(), sizeof(entry->blueprint)));
    std::copy_n(values.blob.begin(), entry->blueprintSize, entry->blueprint);
}

template <typename Entry>
void FillList(const content::Page& page, Kind kind, Entry* entries, uint32_t* total, uint32_t* count)
{
    *total = page.total;
    *count = static_cast<uint32_t>(page.items.size());
    for (size_t i = 0; i < page.items.size(); ++i)
    {
        const content::Item& item = page.items[i];
        Entry& entry = entries[i];
        std::memset(&entry, 0, sizeof(entry));
        entry.head.id = static_cast<uint32_t>(item.id);
        entry.head.sender = item.sender;
        entry.head.date = TimeOf(item.date);
        entry.head.size = item.size;
        entry.head.downloads = item.downloads;
        entry.head.rating = item.rating;
        entry.head.ratings = item.ratings;
        FillEntry(item, &entry);
        const std::lock_guard lock(s_mutex);
        s_listed[entry.head.id] = {kind, item.size};
    }
}

template <typename Entry>
int32_t StartList(uint32_t* task, Kind kind, void* entries, void* total, void* count, uint32_t most,
                  std::function<std::optional<content::Page>()> read)
{
    if (!entries || !total || !count)
        return kBadArgument;
    if (!task || !online::IsOnline())
        return RefuseTask(task);
    return StartTask(online::Reads(), task, entries, [=, read = std::move(read)]() -> Fill {
        std::optional<content::Page> page = read();
        if (!page)
            return nullptr;
        // A blueprint that can't be one isn't shown.
        std::erase_if(page->items, [&](content::Item& item) {
            return kind == Kind::Blueprint && !online::TurnBlueprint(item.values.blob, online::Order::FromXbox);
        });
        page->items.resize(std::min<size_t>(page->items.size(), most));
        return [=, page = std::move(*page)] {
            FillList(page, kind, static_cast<Entry*>(entries), static_cast<uint32_t*>(total),
                     static_cast<uint32_t*>(count));
        };
    });
}

// The server has no way to ask what a player has sent, so those lists stay empty.
std::function<std::optional<content::Page>()> InboxOf(Kind kind, uint64_t player, bool isSent, uint32_t first,
                                                      uint32_t count)
{
    if (isSent)
        return [] { return std::optional<content::Page>(content::Page()); };
    return [=] { return content::Inbox(kind, player, first, count); };
}

int32_t StartCount(uint32_t* task, Kind kind, uint64_t player, bool isSent, void* total, void* result, void* count)
{
    if (!total || !result || !count)
        return kBadArgument;
    if (!task || !online::IsOnline())
        return RefuseTask(task);
    return StartTask(online::Reads(), task, nullptr, [=, read = InboxOf(kind, player, isSent, 0, 1)]() -> Fill {
        const std::optional<content::Page> page = read();
        if (!page)
            return nullptr;
        return [=, found = page->total] {
            std::memset(result, 0, sizeof(ListedHead));
            std::memcpy(total, &found, sizeof(found));
            std::memcpy(count, &found, sizeof(found));
        };
    });
}

// What goes with a file is sent along with it, as only then its size is known.
int32_t StartUpload(Kind kind, content::Values values, uint32_t* transfer, uint32_t* task)
{
    if (!task || !transfer || !online::IsOnline())
        return RefuseTask(task, transfer);
    {
        const std::lock_guard lock(s_mutex);
        *transfer = ++s_lastId;
        s_uploads[*transfer] = {kind, std::move(values)};
    }
    const auto done = std::make_shared<Task>();
    done->worked = true;
    done->isDone = true;
    return AddTask(done, task);
}

bool SendUpload(const Upload& upload, const Bytes& file, std::atomic<uint32_t>* moved)
{
    Bytes turned;
    const bool isReplay = upload.kind == Kind::Replay;
    if (isReplay && !online::TurnReplay(file, online::Order::ToXbox, &turned))
        return false;
    const Bytes& sent = isReplay ? turned : file;
    const std::optional<int32_t> id = content::Create(upload.kind, upload.values, static_cast<uint32_t>(sent.size()));
    return id && content::SendFile(*id, sent, moved);
}

std::optional<Bytes> ReceiveFile(uint32_t id, const Listed& listed, std::atomic<uint32_t>* moved)
{
    std::optional<Bytes> file = content::GetFile(static_cast<int32_t>(id), listed.size, moved);
    if (!file || listed.kind != Kind::Replay)
        return file;
    Bytes turned;
    if (!online::TurnReplay(*file, online::Order::FromXbox, &turned))
        return std::nullopt;
    return turned;
}

bool IsMoving(bool isUpload)
{
    const std::lock_guard lock(s_mutex);
    return std::any_of(s_transfers.begin(), s_transfers.end(),
                       [&](const auto& transfer) { return transfer->isUpload == isUpload; });
}

// The game only looks at how much has moved.
int32_t ReadProgress(uint32_t id, bool isUpload, uint32_t* progress)
{
    constexpr size_t kMoved = 5;
    const std::lock_guard lock(s_mutex);
    for (const auto& transfer : s_transfers)
    {
        if (transfer->id != id || transfer->isUpload != isUpload)
            continue;
        progress[kMoved] = transfer->moved;
        return 0;
    }
    return kNoTask;
}

// Tells the game of the transfers that have ended.
void EndTransfers()
{
    for (;;)
    {
        std::shared_ptr<Transfer> ended;
        {
            const std::lock_guard lock(s_mutex);
            const auto found = std::find_if(s_transfers.begin(), s_transfers.end(), [](const auto& transfer) {
                return transfer->isDone.load(std::memory_order_acquire);
            });
            if (found == s_transfers.end())
                return;
            ended = *found;
            s_transfers.erase(found);
            if (ended->file)
            {
                std::erase_if(s_fetched, [&](const Fetched& fetched) { return fetched.id == ended->id; });
                s_fetched.push_back({ended->id, std::move(*ended->file)});
            }
        }
        const auto callback = ended->isUpload ? s_onSent : s_onFetched;
        if (callback)
            callback(&ended->id, ended->worked ? 0 : kFailed, 0);
    }
}

int32_t StateOf(uint32_t id)
{
    std::shared_ptr<Task> task;
    {
        const std::lock_guard lock(s_mutex);
        const auto found = s_tasks.find(id);
        if (found == s_tasks.end())
            return kNoTask;
        task = found->second;
    }
    if (!task->isDone.load(std::memory_order_acquire))
        return kTaskRunning;
    const Fill fill = std::exchange(task->fill, nullptr);
    if (fill && !task->isOutdated)
        fill();
    return task->worked ? 0 : kFailed;
}
} // namespace

// 0x82BF6018. The task it gives is the manager itself, which runs until it's closed.
int32_t ContentManager_Initialize(uint32_t, void*, const char*, void*, uint32_t* task)
{
    if (!task)
        return kBadArgument;
    s_managerRuns = true;
    *task = kManagerTask;
    return 0;
}

// 0x82BF6C08. The first hears of files that have arrived, and the second of those that were sent.
int32_t ContentManager_SetCallbacks(ContentTaskCallback onTaskComplete, ContentNotifyCallback onNotify, void*)
{
    s_onFetched = onTaskComplete;
    s_onSent = onNotify;
    return 0;
}

// 0x82BF75B8. Drops an item's file, which goes by the item's id, or ends the manager.
int32_t ContentManager_CloseTask(uint32_t task)
{
    if (task == kManagerTask)
        return s_managerRuns.exchange(false) ? 0 : kNoTask;
    const std::lock_guard lock(s_mutex);
    return std::erase_if(s_fetched, [&](const Fetched& fetched) { return fetched.id == task; }) ? 0 : kNoTask;
}

// 0x82B6E700
void XTS_TaskClose(uint32_t task)
{
    const std::lock_guard lock(s_mutex);
    s_tasks.erase(task);
}

// 0x8225D578
int32_t XTS_TaskPoll(uint32_t task)
{
    if (task != kManagerTask)
        return StateOf(task);
    if (!s_managerRuns)
        return kNoTask;
    EndTransfers();
    return kTaskRunning;
}

// 0x82BF6CE8. Sends the file of an upload; the game's copy may go before it's done.
int32_t ContentManager_BeginUpload(uint32_t task, void* data, uint32_t size, uint32_t, uint32_t, uint32_t, uint32_t)
{
    if (!data || !size)
        return kBadArgument;
    const auto* const bytes = static_cast<const uint8_t*>(data);
    const auto transfer = std::make_shared<Transfer>();
    Upload upload;
    {
        const std::lock_guard lock(s_mutex);
        const auto found = s_uploads.find(task);
        if (found == s_uploads.end())
            return kNoTask;
        upload = std::move(found->second);
        s_uploads.erase(found);
        transfer->id = task;
        transfer->isUpload = true;
        s_transfers.push_back(transfer);
    }
    online::Transfers().Do([transfer, upload = std::move(upload), file = Bytes(bytes, bytes + size)] {
        transfer->worked = SendUpload(upload, file, &transfer->moved);
        transfer->isDone.store(true, std::memory_order_release);
    });
    return 0;
}

// 0x82BF6DF8. Fetches a listed item's file.
int32_t ContentManager_BeginDownload(uint32_t task, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
    const auto transfer = std::make_shared<Transfer>();
    Listed listed;
    {
        const std::lock_guard lock(s_mutex);
        const auto found = s_listed.find(task);
        if (found == s_listed.end())
            return kNoTask;
        listed = found->second;
        transfer->id = task;
        s_transfers.push_back(transfer);
    }
    online::Transfers().Do([transfer, listed] {
        transfer->file = ReceiveFile(transfer->id, listed, &transfer->moved);
        transfer->worked = transfer->file.has_value();
        transfer->isDone.store(true, std::memory_order_release);
    });
    return 0;
}

// 0x82BF6F08
bool ContentManager_IsDownloading()
{
    return IsMoving(false);
}

// 0x82BF6FD8
bool ContentManager_IsUploading()
{
    return IsMoving(true);
}

// 0x82BF70A8
int32_t ContentManager_GetDownloadProgress(uint32_t task, uint32_t* progress)
{
    return ReadProgress(task, false, progress);
}

// 0x82BF7180
int32_t ContentManager_GetUploadProgress(uint32_t task, uint32_t* progress)
{
    return ReadProgress(task, true, progress);
}

// 0x82BF7258
uint32_t ContentManager_GetDownloadCount()
{
    const std::lock_guard lock(s_mutex);
    return static_cast<uint32_t>(s_fetched.size());
}

// 0x82BF7320. The handle, state and size of an item's file.
int32_t ContentManager_GetDownloadInfo(uint32_t task, uint32_t* info)
{
    if (!info)
        return kBadArgument;
    const std::lock_guard lock(s_mutex);
    for (const Fetched& fetched : s_fetched)
    {
        if (fetched.id != task)
            continue;
        info[0] = task;
        info[2] = kFetched;
        info[4] = static_cast<uint32_t>(fetched.file.size());
        return 0;
    }
    return kNoTask;
}

// 0x82BF73F0. It's done at once, so there's no task for it.
int32_t ContentManager_ReadDownload(uint32_t handle, void* buffer, uint32_t size, uint32_t* task)
{
    if (!task || !buffer)
        return kBadArgument;
    *task = 0;
    const std::lock_guard lock(s_mutex);
    for (const Fetched& fetched : s_fetched)
    {
        if (fetched.id != handle)
            continue;
        std::memcpy(buffer, fetched.file.data(), std::min<size_t>(size, fetched.file.size()));
        return 0;
    }
    return kNoTask;
}

// 0x82BF74D8. The game goes through all of them by index, so one only leaves the list with those after it.
int32_t ContentManager_RemoveDownload(uint32_t index)
{
    const std::lock_guard lock(s_mutex);
    if (index >= s_fetched.size())
        return kNoTask;
    s_fetched[index] = {};
    while (!s_fetched.empty() && !s_fetched.back().id)
        s_fetched.pop_back();
    return 0;
}

// 0x82BF77A0
int32_t ContentServer_FlagForAdminInvestigation(uint32_t, uint32_t entry, uint32_t* task)
{
    return StartCall(task, [=] { return content::Report(static_cast<int32_t>(entry)); });
}

// 0x82BF7838. Nothing reads what it says of the item, which the buffer is for.
int32_t ContentServer_SubmitRating(uint32_t, uint32_t entry, int16_t rating, void*, uint32_t* task)
{
    return StartCall(task, [=] { return content::Rate(static_cast<int32_t>(entry), rating); });
}

// 0x824A9340. Shares a photo with everyone.
int32_t ContentServer_SharePhoto(uint32_t, uint32_t, uint32_t pictureType, uint32_t vehicleType, uint32_t header,
                                 const char16_t* author, const char16_t* description, void* thumbnail,
                                 uint32_t* transfer, uint32_t* task)
{
    const auto* const picture = static_cast<const uint8_t*>(thumbnail);
    content::Values values;
    values.fields = {8, 9, 10, 11, 12, 13};
    values.numbers = {static_cast<int32_t>(pictureType), static_cast<int32_t>(vehicleType), static_cast<int32_t>(header)};
    values.texts = {TextOf(author), TextOf(description)};
    values.blob.assign(picture, picture + kThumbnailSize);
    return StartUpload(Kind::Photo, std::move(values), transfer, task);
}

// 0x824A9630. Sends a replay to a player.
int32_t ContentServer_SendReplay(uint32_t, uint32_t, const char16_t* author, const char16_t* name, uint64_t recipient,
                                 void* thumbnail, uint32_t* transfer, uint32_t* task)
{
    const auto* const picture = static_cast<const uint8_t*>(thumbnail);
    content::Values values;
    values.fields = {21, 22, 23, 24, 25};
    values.numbers = {0};
    values.players = {recipient};
    values.texts = {TextOf(author), TextOf(name)};
    values.blob.assign(picture, picture + kThumbnailSize);
    return StartUpload(Kind::Replay, std::move(values), transfer, task);
}

// 0x824A9980
int32_t ContentServer_DeleteReplay(uint32_t, uint32_t entry, uint32_t* task)
{
    return StartCall(task, [=] { return content::Take(Kind::Replay, static_cast<int32_t>(entry)); });
}

// 0x824A9B38. Sends a blueprint to a player; it has no file, so this is all of it.
int32_t ContentServer_SendBlueprint(uint32_t, uint32_t, const char16_t* author, const char16_t* name, uint64_t recipient,
                                 uint32_t dataSize, void* data, uint32_t* transfer, uint32_t* task)
{
    if (transfer)
        *transfer = 0;
    const auto* const blueprint = static_cast<const uint8_t*>(data);
    content::Values values;
    values.fields = {33, 34, 35, 36, 37};
    values.numbers = {0};
    values.players = {recipient};
    values.texts = {TextOf(author), TextOf(name)};
    values.blob.assign(blueprint, blueprint + dataSize);
    return StartCall(task, [values = std::move(values)]() mutable {
        return online::TurnBlueprint(values.blob, online::Order::ToXbox) &&
               content::Create(Kind::Blueprint, values, 0).has_value();
    });
}

// 0x824A9E88
int32_t ContentServer_DeleteBlueprint(uint32_t, uint32_t entry, uint32_t* task)
{
    return StartCall(task, [=] { return content::Take(Kind::Blueprint, static_cast<int32_t>(entry)); });
}

// 0x824AA2A8. The photos everyone shared, or only the given players'. The name has a % on both ends.
int32_t ContentServer_ListPhotos(uint32_t, uint32_t pictureType, uint32_t vehicleType, uint32_t level,
                                 const char16_t* name, const XSystemTime* since, float maxRating, float minRating,
                                 uint32_t flags, bool byOwners, uint32_t ownerCount, const uint64_t* owners,
                                 uint32_t first, uint32_t most, void* total, void* entries, void* count, uint32_t* task)
{
    content::PhotoFilter filter;
    if (flags & 1)
        filter.picture = static_cast<int32_t>(pictureType);
    if (flags & 2)
        filter.vehicle = static_cast<int32_t>(vehicleType);
    if (flags & 4)
        filter.level = static_cast<int32_t>(level);
    if (flags & 8)
        filter.text = TextOf(name);
    std::erase(filter.text, '%');
    if (flags & 0x10)
        filter.since = DateOf(*since);
    if (flags & 0x20)
        filter.highest = maxRating;
    if (flags & 0x40)
        filter.lowest = minRating;
    if (byOwners)
        filter.senders.emplace(owners, owners + ownerCount);
    return StartList<ListedPhoto>(task, Kind::Photo, entries, total, count, most, [=] {
        return byOwners && !ownerCount ? std::optional(content::Page()) : content::Photos(filter, first, most);
    });
}

// 0x824AAA48. The replays sent to the owner, or by the given players.
int32_t ContentServer_ListReplays(uint32_t, uint64_t owner, uint32_t, uint32_t bySenders, uint32_t, const uint64_t*,
                           uint32_t first, uint32_t most, void* total, void* entries, void* count, uint32_t* task)
{
    return StartList<ListedReplay>(task, Kind::Replay, entries, total, count, most,
                                   InboxOf(Kind::Replay, owner, bySenders != 0, first, most));
}

// 0x824AAF70
int32_t ContentServer_CountReplays(uint32_t, uint64_t owner, uint32_t, uint32_t bySenders, uint32_t, const uint64_t*,
                                    void* total, void* result, void* count, uint32_t* task)
{
    return StartCount(task, Kind::Replay, owner, bySenders != 0, total, result, count);
}

// 0x824AB500. The blueprints sent to the owner, or by the given players.
int32_t ContentServer_ListBlueprints(uint32_t, uint64_t owner, uint32_t, uint32_t bySenders, uint32_t, const uint64_t*,
                           uint32_t first, uint32_t most, void* total, void* entries, void* count, uint32_t* task)
{
    return StartList<ListedBlueprint>(task, Kind::Blueprint, entries, total, count, most,
                                      InboxOf(Kind::Blueprint, owner, bySenders != 0, first, most));
}

// 0x824AB880
int32_t ContentServer_CountBlueprints(uint32_t, uint64_t owner, uint32_t, uint32_t bySenders, uint32_t, const uint64_t*,
                                    void* total, void* result, void* count, uint32_t* task)
{
    return StartCount(task, Kind::Blueprint, owner, bySenders != 0, total, result, count);
}
