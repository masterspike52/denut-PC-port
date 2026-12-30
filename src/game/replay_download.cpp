#include "game/replay_download.h"

#include <cstring>

#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/online_services.h"
#include "game/profiles.h"
#include "game/session.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"

namespace
{
constexpr uint32_t kGameClipFacility = 1; // XSTORAGE_FACILITY_GAME_CLIP
constexpr uint32_t kResultsSize = 20;     // XSTORAGE_DOWNLOAD_TO_MEMORY_RESULTS
constexpr uint32_t kPathCapacity = 0x200;
constexpr uint32_t kRatingProperty = 0x20000004; // XPROPERTY_RATING, an int64
constexpr uint32_t kExtraProperty = 0x10008011;
constexpr uint32_t kScoreFlip = 10000000;
constexpr int32_t kOfflineReason = 0x1F; // the leave reasons this hands Class82150178_util_82691D98
constexpr int32_t kDoneReason = 0x29;
constexpr uint32_t kFail = 0x80004005;     // E_FAIL
constexpr uint32_t kDownloadSpare = 0x10000;
constexpr uint32_t kUploadMagic = 0xBEEF;

// What an uploaded replay starts with, 12 bytes on the Xbox.
struct UploadHeader
{
    uint32_t magic;         // 0x00, kUploadMagic
    uint32_t blueprintSize; // 0x04, the blueprint's size
    uint32_t replaySize;    // 0x08, the replay's size
};

// Inlined on the Xbox: forgets the score waiting to be written.
void ResetScore(LeaderboardUpload* upload)
{
    upload->hasPendingScore = 0;
    upload->leaderboardView = 0;
    upload->score = 0;
    upload->invertsScore = 0;
    upload->timeMs = 0;
    upload->invertedRating = 0;
    upload->xuid = 0;
    upload->replaySize = 0;
    upload->writesReplaySize = 0;
    upload->playerCreated = 0;
    upload->matchRequested = 0;
    upload->wantsMatch = 0;
}
} // namespace

// 0x824E6CC8. The download state, made on first use.
ReplayDownloader* Network_util_824E6CC8()
{
    static ReplayDownloader download;
    return &download;
}

// 0x82D01200. Frees the running download and its buffer.
ReplayDownloader::~ReplayDownloader()
{
    if (transfer)
    {
        Mem_Free(transfer);
        transfer = nullptr;
    }
    if (buffer)
    {
        Mem_Free(buffer);
        buffer = nullptr;
        bufferSize = 0;
    }
}

// 0x824E6B98. Starts the download asked for when the first player may play online, then clears the ask.
void ReplaySaving_util_824E6B98(ReplayDownloader* download)
{
    Profile* const player = g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
    if (player && player->multiplayerPrivilege)
    {
        const int32_t pad = player->padIndex;
        if (download->buffer)
        {
            Mem_Free(download->buffer);
            download->buffer = nullptr;
            download->bufferSize = 0;
        }
        // The file is in the Xbox's byte order; turned round and packed again, it can come out a little longer.
        download->bufferSize = download->requestedSize + download->requestedSize / 4 + kDownloadSpare;
        download->buffer = Mem_Alloc(download->bufferSize);
        download->currentLeaderboardId = download->requestedLeaderboardId;
        download->currentXuid = download->requestedXuid;

        // The Xbox writes through a null task when the allocation fails.
        auto* const task = static_cast<ReplayTransfer*>(Mem_Alloc(sizeof(ReplayTransfer)));
        std::memset(task, 0, sizeof(ReplayTransfer));
        download->transfer = task;
        task->pad = static_cast<uint32_t>(pad);
        task->ownerXuid = download->requestedXuid;
        task->buffer = download->buffer;
        task->leaderboardId = download->requestedLeaderboardId;
        task->bufferSize = download->bufferSize;
        ReplaySaving_util_helper_826C6028(download->transfer);
    }
    download->requestedLeaderboardId = 0;
    download->requestedSize = 0;
    download->requestedXuid = 0;
}

// 0x826C5E38. Once the running download finishes, sets its state and reports it.
void ReplaySaving_shared_826C5E38(ReplayTransfer* download)
{
    if (download->state != 1 || download->overlapped.state == kIoPending)
        return;
    download->state = XGetOverlappedResult(&download->overlapped, nullptr, false) == 0 ? 0 : 2;
    if (download->needsFullSize && download->state == 0 && download->transferredSize != download->bufferSize)
        download->state = 2;
    if (download->callback)
        download->callback(download, download->callbackContext, download->state != 2);
}

// 0x826C6028. Builds the replay's server path and starts reading it into the buffer.
void ReplaySaving_util_helper_826C6028(ReplayTransfer* download)
{
    char16_t path[kPathCapacity] = {};
    uint32_t pathLength = kPathCapacity;
    download->needsFullSize = 0; // the Xbox wants the buffer filled, but here it has room to spare
    uint32_t result = ReplaySaving_util_helper_82A05868(download->ownerXuid, kGameClipFacility, &download->leaderboardId,
                                                        sizeof(download->leaderboardId), u"", path, &pathLength);
    download->overlapped = XOverlapped{};
    if (result == 0)
    {
        result = ReplaySaving_util_82A04490(download->pad, path, download->bufferSize, download->buffer, kResultsSize,
                                            download, &download->overlapped);
        if (result == kIoPending)
        {
            download->state = 1;
            download->callback = nullptr;
            download->callbackContext = nullptr;
            return;
        }
    }
    download->error = result;
    download->state = 2;
}

// 0x826C60D8. 0 when the progress can't be had; both of the Xbox's branches on needsFullSize make the same call.
int32_t Group826C60D8(ReplayTransfer* download)
{
    if (download->state != 1)
        return 100;
    uint32_t percent = 0;
    if (Group826C60D8_82A057C8(&download->overlapped, &percent, nullptr, nullptr) != 0)
        return 0;
    return static_cast<int32_t>(percent);
}

// 0x826C5C30
void ReplaySaving_util_826C5C30(StatsUpload* upload)
{
    if (!upload->entries)
        return;
    for (uint32_t i = 0; i < upload->entryCount; ++i)
    {
        StatsWriteEntry& entry = upload->entries[i];
        if (entry.properties)
        {
            upload->deallocate(entry.properties);
            entry.properties = nullptr;
            entry.propertyCount = 0;
        }
    }
    upload->deallocate(upload->entries);
    upload->entries = nullptr;
    upload->entryCount = 0;
}

// 0x823D4E10
void ReplaySaving_util_823D4E10(StatsUpload* upload)
{
    ReplaySaving_util_826C5C30(upload);
    upload->state = 0;
    upload->entryCount = 0;
    upload->xuid = 0;
    upload->callback = nullptr;
    upload->callbackContext = nullptr;
    upload->overlapped = XOverlapped{};
    Mem_Free(upload);
}

// 0x826C5948
StatsUpload* ReplaySaving_util_826C5948(StatsUpload* upload, void** session, void* (*alloc)(uint32_t size),
                                          void (*release)(void* memory))
{
    upload->session = session;
    upload->allocate = alloc;
    upload->deallocate = release;
    upload->error = 0;
    upload->entries = nullptr;
    ReplaySaving_util_826C5C30(upload);
    upload->state = 0;
    upload->entryCount = 0;
    upload->xuid = 0;
    upload->callback = nullptr;
    upload->callbackContext = nullptr;
    upload->overlapped = XOverlapped{};
    return upload;
}

// 0x826C59C0
void ReplaySaving_util_826C59C0(StatsUpload* upload)
{
    if (upload->state != 1 || upload->overlapped.state == kIoPending)
        return;
    if (XGetOverlappedResult(&upload->overlapped, nullptr, false) == 0)
    {
        upload->state = 0;
    }
    else
    {
        upload->state = 2;
        upload->error = XGetOverlappedResult_826F0620(&upload->overlapped);
    }
    if (upload->callback)
        upload->callback(upload, upload->callbackContext, upload->state != 2);
}

// 0x826C5A60
uint32_t ReplaySaving_util_826C5A60(StatsUpload* upload)
{
    upload->overlapped = XOverlapped{};
    const uint32_t result =
        ReplaySaving_util_helper_82C52200(*upload->session, upload->xuid, upload->entryCount, upload->entries, &upload->overlapped);
    if (result == kIoPending)
    {
        upload->state = 1;
        upload->callback = nullptr;
        upload->callbackContext = nullptr;
    }
    else
    {
        upload->error = result;
        upload->state = 2;
    }
    return result;
}

// 0x826C5AE8
void ReplaySaving_util_826C5AE8(StatsUpload* upload, uint32_t view, uint32_t count)
{
    for (uint32_t i = 0; i < upload->entryCount; ++i)
    {
        StatsWriteEntry& entry = upload->entries[i];
        if (!entry.properties)
        {
            entry.viewId = view;
            entry.propertyCount = count;
            entry.properties = static_cast<XUserProperty*>(upload->allocate(sizeof(XUserProperty) * count));
            std::memset(entry.properties, 0, sizeof(XUserProperty) * count);
            return;
        }
        if (entry.viewId == view)
        {
            if (entry.propertyCount != count)
            {
                upload->deallocate(entry.properties);
                entry.properties = static_cast<XUserProperty*>(upload->allocate(sizeof(XUserProperty) * count));
                std::memset(entry.properties, 0, sizeof(XUserProperty) * count);
                entry.propertyCount = count;
            }
            return;
        }
    }
}

// 0x826C5CD0
bool ReplaySaving_util_826C5CD0(StatsUpload* upload, uint32_t view, uint32_t property, int32_t value)
{
    XUserData* const data = ReplaySaving_util_826C5D30(upload, view, property);
    if (!data)
        return false;
    data->payload.asInt32 = value;
    data->type = 1;
    return true;
}

// 0x826C5D30
XUserData* ReplaySaving_util_826C5D30(StatsUpload* upload, uint32_t view, uint32_t property)
{
    if (!upload->entries)
        return nullptr;
    for (uint32_t i = 0; i < upload->entryCount; ++i)
    {
        StatsWriteEntry& entry = upload->entries[i];
        if (entry.viewId != view)
            continue;
        for (uint32_t j = 0; j < entry.propertyCount; ++j)
        {
            XUserProperty& slot = entry.properties[j];
            if (!slot.propertyId)
            {
                slot.propertyId = property;
                return &slot.propertyValue;
            }
            if (slot.propertyId == property)
                return &slot.propertyValue;
        }
    }
    return nullptr;
}

// 0x821BCFB8. The upload state, made on first use.
LeaderboardUpload* Common_util_821BCFB8()
{
    static LeaderboardUpload upload;
    return &upload;
}

// 0x82D00C80
LeaderboardUpload::~LeaderboardUpload()
{
    if (statsWrite)
    {
        ReplaySaving_util_823D4E10(statsWrite);
        statsWrite = nullptr;
    }
    if (transfer)
    {
        Mem_Free(transfer);
        transfer = nullptr;
    }
}

// 0x823D4E70. The rating holds invertedRating's low 4 bits on top, the score (flipped by invertsScore) above and
// -timeMs below.
bool ReplaySaving_Update_helper_823D4E70(LeaderboardUpload* upload)
{
    LiveSession* const session = g_statsParty->session;
    void** const handle = session ? &session->handle : nullptr;
    if (upload->statsWrite || !handle)
        return false;
    void* const block = Mem_Alloc(sizeof(StatsUpload));
    upload->statsWrite = block ? ReplaySaving_util_826C5948(static_cast<StatsUpload*>(block), handle, Mem_Alloc_thunk,
                                                       j_Mem_Free)
                          : nullptr;
    StatsUpload* const write = upload->statsWrite;
    const uint64_t xuid = upload->xuid;
    // The Xbox goes on through a null write when the allocation fails.
    ReplaySaving_util_826C5C30(write);
    write->entries = static_cast<StatsWriteEntry*>(write->allocate(sizeof(StatsWriteEntry)));
    *write->entries = {};
    write->entryCount = 1;
    write->xuid = xuid;
    ReplaySaving_util_826C5AE8(write, upload->leaderboardView, upload->writesReplaySize ? 2 : 1);
    const uint64_t top = static_cast<uint64_t>(upload->invertedRating & 0xF) << 60;
    const uint32_t score = upload->invertsScore ? kScoreFlip - upload->score : upload->score;
    if (XUserData* const rating = ReplaySaving_util_826C5D30(write, upload->leaderboardView, kRatingProperty))
    {
        rating->type = 2;
        const uint64_t value =
            (static_cast<uint64_t>(score) << 32 | static_cast<uint32_t>(0u - upload->timeMs)) | top;
        rating->payload.asInt64 = static_cast<int64_t>(value);
    }
    if (upload->writesReplaySize)
        ReplaySaving_util_826C5CD0(write, upload->leaderboardView, kExtraProperty, upload->replaySize);
    ReplaySaving_util_826C5A60(write);
    return true;
}

// 0x82267A00
void ReplaySaving_Update_helper_82267A00(LeaderboardUpload* upload)
{
    MultiplayerSession* const party = g_statsParty;
    Profile* const player = g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
    if (upload->statsWrite)
        ReplaySaving_util_826C59C0(upload->statsWrite);
    if (upload->transfer)
    {
        ReplaySaving_shared_826C5E38(upload->transfer);
        const int32_t state = upload->transfer->state;
        if (state == 0 || state == 2)
        {
            Mem_Free(upload->transfer);
            upload->transfer = nullptr;
            if (upload->buffer)
            {
                Mem_Free(upload->buffer);
                upload->buffer = nullptr;
                upload->bufferSize = 0;
            }
            if (state == 2)
                upload->transferFailed = 1;
        }
    }

    if (!player || !player->multiplayerPrivilege)
    {
        if (party->state)
            Class82150178_util_82691D98(party, kOfflineReason);
        if (upload->hasPendingScore)
        {
            ResetScore(upload);
            upload->scoreDropped = 0;
        }
    }

    const int32_t state = party->state;
    if (!state)
    {
        if (!upload->wantsMatch || !player)
            return;
        if (upload->matchRequested)
        {
            ResetScore(upload);
            upload->scoreDropped = 1;
        }
        else
        {
            LiveCreateMatch(party, player->padIndex, 1, false, false, false, true, false, false, false, false, false, 0, 1,
                            false, false);
            upload->matchRequested = 1;
        }
        return;
    }
    if (state != 5)
        return;

    if (upload->hasPendingScore && player)
    {
        LiveSession* const session = party->session;
        if ((!session || !session->startState) && !upload->playerCreated)
        {
            upload->playerCreated = 1;
            Common_util_8267BB18(party->vf2(player, party->mode != 3));
            // The Xbox reads the session again without checking it.
            if (party->session->mode == 1)
                party->session->shouldBeStarted = 1;
        }
        else if (session && session->startState == 2 && ReplaySaving_Update_helper_823D4E70(upload))
        {
            ResetScore(upload);
        }
        return;
    }
    if (upload->wantsMatch)
        return;

    if (StatsUpload* const write = upload->statsWrite)
    {
        if (write->state == 1)
            return;
        if (write->state < 3)
        {
            ReplaySaving_util_823D4E10(write);
            upload->statsWrite = nullptr;
        }
    }
    if (party->session && party->session->startState == 2)
        party->session->vf9();
    if (!party->session || !party->session->startState)
        Class82150178_util_82691D98(party, kDoneReason);
}

// 0x823D4FF8. The board read's verdict: 1 when the rating beats a row above the player's own. The Xbox also takes it for
// an empty board, denut for one with fewer rows than kReplayPlaces and none of the player's.
void UsesStr_leaderboard_upload_replay_callback(StatsReadTask* task, int32_t, bool success)
{
    LeaderboardUpload* const upload = Common_util_821BCFB8();
    uint32_t result = 2;
    if (!success)
    {
        result = 3;
    }
    else
    {
        const uint32_t viewId = task->specCount ? task->specList[0].viewId : 0;
        const XUserStatsView* const view = MultiplayerPrompts_util_826C4F60(task, viewId);
        const uint32_t count = view ? view->rowCount : 0;
        if (count < kReplayPlaces)
            result = 1;
        for (uint32_t i = 0; i < count; ++i)
        {
            const XUserStatsView* const found = MultiplayerPrompts_util_826C4F60(task, viewId);
            const bool inView = found && i < found->rowCount;
            const uint64_t xuid = inView ? found->rows[i].xuid : 0;
            const int64_t rating = inView ? found->rows[i].rating : 0;
            if (static_cast<int64_t>(upload->expectedRating) > rating)
            {
                result = 1;
                break;
            }
            if (upload->ownRowXuid == xuid)
            {
                result = 2;
                break;
            }
        }
    }
    upload->readVerdict = result;
}

// 0x823D5100. Packs the blueprint and the replay behind a 12-byte header and starts writing it to the board's view.
void UsesStr_leaderboard_upload_replay_helper(LeaderboardUpload* upload, void* buffer, uint32_t size, uint32_t view,
                                              void* blueprint, uint32_t blueprintSize)
{
    upload->transferFailed = 0;
    Profile* const player = g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
    if (!player)
        return;
    upload->bufferSize = size + blueprintSize + sizeof(UploadHeader);
    auto* const data = static_cast<uint8_t*>(Mem_Alloc(upload->bufferSize));
    upload->buffer = data;
    const UploadHeader header = {kUploadMagic, blueprintSize, size};
    std::memcpy(data, &header, sizeof(header));
    uint8_t* out = data + sizeof(header);
    if (blueprintSize)
    {
        std::memcpy(out, blueprint, blueprintSize);
        out += blueprintSize;
    }
    std::memcpy(out, buffer, size);

    // The Xbox writes through a null task when the allocation fails.
    auto* const task = static_cast<ReplayTransfer*>(Mem_Alloc(sizeof(ReplayTransfer)));
    std::memset(task, 0, sizeof(ReplayTransfer));
    upload->transfer = task;
    task->bufferSize = upload->bufferSize;
    task->ownerXuid = 0;
    task->leaderboardId = view;
    task->buffer = upload->buffer;
    task->pad = static_cast<uint32_t>(player->padIndex);
    UsesStr_leaderboard_upload_replay_helper_826C5EF0(upload->transfer);
}

// 0x826C5EF0. Builds the board's server path and starts writing the buffer there.
void UsesStr_leaderboard_upload_replay_helper_826C5EF0(ReplayTransfer* upload)
{
    char16_t path[kPathCapacity] = {};
    uint32_t pathLength = kPathCapacity;
    upload->needsFullSize = 0;
    uint32_t result = Group824C3C58(upload->pad)
                          ? Group82A057D0(upload->pad, kGameClipFacility, &upload->leaderboardId, sizeof(upload->leaderboardId), u"",
                                          path, &pathLength)
                          : kFail;
    upload->overlapped = XOverlapped{};
    if (result == 0)
    {
        result = UsesStr_leaderboard_upload_replay_helper_82A049F8(upload->pad, path, upload->bufferSize, upload->buffer,
                                                                    &upload->overlapped);
        if (result == kIoPending)
        {
            upload->state = 1;
            upload->callback = nullptr;
            upload->callbackContext = nullptr;
            return;
        }
    }
    upload->error = result;
    upload->state = 2;
}

// 0x824E6048
StatsReadRequest::~StatsReadRequest() = default;

// 0x824E6218. Returns the read's id; the callback finds the player by it.
int32_t MultiplayerPrompts_Update_helper_824E6218(StatsReadQueue* reads, uint64_t xuid)
{
    StatsReadRequest read;
    read.kind = kSkillRead;
    read.callback = MultiplayerPrompts_Update_callback_824CB4B8;
    read.id = reads->nextId++;
    read.xuids.push_back(xuid);
    read.viewIds.push_back(kSkillView);
    read.columnIds.push_back(kSkillColumn);
    read.columnIds.push_back(kMuColumn);
    read.columnIds.push_back(kSigmaColumn);
    reads->requests.push_back(read);
    return read.id;
}

// 0x824E60C0
int32_t Class8214D060_util_824E60C0(StatsReadQueue* reads, uint32_t view, uint32_t count, uint32_t start,
                                    StatsTaskCallback callback)
{
    StatsReadRequest read;
    read.rowCount = count;
    read.startRank = start;
    read.callback = callback;
    read.id = reads->nextId++;
    read.viewIds.push_back(view);
    read.columnIds.push_back(kAttachmentSizeColumn);
    reads->requests.push_back(read);
    return read.id;
}

// 0x824E6158
int32_t Class8214D060_util_helper_824E6158(StatsReadQueue* reads, uint32_t view, uint32_t count, uint64_t xuid)
{
    StatsReadRequest read;
    read.kind = 2;
    read.rowCount = count;
    read.callback = Leaderboard_OnReadComplete;
    read.id = reads->nextId++;
    read.xuids.push_back(xuid);
    read.viewIds.push_back(view);
    read.columnIds.push_back(kAttachmentSizeColumn);
    reads->requests.push_back(read);
    return read.id;
}

// 0x824E5F08
int32_t Class8214D060_util_helper_824E5F08(StatsReadQueue* reads, uint32_t view, uint32_t count,
                                           const uint64_t* xuids)
{
    StatsReadRequest read;
    read.kind = 1;
    read.callback = Leaderboard_OnReadComplete;
    read.id = reads->nextId++;
    read.xuids.assign(xuids, xuids + count);
    read.viewIds.push_back(view);
    read.columnIds.push_back(kAttachmentSizeColumn);
    reads->requests.push_back(read);
    return read.id;
}

// 0x824E6A28. Drops the first queued read with the id; one that's already running goes on.
void Class8214D060_util(StatsReadQueue* reads, int32_t id)
{
    for (auto it = reads->requests.begin(); it != reads->requests.end(); ++it)
    {
        if (it->id == id)
        {
            reads->requests.erase(it);
            return;
        }
    }
}

// 0x8226C0B8. The read queue, made on first use.
StatsReadQueue* Common_util_8226C0B8()
{
    static StatsReadQueue reads;
    return &reads;
}

// 0x82D01150. Deletes the three tasks; the queue goes with its member's destructor.
StatsReadQueue::~StatsReadQueue()
{
    delete aroundRead;
    aroundRead = nullptr;
    delete xuidsRead;
    xuidsRead = nullptr;
    delete rankRead;
    rankRead = nullptr;
}

namespace
{
constexpr uint32_t kReadInterval = 1000; // milliseconds between reads
constexpr uint32_t kMaxXuids = 0x65;

// Steps a running task, else deletes it.
template <class Task> void StepTask(Task*& task)
{
    if (!task)
        return;
    if (task->state == 1)
    {
        task->vf1();
    }
    else
    {
        delete task;
        task = nullptr;
    }
}

uint32_t FindSpec(const StatsReadTask* task, uint32_t view)
{
    uint32_t index = 0;
    while (index < task->specCount && task->specList[index].viewId != view)
        ++index;
    return index;
}

void AddXuid(StatsReadByXuids* task, uint64_t xuid)
{
    if (task->xuidCount < kMaxXuids)
        task->xuids[task->xuidCount++] = xuid;
}
} // namespace

// 0x8225E598. With no task, starts the next queued read a second after the last one; else steps the tasks.
void ReplaySaving_Update_helper(StatsReadQueue* reads)
{
    if (!reads->xuidsRead && !reads->aroundRead && !reads->rankRead)
    {
        const uint32_t now = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
        if (now - reads->lastStartTime > kReadInterval && !reads->requests.empty())
            ReplaySaving_Update_helper_824E65D0(reads);
        return;
    }
    StepTask(reads->xuidsRead);
    StepTask(reads->aroundRead);
    StepTask(reads->rankRead);
}

// 0x824E65D0. Makes the front read's task, fills and starts it, then drops the read from the queue.
void ReplaySaving_Update_helper_824E65D0(StatsReadQueue* reads)
{
    const StatsReadRequest& read = reads->requests.front();
    StatsReadTask* task = nullptr;
    switch (read.kind)
    {
    case 1:
        reads->xuidsRead = new StatsReadByXuids();
        for (const uint64_t xuid : read.xuids)
            AddXuid(reads->xuidsRead, xuid);
        task = reads->xuidsRead;
        break;
    case 0:
        // The Xbox writes through a null task when the allocation fails, here and in kind 2.
        reads->rankRead = new StatsReadFromRank();
        reads->rankRead->startRank = read.startRank;
        reads->rankRead->rowCount = read.rowCount;
        task = reads->rankRead;
        break;
    case 2:
        reads->aroundRead = new StatsReadAroundXuid();
        reads->aroundRead->xuid = read.xuids.front();
        reads->aroundRead->rowCount = read.rowCount;
        task = reads->aroundRead;
        break;
    case 3:
        reads->xuidsRead = new StatsReadByXuids();
        AddXuid(reads->xuidsRead, read.xuids.front());
        task = reads->xuidsRead;
        break;
    default:
        break;
    }
    if (task)
    {
        ReplaySaving_Update_helper_826C4B20(task, static_cast<uint32_t>(read.viewIds.size()));
        ReplaySaving_Update_helper_824E62F8(task, &read);
        task->vf2(read.callback, read.id);
    }
    reads->lastStartTime = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
    reads->requests.pop_front();
}

// 0x824E62F8. Adds a spec for each view the read asks for, holding the read's columns.
void ReplaySaving_Update_helper_824E62F8(StatsReadTask* task, const StatsReadRequest* read)
{
    for (const uint32_t view : read->viewIds)
    {
        if (read->columnIds.empty())
        {
            if (FindSpec(task, view) >= task->specCount && task->specCount < task->specCapacity)
                task->specList[task->specCount++].viewId = view;
            continue;
        }
        for (const uint32_t column : read->columnIds)
        {
            const uint32_t index = FindSpec(task, view);
            if (index >= task->specCount)
            {
                if (task->specCount < task->specCapacity)
                {
                    XUserStatsSpec& spec = task->specList[task->specCount++];
                    spec.viewId = view;
                    spec.columnCount = 1;
                    spec.columnIds[0] = static_cast<uint16_t>(column);
                }
            }
            else if (task->specList[index].columnCount < 64)
            {
                XUserStatsSpec& spec = task->specList[index];
                spec.columnIds[spec.columnCount++] = static_cast<uint16_t>(column);
            }
        }
    }
}
