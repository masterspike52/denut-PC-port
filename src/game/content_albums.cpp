#include "game/content_albums.h"

#include <atomic>
#include <string>
#include <cstring>
#include <new>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/asset_names.h"
#include "core/frame_timer.h"
#include "core/io/async_file_system.h"
#include "core/io/content_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/frontend.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/replays.h"
#include "game/session.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "platform/platform.h"

int32_t g_uploadsInFlight; // 0x82E19BE4

namespace
{
constexpr int32_t kFail = static_cast<int32_t>(0x80004005); // E_FAIL
constexpr uint32_t kNoTask = 0xFFFFFFFF;
constexpr uint32_t kNoDatabase = 255;
constexpr uint32_t kThumbnailSize = 0x4000;
constexpr int64_t kFourDays = -3456000000000LL; // in 100 ns FILETIME units
constexpr uint32_t kFriendSize = 196;           // XONLINE_FRIEND
constexpr uint32_t kFriendPending = 0x40000000;
constexpr uint32_t kFriendRequested = 0x80000000;
constexpr uint32_t kTagSize = 128;
constexpr int32_t kTagTextSize = 2048;
constexpr uint32_t kMaxThumbnailSize = 0x3D00; // what a content thumbnail can hold
constexpr double kLoadKeepMs = 1000.0;
constexpr char16_t kYearFirstTag[] = u"%04hu/%02hu/%02hu %02hu:%02hu - %ls -%ls";
constexpr char16_t kDayFirstTag[] = u"%02hu/%02hu/%04hu %02hu:%02hu - %ls -%ls";

uint8_t s_photoAlbumCreated;        // 0x82E19AEE
PhotoAlbum* s_photoAlbum;           // 0x82E19BEC
uint8_t s_replayAlbumCreated;       // 0x82E19AEF
ReplayAlbum* s_replayAlbum;         // 0x82E19BF0
uint8_t s_contentShareCreated;      // 0x82E19BF8
ContentShare* s_contentShare;       // 0x82E19BF4
uint8_t s_replayShareCreated;       // 0x82E19BF9
ReplayShare* s_replayShare;         // 0x82E19BFC
uint8_t s_blueprintInboxCreated;    // 0x82E19BFA
BlueprintInbox* s_blueprintInbox;   // 0x82E19C00
uint8_t s_blueprintOutboxCreated;   // 0x82E19BFB
BlueprintOutbox* s_blueprintOutbox; // 0x82E19C04

bool IsOnline(const Profile* profile)
{
    return profile && (profile->multiplayerPrivilege == 2 || profile->multiplayerPrivilege == 1);
}

// Inlined into both GetEntryInfo functions: the content's thumbnail from the profile's storage device.
void GetThumbnail(const AssetId* id, void* thumbnail, uint32_t* thumbnailSize)
{
    Profile* player = g_session.players[0];
    if (!Profile_IsContentDeviceReady(player) || Profile_GetContentDatabase(player) == kNoDatabase)
        return;
    const auto device = static_cast<uint8_t>(Profile_GetContentDatabase(player));
    if (AssetDatabase* database = FileManager_FindDatabase(g_fileManager, device))
        ContentDatabase_GetThumbnail(database, id, thumbnail, thumbnailSize);
}

// Inlined into both GetEntryInfo functions: copies "" the way strncpy_s would.
void ClearName(char* name, uint32_t size)
{
    if (name && size)
        name[0] = 0;
}

const char16_t* SkipSpaces(const char16_t* text)
{
    while (*text == u' ' || (*text >= u'\t' && *text <= u'\r'))
        ++text;
    return text;
}

// Reads a photo's or replay's tag, "%hu/%hu/%hu %hu:%hu - %[^-] -" and a title to its end; false before the last dash's
// text. A title that doesn't fit is left empty.
bool ReadTag(const char16_t* tag, uint16_t* const (&numbers)[5], char16_t* title, uint32_t size)
{
    constexpr char16_t kSeparators[] = u"// :";
    for (int32_t i = 0; i < 5; ++i)
    {
        tag = SkipSpaces(tag);
        if (*tag < u'0' || *tag > u'9')
            return false;
        uint32_t number = 0;
        for (; *tag >= u'0' && *tag <= u'9'; ++tag)
            number = number * 10 + (*tag - u'0');
        *numbers[i] = static_cast<uint16_t>(number);
        if (i < 4 && kSeparators[i] != u' ' && *tag++ != kSeparators[i])
            return false;
    }
    tag = SkipSpaces(tag);
    if (*tag != u'-')
        return false;
    tag = SkipSpaces(tag + 1);
    if (!*tag || *tag == u'-')
        return false;
    while (*tag && *tag != u'-')
        ++tag;
    if (*tag)
        WString_CopyS(title, size, tag + 1);
    return true;
}

// The tag parsers: day first, then year first when that fails or reads a year below 100.
bool ParseTag(const char16_t* tag, char16_t* title, uint32_t size, XSystemTime* date)
{
    XSystemTime local = {};
    if (title && size)
        title[0] = 0;
    if (!date)
        date = &local;
    std::memset(date, 0, sizeof(XSystemTime));
    if (!title)
        size = 0;
    bool wasRead = ReadTag(tag, {&date->day, &date->month, &date->year, &date->hour, &date->minute}, title, size);
    if (!wasRead || date->year < 100)
        wasRead = ReadTag(tag, {&date->year, &date->month, &date->day, &date->hour, &date->minute}, title, size);
    date->second = 0;
    date->milliseconds = 0;
    date->dayOfWeek = 0;
    return wasRead;
}

// The compare functions: newest first, from each slot's tag.
uint64_t SlotTime(const SaveSlotAlbum* album, int32_t slot, bool (*parse)(const char16_t*, char16_t*, uint32_t,
                                                                             XSystemTime*))
{
    char16_t tag[128] = {};
    AssetId id = 0;
    XSystemTime date;
    uint64_t time = 0;
    SaveSlotAlbum_GetSlotAssetId(album, slot, &id, nullptr, 0);
    Storage_GetAssetTitle(&id, tag, 128, g_session.players[0]);
    parse(tag, nullptr, 0, &date);
    SystemTimeToFileTime(&date, &time);
    return time;
}

int CompareNewestFirst(uint64_t a, uint64_t b)
{
    const int32_t order = CompareFileTime(&a, &b);
    return order > 0 ? -1 : (order < 0 ? 1 : 0);
}

// Inlined into both Update functions: frees the finished loads, at once when flushing and else a second after
// they finished.
template <typename Load>
void FreeFinishedLoads(Array* loads, bool flush)
{
    const int64_t now = platform::QueryCounter() - g_bootTimestamp;
    for (uint16_t i = 0; i < Array_Count(loads);)
    {
        auto** slot = reinterpret_cast<Load**>(loads->begin + loads->elementSize * i);
        Load* load = *slot;
        bool expired = false;
        if (load->isFinished)
        {
            std::atomic_thread_fence(std::memory_order_acquire);
            const double elapsedMs = static_cast<double>(static_cast<uint64_t>(now - load->finishTime)) /
                                     (static_cast<double>(g_frameTimer) * 0.001);
            expired = flush || elapsedMs > kLoadKeepMs;
        }
        if (!expired)
        {
            ++i;
            continue;
        }
        if (load->result.succeeded)
            Asset_Release(load->asset);
        Mem_Free(load);
        Array_RemoveElement(loads, slot);
    }
}
} // namespace

SaveSlotAlbum::SaveSlotAlbum(uint32_t count, const char* name)
{
    usedSlots = Array_Create(sizeof(int32_t), count);
    slotCount = count;
    size_t i = 0;
    while (i < sizeof(slotNamePrefix) && (slotNamePrefix[i] = name[i]) != 0)
        ++i;
    if (i == sizeof(slotNamePrefix))
        slotNamePrefix[i - 1] = 0;
}

// 0x824A3040
SaveSlotAlbum::~SaveSlotAlbum()
{
    Mem_Free(usedSlots);
}

// 0x824A31A8. The slot behind entry index, which isn't checked against the count.
bool SaveSlotAlbum_GetEntryAssetId(const SaveSlotAlbum* album, uint32_t index, AssetId* id, char* name, uint32_t size)
{
    const int32_t slot =
        *reinterpret_cast<const int32_t*>(album->usedSlots->begin + album->usedSlots->elementSize * index);
    if (slot < 0 || slot >= static_cast<int32_t>(album->slotCount))
        return false;
    SaveSlotAlbum_GetSlotAssetId(album, slot, id, name, size);
    return true;
}

// 0x824A3200. Fetches the entry's thumbnail into thumbnail from the first player's storage.
bool SaveSlotAlbum_FetchEntryThumbnail(const SaveSlotAlbum* album, uint32_t index, void* thumbnail,
                                 uint32_t* thumbnailSize, IoCallback callback, void* userData)
{
    AssetId id = 0;
    if (!SaveSlotAlbum_GetEntryAssetId(album, index, &id, nullptr, 0))
        return false;
    const AssetKey key(id);
    Profile* const player = g_session.players[0];
    auto* const request = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(request, 0, sizeof(AssetRequestData));
    request->callback = callback;
    request->callbackData = userData;
    request->thumbnail = thumbnail;
    request->thumbnailSize = thumbnailSize;
    AssetRequest_PostThumbnail(&key, static_cast<uint8_t>(Profile_GetContentDatabase(player)), request);
    IoThread_Kick();
    return true;
}

// 0x824A32B0
bool SaveSlotAlbum_GetSlotAssetId(const SaveSlotAlbum* album, int32_t slot, AssetId* id, char* name, uint32_t size)
{
    char local[260] = {};
    if (!name)
    {
        name = local;
        size = sizeof(local);
    }
    String_Printf(name, size, "%s_%d", album->slotNamePrefix, slot);
    *id = AssetId_FromName(name, 0);
    return true;
}

// 0x824A3338
bool SaveSlotAlbum_FindFreeSlotAssetId(const SaveSlotAlbum* album, AssetId* id, char* name, uint32_t size)
{
    if (Array_Count(album->usedSlots) >= album->slotCount)
        return false;
    for (int32_t slot = 0; slot < static_cast<int32_t>(album->slotCount); ++slot)
    {
        bool used = false;
        for (const uint8_t* at = album->usedSlots->begin; at < album->usedSlots->end; at += sizeof(int32_t))
        {
            if (*reinterpret_cast<const int32_t*>(at) == slot)
            {
                used = true;
                break;
            }
        }
        if (!used)
        {
            SaveSlotAlbum_GetSlotAssetId(album, slot, id, name, size);
            return true;
        }
    }
    return false;
}

// 0x824A30A0. Lists the slots on the first player's storage device, then sorts them.
void ReplayAlbum_FindSaved(SaveSlotAlbum* album)
{
    album->usedSlots->end = album->usedSlots->begin;
    if (!g_session.hasFirstPlayer)
        return;
    Profile* player = g_session.players[0];
    if (player->isGuest || player->isSignedOut)
        return;
    if (Profile_IsContentDeviceReady(player))
    {
        for (int32_t i = 0; i < static_cast<int32_t>(album->slotCount); ++i)
        {
            AssetId id = 0;
            SaveSlotAlbum_GetSlotAssetId(album, i, &id, nullptr, 0);
            if (Storage_ContainsAsset(&id, g_session.players[0], false, false))
                *static_cast<int32_t*>(Array_Push(&album->usedSlots)) = i;
        }
    }
    Array_Sort(album->usedSlots, album->GetCompareFunction());
}

// 0x824A7AB8
ContentUpload::ContentUpload()
{
    transferMovedTime = -1.0f;
    isUploading = 0;
    uploadData = nullptr;
    createTask = 0;
    onUploaded = nullptr;
    uploadUserData = nullptr;
    transferTask = 0;
    transferProgress = 0;
    *static_cast<ContentTaskListener**>(Array_Push(&ContentService_Get()->listeners)) = this;
}

// 0x824A7B48
ContentUpload::~ContentUpload() = default;

void ContentUpload::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826B9BC8
bool ContentUpload::OnDownloadFinished(uint32_t*, int32_t, uint32_t)
{
    return false;
}

// 0x824A8060. The transfer has finished.
bool ContentUpload::OnUploadFinished(uint32_t* task, int32_t result, uint32_t)
{
    if (*task == transferTask && isUploading)
    {
        ReleaseUploadData(uploadData);
        isUploading = 0;
        uploadData = nullptr;
        createTask = 0;
        transferTask = kNoTask;
        --g_uploadsInFlight;
        onUploaded(result >= 0, uploadUserData, result);
    }
    return true;
}

// 0x826B9BD0
bool ContentUpload::HasTransfer()
{
    return true;
}

// 0x824A7E08. The upload has been created; when HasTransfer says so, the data's transfer starts.
void ContentUpload::OnTaskFinished(int32_t result, void*)
{
    bool ok = result >= 0;
    const bool transfer = HasTransfer();
    createTask = 0;
    if (transfer)
    {
        if (result >= 0)
        {
            result = ContentManager_BeginUpload(transferTask, uploadData, uploadSize, 0, 0, 0, 0);
            ok = ok && result >= 0;
            transferMovedTime = -1.0f;
        }
        if (ok)
            return;
        ReleaseUploadData(uploadData);
        uploadData = nullptr;
        createTask = 0;
    }
    isUploading = 0;
    transferTask = kNoTask;
    --g_uploadsInFlight;
    onUploaded(ok, uploadUserData, result);
}

// 0x824A7B98. Cancels a running upload and releases its data without telling its callback.
void ContentUpload_CancelUpload(ContentUpload* upload)
{
    if (!upload->isUploading)
        return;
    ContentService* const service = ContentService_Get();
    if (upload->createTask)
        ContentService_CancelTask(service, upload->createTask);
    if (upload->uploadData && upload->HasTransfer())
        upload->ReleaseUploadData(upload->uploadData);
    upload->uploadData = nullptr;
    upload->isUploading = 0;
    upload->createTask = 0;
    upload->transferTask = kNoTask;
    --g_uploadsInFlight;
}

// 0x824A7C50
bool ContentUpload_StartUpload(ContentUpload* upload, Profile* profile, const void* params, ContentCallback callback,
                                 void* userData, bool unk)
{
    uint32_t task = 0;
    ContentService* service = ContentService_Get();
    if (!IsOnline(profile) || !service->isRunning || upload->isUploading || (unk && ContentManager_IsUploading()))
    {
        if (callback)
            callback(false, userData, kFail);
        return false;
    }
    const int32_t result = upload->BeginUpload(profile, params, &upload->transferTask, &task);
    if (result < 0)
    {
        if (upload->HasTransfer())
            upload->ReleaseUploadData(upload->uploadData);
        if (callback)
            callback(false, userData, result);
        return false;
    }
    if (ContentService_RegisterTask(service, task, upload, nullptr))
    {
        upload->onUploaded = callback;
        upload->uploadUserData = userData;
        upload->isUploading = 1;
        upload->createTask = task;
        ++g_uploadsInFlight;
        return true;
    }
    if (upload->HasTransfer())
        upload->ReleaseUploadData(upload->uploadData);
    return false;
}

// 0x824A7F18. Gives up on a transfer that is offline or has not moved for ten seconds.
void ContentUpload_GiveUpIfStalled(ContentUpload* upload)
{
    uint32_t progress[6] = {};
    if (!upload->isUploading || ContentManager_GetUploadProgress(upload->transferTask, progress) < 0)
        return;
    bool stalled = false;
    if (upload->transferMovedTime < 0.0f)
    {
        upload->transferMovedTime = Time_SinceStartup();
        upload->transferProgress = progress[5];
    }
    else if (Time_SinceStartup() - upload->transferMovedTime > 10.0f)
    {
        if (upload->transferProgress == progress[5])
        {
            stalled = true;
        }
        else
        {
            upload->transferMovedTime = Time_SinceStartup();
            upload->transferProgress = progress[5];
        }
    }
    if ((g_session.hasFirstPlayer && !IsOnline(g_session.players[0])) || stalled)
    {
        upload->ReleaseUploadData(upload->uploadData);
        upload->isUploading = 0;
        upload->uploadData = nullptr;
        upload->createTask = 0;
        upload->transferTask = kNoTask;
        --g_uploadsInFlight;
        upload->onUploaded(false, upload->uploadUserData, kFail);
    }
}

// 0x824A6AA0
void ContentRequest::OnTaskFinished(int32_t result, void* userData)
{
    if (onFinished)
        onFinished(result >= 0, userData, result);
}

// 0x824A70B8
ContentListing::ContentListing()
{
    totalEntries = 0;
    listedCount = 0;
    isFetching = 0;
    listedEnd = 0;
    fetchTask = kNoTask;
    isListing = 0;
    listingTask = 0;
    onListed = nullptr;
    listedUserData = nullptr;
    onFetched = nullptr;
    fetchedUserData = nullptr;
    onDataRead = nullptr;
    dataReadUserData = nullptr;
    fetchMovedTime = -1.0f;
    countRequest.isRunning = 0;
    countRequest.task = 0;
    fetchProgress = 0;
    *static_cast<ContentTaskListener**>(Array_Push(&ContentService_Get()->listeners)) = this;
}

// 0x824A7180
ContentListing::~ContentListing() = default;

void ContentListing::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A78F0. An entry's data has arrived.
bool ContentListing::OnDownloadFinished(uint32_t* task, int32_t result, uint32_t)
{
    if (*task != fetchTask || !isFetching)
        return false;
    isFetching = 0;
    if (onFetched)
        onFetched(result >= 0, fetchedUserData, result);
    fetchTask = kNoTask;
    return true;
}

// 0x826B9BD0
bool ContentListing::OnUploadFinished(uint32_t*, int32_t, uint32_t)
{
    return true;
}

// 0x824A7770. The listing is in.
void ContentListing::OnTaskFinished(int32_t result, void*)
{
    isListing = 0;
    listedEnd = result >= 0 ? listedCount + firstEntry : 0;
    if (onListed)
        onListed(result >= 0, listedUserData, result);
}

// 0x824A7320
bool ContentListing_StartQuery(ContentListing* listing, Profile* profile, const void* queryParams, uint32_t first, uint32_t maxCount,
                        ContentCallback callback, void* userData)
{
    uint32_t task = 0;
    ContentService* service = ContentService_Get();
    if (IsOnline(profile) && service->isRunning && !listing->isListing &&
        listing->BeginListing(profile, queryParams, first, maxCount, &task) >= 0)
    {
        ContentService_RegisterTask(service, task, listing, nullptr);
        listing->firstEntry = first;
        listing->isListing = 1;
        listing->onListed = callback;
        listing->listedUserData = userData;
        listing->listingTask = task;
        return true;
    }
    if (callback)
        callback(false, userData, kFail);
    return false;
}

// 0x824A7438. Cancels the listing, and forgets it and any fetch; the fetch's task isn't cancelled.
void ContentListing_CancelQuery(ContentListing* listing)
{
    bool cancelled = false;
    if (listing->isListing)
    {
        ContentService_CancelTask(ContentService_Get(), listing->listingTask);
        cancelled = true;
    }
    if (listing->isFetching)
        cancelled = true;
    if (!cancelled)
        return;
    listing->isFetching = 0;
    listing->isListing = 0;
    listing->fetchTask = kNoTask;
    listing->listingTask = 0;
    listing->firstEntry = 0;
    listing->listedEnd = 0;
    listing->totalEntries = 0;
    listing->listedCount = 0;
}

// 0x824A74C8. Starts fetching entry index's data.
bool ContentListing_FetchEntryData(ContentListing* listing, uint32_t index, ContentCallback callback, void* userData)
{
    if (!listing->isListing && !listing->isFetching && !ContentManager_IsDownloading())
    {
        listing->fetchTask = listing->GetEntryTask(index);
        listing->onFetched = callback;
        listing->isFetching = 1;
        listing->fetchedUserData = userData;
        if (ContentManager_BeginDownload(listing->GetEntryTask(index), 0, 1, 0, 0, 0, 0) >= 0)
        {
            listing->fetchMovedTime = -1.0f;
            return true;
        }
        listing->fetchTask = 0;
        listing->isFetching = 0;
        listing->fetchMovedTime = -1.0f;
    }
    if (callback)
        callback(false, userData, kFail);
    return false;
}

// 0x824A75D0. Reads the fetched data into a new buffer for onDataRead.
void ContentListing_OnEntryDataFetched(bool ok, void* userData, int32_t result)
{
    auto* listing = static_cast<ContentListing*>(userData);
    if (!listing->onDataRead)
        return;
    void* data = nullptr;
    uint32_t size = 0;
    bool read = false;
    if (ok)
    {
        uint32_t info[5] = {};
        result = ContentManager_GetDownloadInfo(listing->fetchTask, info);
        if (result >= 0)
        {
            if (info[2] == 4)
            {
                uint32_t task = 0;
                data = Mem_Alloc(info[4]);
                if (data)
                {
                    result = ContentManager_ReadDownload(info[0], data, info[4], &task);
                    if (result < 0)
                    {
                        Mem_Free(data);
                        data = nullptr;
                    }
                    else
                    {
                        size = info[4];
                        read = true;
                    }
                }
                XTS_TaskPoll(task);
                XTS_TaskClose(task);
            }
            else
            {
                result = kFail;
            }
        }
    }
    listing->onDataRead(read, listing->dataReadUserData, data, size, result);
}

// 0x824A76B8. Reads entry index's fetched data into a new buffer; the caller frees it.
bool ContentListing_ReadEntryData(ContentListing* listing, uint32_t index, void** data, uint32_t* size)
{
    const uint32_t entry = listing->GetEntryTask(index);
    *data = nullptr;
    *size = 0;
    uint32_t info[5] = {};
    if (ContentManager_GetDownloadInfo(entry, info) < 0 || info[2] != 4)
        return false;
    *data = Mem_Alloc(info[4]);
    if (!*data)
        return false;
    uint32_t task = 0;
    if (ContentManager_ReadDownload(info[0], *data, info[4], &task) < 0)
    {
        // The Xbox leaves the freed buffer in *data.
        Mem_Free(*data);
        *data = nullptr;
        return false;
    }
    *size = info[4];
    XTS_TaskPoll(task);
    XTS_TaskClose(task);
    return true;
}

// 0x824A77B8. Gives up on a fetch that is offline or has not moved for ten seconds.
void ContentListing_GiveUpIfStalled(ContentListing* listing)
{
    uint32_t progress[6] = {};
    if (!listing->isFetching || ContentManager_GetDownloadProgress(listing->fetchTask, progress) < 0)
        return;
    bool stalled = false;
    if (listing->fetchMovedTime < 0.0f)
    {
        listing->fetchMovedTime = Time_SinceStartup();
        listing->fetchProgress = progress[5];
    }
    else if (Time_SinceStartup() - listing->fetchMovedTime > 10.0f)
    {
        if (listing->fetchProgress == progress[5])
        {
            stalled = true;
        }
        else
        {
            listing->fetchMovedTime = Time_SinceStartup();
            listing->fetchProgress = progress[5];
        }
    }
    if ((g_session.hasFirstPlayer && !IsOnline(g_session.players[0])) || stalled)
    {
        const ContentCallback callback = listing->onFetched;
        listing->isFetching = 0;
        if (callback)
            callback(false, listing->fetchedUserData, kFail);
        listing->fetchTask = kNoTask;
    }
}

// 0x824A7970
void ContentDeleteRequest::OnTaskFinished(int32_t result, void*)
{
    isDeleting = 0;
    if (onDeleted)
        onDeleted(result >= 0, deletedUserData, result);
}

// 0x824A79A0
bool ContentDeleteRequest_DeleteEntry(ContentDeleteRequest* request, Profile* profile, uint32_t entryTask, ContentCallback callback, void* userData)
{
    uint32_t task = 0;
    ContentService* service = ContentService_Get();
    int32_t result = kFail;
    if (IsOnline(profile) && service->isRunning && !request->isDeleting)
    {
        result = request->BeginDelete(profile, entryTask, &task);
        if (result >= 0)
        {
            if (ContentService_RegisterTask(service, task, request, nullptr))
            {
                request->onDeleted = callback;
                request->deletedUserData = userData;
                request->isDeleting = 1;
                request->deleteTask = task;
                return true;
            }
            result = kFail;
        }
    }
    if (callback)
        callback(false, userData, result);
    return false;
}

// 0x824A5E48
int32_t ReplayDeleteRequest::BeginDelete(Profile* profile, uint32_t entryTask, uint32_t* task)
{
    return ContentServer_DeleteReplay(static_cast<uint32_t>(profile->padIndex), entryTask, task);
}

// 0x824A8460
int32_t BlueprintDeleteRequest::BeginDelete(Profile* profile, uint32_t entryTask, uint32_t* task)
{
    return ContentServer_DeleteBlueprint(static_cast<uint32_t>(profile->padIndex), entryTask, task);
}

// 0x8228E090. The content's display name on the profile's storage device.
bool Storage_GetAssetTitle(const AssetId* id, char16_t* name, uint32_t size, Profile* profile)
{
    if (!Profile_IsContentDeviceReady(profile) || Profile_GetContentDatabase(profile) == kNoDatabase)
        return false;
    const auto device = static_cast<uint8_t>(Profile_GetContentDatabase(profile));
    AssetDatabase* database = FileManager_FindDatabase(g_fileManager, device);
    if (!database)
        return false;
    ContentDatabaseEntry* entry = ContentDatabase_CopyEntry(database, id);
    if (!entry)
        return false;
    WString_CopyS(name, size, entry->packageTitle);
    Mem_Free(entry);
    return true;
}

// 0x8228E1C8. Sets the thumbnail of the content on the profile's storage device.
bool Storage_SetAssetThumbnail(const AssetId* id, const void* thumbnail, uint32_t size, Profile* profile)
{
    if (!Profile_IsContentDeviceReady(profile) || Profile_GetContentDatabase(profile) == kNoDatabase)
        return false;
    const auto device = static_cast<uint8_t>(Profile_GetContentDatabase(profile));
    AssetDatabase* database = FileManager_FindDatabase(g_fileManager, device);
    if (!database)
        return false;
    return ContentDatabase_SetThumbnail(database, id, thumbnail, size, profile);
}

// 0x824A37C0. "Y/M/D h:m - <album_photoTag> -<name>", year first in languages 8 to 11 and day first otherwise.
// A missing name takes the local or live default, and a tag that comes out empty is retried with the text as name.
bool PhotoAlbum_FormatPhotoTag(char16_t* tag, const char16_t* name, const XSystemTime* date, bool mine)
{
    if (!name || !std::char_traits<char16_t>::length(name))
        name = g_defaultAlbumNames[mine ? 0 : 1];
    XSystemTime now;
    if (!date)
    {
        GetLocalTime(&now);
        date = &now;
    }
    char16_t text[kTagTextSize] = {};
    if (!GameText_GetIngame("album_photoTag", text, kTagTextSize, 1))
        text[0] = 0;
    if (g_languageIndex == 11 || g_languageIndex == 8 || g_languageIndex == 9 || g_languageIndex == 10)
    {
        WString_Printf(tag, kTagSize, kYearFirstTag, date->year, date->month, date->day, date->hour, date->minute,
                       text, name);
        if (!std::char_traits<char16_t>::length(tag))
        {
            WString_Printf(tag, kTagSize, kYearFirstTag, date->year, date->month, date->day, date->hour,
                           date->minute, text, text);
        }
    }
    else
    {
        WString_Printf(tag, kTagSize, kDayFirstTag, date->day, date->month, date->year, date->hour, date->minute,
                       text, name);
        if (!std::char_traits<char16_t>::length(tag))
        {
            WString_Printf(tag, kTagSize, kDayFirstTag, date->day, date->month, date->year, date->hour,
                           date->minute, text, text);
        }
    }
    return true;
}

namespace
{
void ReleaseBuffer(D3DXBuffer*& buffer)
{
    buffer->Release();
    buffer = nullptr;
}
} // namespace

// 0x824A3BE8. The first player needs a profile that isn't a guest's and has storage, with no save running.
int32_t PhotoAlbum_SavePhoto(PhotoAlbum* album, int32_t entry, const uint32_t* header, const char16_t* name,
                             const XSystemTime* date, const uint64_t* xuid, bool flag, D3DXBuffer* photo,
                             D3DXBuffer* thumbnail, void (*callback)(int32_t error, void* userData), void* userData)
{
    constexpr int32_t kFailed = 1;
    constexpr int32_t kNoRoom = 2;
    constexpr uint32_t kNameSize = 260;
    constexpr uint32_t kPhotosAchievement = 0x2B;
    constexpr uint32_t kPhotosToAward = 5;
    constexpr uint32_t kPhotosCounter = 3; // the first player's counters entry of photos saved
    const auto fail = [&]() {
        if (callback)
            callback(kFailed, userData);
        return kFailed;
    };

    char slotName[kNameSize] = {};
    PendingPhotoSave& save = album->pendingSave;
    if (save.photo)
        ReleaseBuffer(save.photo);
    if (save.thumbnail)
        ReleaseBuffer(save.thumbnail);
    if (!g_session.hasFirstPlayer || album->saveState || g_session.players[0]->isGuest || g_session.players[0]->isSignedOut)
        return fail();
    AssetId id = 0;
    const bool found = entry >= 0 ? SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(entry), &id, slotName,
                                                                   kNameSize)
                                  : SaveSlotAlbum_FindFreeSlotAssetId(album, &id, slotName, kNameSize);
    if (!found)
        return fail();
    if (!Storage_HasFreeSpace(g_session.players[0], photo->GetBufferSize() + thumbnail->GetBufferSize(), 0))
    {
        if (callback)
            callback(kNoRoom, userData);
        return kNoRoom;
    }

    AssetNames_Register(slotName);
    album->savedSlot = id;
    save.authorXuid = xuid ? *xuid : g_session.players[0]->xuid;
    char16_t tag[kTagSize] = {};
    PhotoAlbum_FormatPhotoTag(tag, name, date, save.authorXuid == g_session.players[0]->xuid);
    if (header)
    {
        save.worldIndex = *header;
    }
    else
    {
        save.worldIndex = 0;
        if (g_currentWorldSlot && g_currentWorldSlot->world)
            save.worldIndex = static_cast<uint32_t>(g_currentWorldSlot->world->levelNumber);
    }
    save.isOwnPhoto = flag;

    if (D3DXCreateBuffer(photo->GetBufferSize(), &save.photo) < 0)
        return fail();
    std::memcpy(save.photo->GetBufferPointer(), photo->GetBufferPointer(), save.photo->GetBufferSize());
    if (D3DXCreateBuffer(thumbnail->GetBufferSize(), &save.thumbnail) < 0)
    {
        ReleaseBuffer(save.photo);
        return fail();
    }
    std::memcpy(save.thumbnail->GetBufferPointer(), thumbnail->GetBufferPointer(), save.thumbnail->GetBufferSize());

    album->saveState = 1;
    if (!Storage_SaveAssetAsync(&id, tag, reinterpret_cast<uintptr_t>(&save),
                                PhotoAlbum_BuildSaveBuffer, PhotoAlbum_OnSaveComplete, album, g_session.players[0],
                                false))
    {
        album->saveState = 0;
        ReleaseBuffer(save.photo);
        ReleaseBuffer(save.thumbnail);
        return fail();
    }
    album->onSaved = callback;
    album->savedUserData = userData;
    ++g_session.players[0]->counters[kPhotosCounter];
    Player_NoteProgressTime(g_session.players[0]);
    if (static_cast<uint32_t>(g_session.players[0]->counters[kPhotosCounter]) >= kPhotosToAward)
        Player_AwardAchievement(g_session.players[0], kPhotosAchievement);
    return 0;
}

// 0x824A4660. The 24-byte header, then the photo.
bool PhotoAlbum_BuildSaveBuffer(uintptr_t saveAddress, void** data, uint32_t* size)
{
    const auto* save = reinterpret_cast<const PendingPhotoSave*>(saveAddress);
    PhotoHeader header{};
    header.worldIndex = save->worldIndex;
    header.authorXuid = save->authorXuid;
    header.isOwnPhoto = save->isOwnPhoto;
    const uint32_t total = save->photo->GetBufferSize() + sizeof(PhotoHeader);
    *data = Mem_Alloc(total);
    *size = total;
    std::memcpy(*data, &header, sizeof(header));
    std::memcpy(static_cast<uint8_t*>(*data) + sizeof(header), save->photo->GetBufferPointer(),
                save->photo->GetBufferSize());
    return true;
}

// 0x824A44A8. A save that worked puts the thumbnail on its content, when it fits.
void PhotoAlbum_OnSaveComplete(IoResult* result, void* userData)
{
    auto* const album = static_cast<PhotoAlbum*>(userData);
    PendingPhotoSave& save = album->pendingSave;
    ReleaseBuffer(save.photo);
    album->saveSucceeded = result->status == 0;
    if (!result->status && g_session.hasFirstPlayer && save.thumbnail->GetBufferSize() <= kMaxThumbnailSize)
    {
        Storage_SetAssetThumbnail(&album->savedSlot, save.thumbnail->GetBufferPointer(), save.thumbnail->GetBufferSize(),
                         g_session.players[0]);
    }
    ReleaseBuffer(save.thumbnail);
    std::atomic_thread_fence(std::memory_order_release);
    album->saveState = 2;
}

// 0x824A40B0. Frees finished photo loads, reports PhotoAlbum_SavePhoto's result and steps a retag: load the photo
// (2), rewrite it under a new tag (4), then restore its thumbnail (6) or give up (7).
void PhotoAlbum_Update(PhotoAlbum* album, bool flush)
{
    ContentUpload_GiveUpIfStalled(album);
    FreeFinishedLoads<PhotoLoad>(album->loads, flush);

    if (album->saveState == 2)
    {
        std::atomic_thread_fence(std::memory_order_acquire);
        if (album->onSaved)
            album->onSaved(album->saveSucceeded == 0, album->savedUserData);
        album->saveState = 0;
    }

    switch (album->retagState)
    {
    case 2:
        if (g_session.hasFirstPlayer)
        {
            Profile* player = g_session.players[0];
            album->retagState = 3;
            std::atomic_thread_fence(std::memory_order_release);
            if (Storage_LoadAssetAsync(&album->retagSlot, &album->retagAsset, PhotoAlbum_OnRetagPhotoLoaded, album, player,
                                       false))
                return;
        }
        album->retagState = 7;
        return;

    case 4:
    {
        char16_t tag[kTagSize] = {};
        std::atomic_thread_fence(std::memory_order_acquire);
        if (!album->retagAsset || !g_session.hasFirstPlayer)
        {
            album->retagState = 7;
            return;
        }
        album->retaggedPhoto.size = Asset_GetSize(album->retagAsset);
        album->retaggedPhoto.bytes = Mem_Alloc(album->retaggedPhoto.size);
        std::memcpy(album->retaggedPhoto.bytes, album->retagAsset, album->retaggedPhoto.size);
        Asset_Release(album->retagAsset);
        album->retagAsset = nullptr;
        XSystemTime date;
        if (PhotoAlbum_GetEntryInfo(album, album->retagEntry, nullptr, nullptr, 0, nullptr, 0, &date, nullptr,
                                    nullptr))
        {
            PhotoAlbum_FormatPhotoTag(tag, album->retagName, &date, true);
            album->retagState = 5;
            std::atomic_thread_fence(std::memory_order_release);
            if (Storage_SaveAssetAsync(&album->retagSlot, tag, reinterpret_cast<uintptr_t>(&album->retaggedPhoto),
                                       PhotoAlbum_CopyPhotoForSave, PhotoAlbum_OnRetagPhotoSaved,
                                       album, g_session.players[0], false))
                return;
        }
        Mem_Free(album->retaggedPhoto.bytes);
        album->retaggedPhoto.bytes = nullptr;
        album->retagState = 7;
        return;
    }

    case 6:
        std::atomic_thread_fence(std::memory_order_acquire);
        if (album->retaggedPhoto.bytes)
        {
            Mem_Free(album->retaggedPhoto.bytes);
            album->retaggedPhoto.bytes = nullptr;
        }
        if (g_session.hasFirstPlayer)
        {
            const uint32_t size = album->retagThumbnailSize < kMaxThumbnailSize ? album->retagThumbnailSize : kMaxThumbnailSize;
            Storage_SetAssetThumbnail(&album->retagSlot, album->retagThumbnail, size, g_session.players[0]);
        }
        if (album->onRetagged)
            album->onRetagged(1, album->retaggedUserData);
        album->retagState = 0;
        return;

    case 7:
        std::atomic_thread_fence(std::memory_order_acquire);
        if (album->retaggedPhoto.bytes)
        {
            Mem_Free(album->retaggedPhoto.bytes);
            album->retaggedPhoto.bytes = nullptr;
        }
        if (album->onRetagged)
            album->onRetagged(0, album->retaggedUserData);
        album->retagState = 0;
        return;

    default:
        return;
    }
}

// 0x824A4448. The retag's thumbnail is read.
void PhotoAlbum_OnRetagThumbnailFetched(IoResult* result, void* userData)
{
    static_cast<PhotoAlbum*>(userData)->retagState = result->status ? 7 : 2;
    std::atomic_thread_fence(std::memory_order_release);
}

// 0x824A4468. The retag's photo is loaded.
void PhotoAlbum_OnRetagPhotoLoaded(IoResult* result, void* userData)
{
    static_cast<PhotoAlbum*>(userData)->retagState = result->status ? 7 : 4;
    std::atomic_thread_fence(std::memory_order_release);
}

// 0x824A4488. The retagged photo is written.
void PhotoAlbum_OnRetagPhotoSaved(IoResult* result, void* userData)
{
    static_cast<PhotoAlbum*>(userData)->retagState = result->status ? 7 : 6;
    std::atomic_thread_fence(std::memory_order_release);
}

// 0x824A4720. Gives the save a copy of the photo at photoAddress: its buffer, then its size.
bool PhotoAlbum_CopyPhotoForSave(uintptr_t photoAddress, void** data, uint32_t* size)
{
    const auto* photo = reinterpret_cast<const PhotoCopy*>(photoAddress);
    *data = Mem_Alloc(photo->size);
    std::memcpy(*data, photo->bytes, photo->size);
    *size = photo->size;
    return true;
}

// 0x824A3428
PhotoAlbum::PhotoAlbum() : SaveSlotAlbum(60, "aid_misc_photo_v6")
{
    loads = Array_Create(sizeof(PhotoLoad*), 10);
    pendingSave.photo = nullptr;
    pendingSave.thumbnail = nullptr;
    saveState = 0;
    retagState = 0;
    retagThumbnailSize = 0;
    retaggedPhoto.bytes = nullptr;
}

// 0x824A3588
PhotoAlbum::~PhotoAlbum()
{
    Mem_Free(loads);
}
// 0x824A3530, the deleting destructor: the body above, then operator delete
// 0x824A8D88, the compiler's this-adjusting thunk to the deleting destructor for the ContentUpload base

void PhotoAlbum::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A4768
AlbumCompare PhotoAlbum::GetCompareFunction()
{
    return PhotoAlbum_CompareEntriesByDate;
}

// 0x824A3408
uint32_t PhotoAlbum::GetEntryCount()
{
    return Array_Count(SaveSlotAlbum::usedSlots);
}

// 0x824A3FF0. A failed lookup still leaves the load queued.
bool PhotoAlbum::LoadEntryAsync(uint32_t index, void (*callback)(void* userData, PhotoLoadResult* result), void* userData)
{
    Profile* player = g_session.players[0];
    auto* load = static_cast<PhotoLoad*>(Mem_Alloc(sizeof(PhotoLoad)));
    load->isFinished = 0;
    load->callback = callback;
    load->userData = userData;
    *static_cast<PhotoLoad**>(Array_Push(&loads)) = load;
    AssetId id = 0;
    if (SaveSlotAlbum_GetEntryAssetId(this, index, &id, nullptr, 0))
        return Storage_LoadAssetAsync(&id, &load->asset, PhotoAlbum_OnEntryLoaded, load, player, false);
    callback(userData, nullptr);
    return false;
}

// 0x824A4598
void PhotoAlbum_OnEntryLoaded(IoResult* result, void* userData)
{
    auto* load = static_cast<PhotoLoad*>(userData);
    load->result.succeeded = result->status == 0;
    if (load->result.succeeded)
    {
        auto* asset = static_cast<uint8_t*>(load->asset);
        uint8_t header[24];
        std::memcpy(header, asset, sizeof(header));
        load->result.photo = asset + sizeof(header);
        std::memcpy(&load->result.worldIndex, header, sizeof(uint32_t));
        load->result.photoSize = Asset_GetSize(asset) - sizeof(header);
        load->result.isOwnPhoto = 0;
        if (g_session.hasFirstPlayer)
            load->result.isOwnPhoto = header[0x10];
    }
    load->callback(load->userData, &load->result);
    load->finishTime = platform::QueryCounter() - g_bootTimestamp;
    std::atomic_thread_fence(std::memory_order_release);
    load->isFinished = 1;
}

// 0x824A3620
bool PhotoAlbum_ParsePhotoTag(const char16_t* tag, char16_t* title, uint32_t size, XSystemTime* date)
{
    return ParseTag(tag, title, size, date);
}

// 0x824A3A08. Only fails when the photo is missing, its header can't be read or its tag doesn't parse.
bool PhotoAlbum_GetEntryInfo(const SaveSlotAlbum* album, uint32_t index, uint32_t* header, char* name,
                             uint32_t nameSize, char16_t* title, uint32_t titleSize, XSystemTime* date, void* thumbnail,
                             uint32_t* thumbnailSize)
{
    char16_t tag[128] = {};
    bool loaded = true;
    bool parsed = true;
    Profile* player = g_session.players[0];
    AssetId id = 0;
    SaveSlotAlbum_GetEntryAssetId(album, index, &id, nullptr, 0);
    if (!Storage_ContainsAsset(&id, g_session.players[0], false, false))
        return false;
    if (thumbnail)
        GetThumbnail(&id, thumbnail, thumbnailSize);
    if (title || date)
    {
        Storage_GetAssetTitle(&id, tag, 128, g_session.players[0]);
        parsed = PhotoAlbum_ParsePhotoTag(tag, title, titleSize, date);
    }
    ClearName(name, nameSize);
    if (header)
    {
        if (void* asset = Storage_LoadAssetSync(&id, player, 0, 0, 0))
        {
            std::memcpy(header, asset, sizeof(uint32_t));
            Asset_Release(asset);
        }
        else
        {
            loaded = false;
        }
    }
    return loaded && parsed;
}

// 0x824A4778
int PhotoAlbum_CompareEntriesByDate(const void* a, const void* b)
{
    const PhotoAlbum* album = PhotoAlbum_Get();
    const uint64_t timeA = SlotTime(album, *static_cast<const int32_t*>(a), PhotoAlbum_ParsePhotoTag);
    const uint64_t timeB = SlotTime(album, *static_cast<const int32_t*>(b), PhotoAlbum_ParsePhotoTag);
    return CompareNewestFirst(timeA, timeB);
}

// 0x824A4878. Uploads entry index with its picture and vehicle types and description; the upload earns achievement
// 43. The Xbox has Photos' Photos_OnUploadDone built in as the callback.
bool PhotoAlbum_UploadEntry(PhotoAlbum* album, Profile* profile, uint32_t index, uint32_t pictureType,
                              uint32_t vehicleType, const char16_t* description, uint32_t length,
                              ContentCallback callback, void* userData)
{
    constexpr uint32_t kAchievementUpload = 0x2B;
    char name[128] = {};
    PhotoUploadParams upload{};
    upload.entryIndex = index;
    upload.pictureType = pictureType;
    upload.vehicleType = vehicleType;
    upload.description = description;
    upload.descriptionLength = length;
    upload.entryName = name;
    PhotoAlbum_GetEntryInfo(album, index, nullptr, name, sizeof(name), nullptr, 0, nullptr, nullptr, nullptr);
    if (!ContentUpload_StartUpload(album, profile, &upload, callback, userData, true))
        return false;
    Player_AwardAchievement(profile, kAchievementUpload);
    return true;
}

// 0x824A4958. The id is overwritten by the photo's header word, which goes up with it.
int32_t PhotoAlbum::BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task)
{
    const auto* upload = static_cast<const PhotoUploadParams*>(params);
    char name[128] = {};
    uint32_t thumbnailSize = kThumbnailSize;
    uint8_t thumbnail[kThumbnailSize] = {}; // all of it is shared, which the Xbox leaves as it was
    char16_t author[128] = {};
    char16_t description[128] = {};
    AssetId id = 0;
    SaveSlotAlbum_GetEntryAssetId(this, upload->entryIndex, &id, nullptr, 0);
    ContentUpload::uploadData = nullptr;
    void* asset = Storage_LoadAssetSync(&id, profile, 0, 0, 0);
    if (!asset)
        return kFail;
    ContentUpload::uploadData = static_cast<uint8_t*>(asset) + 24;
    ContentUpload::uploadSize = Asset_GetSize(asset) - 24;
    PhotoAlbum_GetEntryInfo(this, upload->entryIndex, &id, name, 128, nullptr, 0, nullptr, thumbnail, &thumbnailSize);
    XamUserGetName(static_cast<uint32_t>(g_session.players[0]->padIndex), name, 128);
    WString_Printf(author, 128, u"%hs", name);
    WString_CopyN(description, 128, upload->description, 127);
    return ContentServer_SharePhoto(static_cast<uint32_t>(profile->padIndex), ContentUpload::uploadSize, upload->pictureType,
                                    upload->vehicleType, id, author, description, thumbnail, transfer, task);
}

// 0x824A4AF0
void PhotoAlbum::ReleaseUploadData(void* data)
{
    if (data)
        Asset_Release(static_cast<uint8_t*>(data) - 24);
}

// 0x824A4B08
ReplayAlbum::ReplayAlbum() : SaveSlotAlbum(30, "aid_replay_v6")
{
    loads = Array_Create(sizeof(ReplayAlbumEntryLoad*), 10);
    const Profile* player = g_session.players[0];
    if (g_session.hasFirstPlayer && !player->isGuest && !player->isSignedOut)
        ReplayAlbum_FindSaved(this);
    friendSaveState = 0;
    friendReplay = nullptr;
    friendReplaySize = 0;
    friendReplayIndex = -2;
}

// 0x824A4CE8
ReplayAlbum::~ReplayAlbum()
{
    Mem_Free(loads);
}
// 0x824A4C90, the deleting destructor: the body above, then operator delete
// 0x824A8D70, the compiler's this-adjusting thunk to the deleting destructor for the ContentUpload base
// 0x824A8D80, the compiler's this-adjusting thunk to the deleting destructor for the ContentListing base

void ReplayAlbum::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A5E60
AlbumCompare ReplayAlbum::GetCompareFunction()
{
    return ReplayAlbum_CompareEntriesByDate;
}

// 0x824A5190
bool ReplayAlbum::LoadEntryAsync(uint32_t index, void (*callback)(void* userData, ReplayAlbumEntryInfo* result), void* userData)
{
    Profile* player = g_session.players[0];
    AssetId id = 0;
    if (!SaveSlotAlbum_GetEntryAssetId(this, index, &id, nullptr, 0))
    {
        callback(userData, nullptr);
        return false;
    }
    if (!Storage_ContainsAsset(&id, g_session.players[0], false, false))
        return false;
    auto* load = static_cast<ReplayAlbumEntryLoad*>(Mem_Alloc(sizeof(ReplayAlbumEntryLoad)));
    load->isFinished = 0;
    load->callback = callback;
    load->userData = userData;
    *static_cast<ReplayAlbumEntryLoad**>(Array_Push(&loads)) = load;
    return Storage_LoadAssetAsync(&id, &load->asset, ReplayAlbum_OnEntryLoaded, load, player, false);
}

// 0x824A5260. isOwnReplay is set when the replay's owner is the first player.
void ReplayAlbum_OnEntryLoaded(IoResult* result, void* userData)
{
    auto* load = static_cast<ReplayAlbumEntryLoad*>(userData);
    uint64_t owner = 0;
    load->result.succeeded = result->status == 0;
    if (load->result.succeeded)
    {
        if (const auto* header = static_cast<const uint8_t*>(load->asset))
        {
            float value;
            std::memcpy(&load->result.gameAsset, header + 0x0C, sizeof(uint32_t));
            std::memcpy(&value, header + 0x10, sizeof(float));
            load->result.gameResult = static_cast<int32_t>(value);
            load->result.isGameReplay = header[0x18];
            std::memcpy(&load->result.place, header + 0x14, sizeof(uint32_t));
            std::memcpy(&owner, header + 0x28, sizeof(uint64_t));
        }
        load->result.isOwnReplay = 0;
        const Profile* player = g_session.players[0];
        if (g_session.hasFirstPlayer && !player->isGuest && !player->isSignedOut)
            load->result.isOwnReplay = owner == player->xuid;
    }
    load->callback(load->userData, &load->result);
    load->isFinished = 1;
    load->finishTime = platform::QueryCounter() - g_bootTimestamp;
}

// 0x824A4F08. Frees finished replay loads and reports a friend replay's save, giving a saved one its ReplayShare
// entry's thumbnail.
void ReplayAlbum_Update(ReplayAlbum* album, bool flush)
{
    ContentUpload_GiveUpIfStalled(album);
    FreeFinishedLoads<ReplayAlbumEntryLoad>(album->loads, flush);

    if (album->friendSaveState != 2 && album->friendSaveState != 3)
        return;
    std::atomic_thread_fence(std::memory_order_acquire);
    ReplayShare* share = ReplayShare_Get();
    if (album->friendSaveState == 2)
    {
        const int32_t index = album->friendReplayIndex;
        const int32_t count = share->isListing ? 0 : static_cast<int32_t>(share->ContentListing::totalEntries);
        if (index >= 0 && index < count && g_session.hasFirstPlayer)
        {
            // The Xbox passes the buffer on even when the thumbnail didn't fit and wasn't copied.
            uint8_t thumbnail[kThumbnailSize];
            const SharedContentEntry& entry = share->entries[index];
            if (entry.thumbnailSize <= kThumbnailSize)
                std::memcpy(thumbnail, entry.thumbnail, entry.thumbnailSize);
            Storage_SetAssetThumbnail(&album->friendReplaySlot, thumbnail, kMaxThumbnailSize, g_session.players[0]);
        }
    }
    if (album->friendReplay)
    {
        Mem_Free(album->friendReplay);
        album->friendReplay = nullptr;
    }
    if (album->onFriendReplaySaved)
        album->onFriendReplaySaved(album->friendSaveState != 2, album->friendSavedUserData);
    album->friendSaveState = 0;
}

// 0x824A5A18
bool ReplayAlbum_ParseReplayTag(const char16_t* tag, char16_t* title, uint32_t size, XSystemTime* date)
{
    return ParseTag(tag, title, size, date);
}

// 0x824A5808. As PhotoAlbum_FormatPhotoTag with <album_replayTag>, or "Replay" without it, and the replay names.
void ReplayAlbum_FormatReplayTag(char16_t* tag, uint32_t size, const char16_t* name, const XSystemTime* date, bool mine)
{
    if (!name || !std::char_traits<char16_t>::length(name))
        name = g_defaultAlbumNames[mine ? 2 : 3];
    char16_t text[kTagTextSize] = u"Replay";
    if (!GameText_GetIngame("album_replayTag", text, kTagTextSize, 1))
        WString_CopyS(text, kTagTextSize, u"Replay");
    if (g_languageIndex == 11 || g_languageIndex == 8 || g_languageIndex == 9 || g_languageIndex == 10)
    {
        WString_Printf(tag, size, kYearFirstTag, date->year, date->month, date->day, date->hour, date->minute, text,
                       name);
        if (!std::char_traits<char16_t>::length(tag))
        {
            WString_Printf(tag, size, kYearFirstTag, date->year, date->month, date->day, date->hour, date->minute,
                           text, text);
        }
    }
    else
    {
        WString_Printf(tag, size, kDayFirstTag, date->day, date->month, date->year, date->hour, date->minute, text,
                       name);
        if (!std::char_traits<char16_t>::length(tag))
        {
            WString_Printf(tag, size, kDayFirstTag, date->day, date->month, date->year, date->hour, date->minute,
                           text, text);
        }
    }
}

// 0x824A5B98. Saves the current recording into the entry's slot, or the first free one for a negative entry. 0 once
// the save is on its way, else 1, which the callback is told too.
int32_t ReplayAlbum_SaveReplay(ReplayAlbum* album, int32_t entry, const char16_t* name, uint8_t isGameReplay,
                               const uint32_t* gameAsset, int32_t gameResult, uint32_t place,
                               void (*callback)(bool succeeded, void* arg), void* arg)
{
    constexpr uint32_t kReplaysAchievement = 0x2C;
    constexpr uint32_t kReplaysToAward = 5;
    constexpr uint32_t kReplaysCounter = 2; // the first player's counters entry of replays saved
    static constexpr char16_t kDefaultName[] = u"Replay";
    AssetId id = 0;
    char slotName[260] = {};
    const bool found = entry >= 0
                           ? SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(entry), &id, slotName,
                                                           sizeof(slotName))
                           : SaveSlotAlbum_FindFreeSlotAssetId(album, &id, slotName, sizeof(slotName));
    if (found)
    {
        char16_t tag[kTagSize] = {};
        char16_t title[128] = {};
        if (!name)
            name = kDefaultName;
        XSystemTime now;
        GetLocalTime(&now);
        WString_CopyN(title, 128, name, 64);
        ReplayAlbum_FormatReplayTag(tag, kTagSize, title, &now, true);
        ++g_session.players[0]->counters[kReplaysCounter];
        Player_NoteProgressTime(g_session.players[0]);
        if (static_cast<uint32_t>(g_session.players[0]->counters[kReplaysCounter]) >= kReplaysToAward)
            Player_AwardAchievement(g_session.players[0], kReplaysAchievement);
        if (Replay_SaveRecording(&id, slotName, tag, name, isGameReplay, place, gameAsset,
                                 static_cast<float>(gameResult), callback, arg))
        {
            ReplayAlbum_FindSaved(album);
            return 0;
        }
    }
    if (callback)
        callback(false, arg);
    return 1;
}

// 0x824A53C0. Saves replay data that's already built, with its thumbnail, into the entry's slot or the first free
// one. 0 once saved, 2 without room, 3 without storage, else 1.
int32_t ReplayAlbum_SaveReplayData(ReplayAlbum* album, int32_t entry, const char16_t* name,
                                    const XSystemTime* date, const void* thumbnail, uint32_t thumbnailSize,
                                    const void* data, uint32_t size)
{
    constexpr int32_t kNoRoom = 2;
    constexpr int32_t kNoStorage = 3;
    char16_t tag[256] = {};
    char slotName[260] = {};
    AssetId id = 0;
    const bool found =
        entry >= 0
            ? SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(entry), &id, slotName, sizeof(slotName))
            : SaveSlotAlbum_FindFreeSlotAssetId(album, &id, slotName, sizeof(slotName));
    if (!(g_session.hasFirstPlayer & static_cast<uint8_t>(found)))
        return 1;
    if (!Profile_IsContentDeviceReady(g_session.players[0]))
        return kNoStorage;
    if (!Storage_HasFreeSpace(g_session.players[0], size, 0))
        return kNoRoom;
    ReplayAlbum_FormatReplayTag(tag, 256, name, date, false);
    if (!Replay_SaveDataAsAsset(&id, slotName, tag, thumbnail, thumbnailSize, data, size))
        return 1;
    ReplayAlbum_FindSaved(album);
    return 0;
}

// 0x824A5500. Saves ReplayShare entry shareIndex into the entry's slot, or the first free one for a negative entry.
// The Replays_Friends list hears 0 once saved, else 2 without room, 3 without storage or 1.
void ReplayAlbum_SaveFriendReplay(ReplayAlbum* album, int32_t entry, int32_t shareIndex, void* friends)
{
    constexpr int32_t kNoRoom = 2;
    constexpr int32_t kNoStorage = 3;
    int32_t error = 1;
    if (album->friendSaveState || !g_session.hasFirstPlayer)
    {
        Replays_Friends_OnSaveDone(error, friends);
        return;
    }
    ReplayShare* share = ReplayShare_Get();
    const int32_t count = share->isListing ? 0 : static_cast<int32_t>(share->ContentListing::totalEntries);
    if (shareIndex >= 0 && shareIndex < count)
    {
        const bool found = entry >= 0 ? SaveSlotAlbum_GetEntryAssetId(album, static_cast<uint32_t>(entry),
                                                                       &album->friendReplaySlot, nullptr, 0)
                                      : SaveSlotAlbum_FindFreeSlotAssetId(album, &album->friendReplaySlot, nullptr, 0);
        if (found)
        {
            if (album->friendReplay)
            {
                Mem_Free(album->friendReplay);
                album->friendReplay = nullptr;
            }
            if (ContentListing_ReadEntryData(share, static_cast<uint32_t>(shareIndex), &album->friendReplay,
                                            &album->friendReplaySize))
            {
                Profile* player = g_session.players[0];
                if (!Profile_IsContentDeviceReady(player))
                {
                    error = kNoStorage;
                }
                else if (!Storage_HasFreeSpace(player, album->friendReplaySize, 0))
                {
                    error = kNoRoom;
                }
                else
                {
                    char16_t tag[256] = {};
                    char16_t name[64] = u"Friend Replay";
                    if (album->friendReplay)
                    {
                        const auto* description = reinterpret_cast<const char16_t*>(
                            static_cast<const uint8_t*>(album->friendReplay) + 0x30);
                        WString_CopyN(name, 64, description, 63);
                    }
                    XSystemTime now;
                    GetLocalTime(&now);
                    ReplayAlbum_FormatReplayTag(tag, 256, name, &now, false);
                    album->friendSaveState = 1;
                    album->friendReplayIndex = shareIndex;
                    album->onFriendReplaySaved = Replays_Friends_OnSaveDone;
                    album->friendSavedUserData = friends;
                    std::atomic_thread_fence(std::memory_order_release);
                    if (Storage_SaveAssetAsync(&album->friendReplaySlot, tag, 0,
                                               ReplayAlbum_BuildFriendReplaySaveBuffer,
                                               ReplayAlbum_OnFriendReplaySaved, album, player, false))
                    {
                        return;
                    }
                }
                if (album->friendReplay)
                {
                    Mem_Free(album->friendReplay);
                    album->friendReplay = nullptr;
                }
            }
        }
    }
    album->friendSaveState = 0;
    Replays_Friends_OnSaveDone(error, friends);
}

// 0x824A5758. Gives the save a copy of the friend replay.
bool ReplayAlbum_BuildFriendReplaySaveBuffer(uintptr_t, void** data, uint32_t* size)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    const ReplayAlbum* album = ReplayAlbum_Get();
    *size = album->friendReplaySize;
    *data = Mem_Alloc(album->friendReplaySize);
    std::memcpy(*data, album->friendReplay, album->friendReplaySize);
    return true;
}

// 0x824A57B8. ReplayAlbum_Update reports the save.
void ReplayAlbum_OnFriendReplaySaved(IoResult* result, void*)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    ReplayAlbum_Get()->friendSaveState = result->status ? 3 : 2;
    std::atomic_thread_fence(std::memory_order_release);
}

// 0x824A4DA8
bool ReplayAlbum_GetEntryInfo(const SaveSlotAlbum* album, uint32_t index, char* name, uint32_t nameSize,
                              char16_t* title, uint32_t titleSize, XSystemTime* date, void* thumbnail,
                              uint32_t* thumbnailSize)
{
    char16_t tag[128] = {};
    AssetId id = 0;
    if (!SaveSlotAlbum_GetEntryAssetId(album, index, &id, nullptr, 0) ||
        !Storage_ContainsAsset(&id, g_session.players[0], false, false))
    {
        return false;
    }
    Storage_GetAssetTitle(&id, tag, 128, g_session.players[0]);
    if (thumbnail)
        GetThumbnail(&id, thumbnail, thumbnailSize);
    ClearName(name, nameSize);
    return ReplayAlbum_ParseReplayTag(tag, title, titleSize, date);
}

// 0x824A5E70
int ReplayAlbum_CompareEntriesByDate(const void* a, const void* b)
{
    const ReplayAlbum* album = ReplayAlbum_Get();
    const uint64_t timeA = SlotTime(album, *static_cast<const int32_t*>(a), ReplayAlbum_ParseReplayTag);
    const uint64_t timeB = SlotTime(album, *static_cast<const int32_t*>(b), ReplayAlbum_ParseReplayTag);
    return CompareNewestFirst(timeA, timeB);
}

// 0x824A5F70. The replay goes up whole; its description is written into it at 0x30 first.
int32_t ReplayAlbum::BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task)
{
    const auto* upload = static_cast<const ReplayUploadParams*>(params);
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    char name[128] = {};
    char16_t author[128] = {};
    char16_t title[128] = {};
    uint32_t thumbnailSize = kThumbnailSize;
    uint8_t thumbnail[kThumbnailSize];
    std::memset(thumbnail, 1, sizeof(thumbnail));
    AssetId id = 0;
    SaveSlotAlbum_GetEntryAssetId(this, upload->entryIndex, &id, nullptr, 0);
    ContentUpload::uploadData = Storage_LoadAssetSync(&id, profile, 0, 0, 0);
    if (!ContentUpload::uploadData)
        return kFail;
    ContentUpload::uploadSize = Asset_GetSize(ContentUpload::uploadData);
    ReplayAlbum_GetEntryInfo(this, upload->entryIndex, name, 128, nullptr, 0, nullptr, thumbnail, &thumbnailSize);
    if (upload->description)
    {
        auto* description = reinterpret_cast<char16_t*>(static_cast<uint8_t*>(ContentUpload::uploadData) + 0x30);
        WString_CopyN(description, 64, upload->description, 63);
    }
    WString_Printf(author, 128, u"%hs", name);
    WString_Printf(title, 128, u"%hs", upload->recipientName);
    return ContentServer_SendReplay(userIndex, ContentUpload::uploadSize, author, title, upload->recipientXuid, thumbnail,
                                    transfer, task);
}

// 0x824A6118
void ReplayAlbum::ReleaseUploadData(void* data)
{
    if (data)
        Asset_Release(data);
}

// 0x824A5DB8
uint32_t ReplayAlbum::GetEntryTask(uint32_t index)
{
    return outboxEntries[index].fetchTask;
}

// 0x824A5DD0. The first player's own replays.
int32_t ReplayAlbum::BeginListing(Profile* profile, const void*, uint32_t first, uint32_t maxCount, uint32_t* task)
{
    uint64_t xuid = 0;
    XUserGetXUID(static_cast<uint32_t>(profile->padIndex), &xuid);
    return ContentServer_ListReplays(static_cast<uint32_t>(profile->padIndex), 0, 0, 1, 1, &xuid, first, maxCount,
                              &this->ContentListing::totalEntries, outboxEntries, &this->ContentListing::listedCount, task);
}

// 0x824A5D58
int32_t ReplayAlbum::BeginCount(Profile* profile, uint32_t* task)
{
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    uint64_t xuid = 0;
    XUserGetXUID(userIndex, &xuid);
    return ContentServer_CountReplays(userIndex, 0, 0, 1, 1, &xuid, &this->ContentListing::countedTotal, countResult,
                                       &this->ContentListing::countedEntries, task);
}

// 0x824A61A0
ContentShare::ContentShare()
{
    ratingRequest.isRunning = 0;
    flagRequest.isRunning = 0;
    ratingRequest.task = 0;
    flagRequest.task = 0;
}

// 0x824A6248
ContentShare::~ContentShare() = default;

void ContentShare::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A62A8. Rates listed entry index; the callback hears how it went.
bool ContentShare_SubmitRating(ContentShare* share, Profile* profile, uint32_t index, int16_t rating,
                               ContentCallback callback, void* userData)
{
    uint32_t task = 0;
    ContentService* const service = ContentService_Get();
    int32_t result = kFail;
    if (IsOnline(profile) && service->isRunning)
    {
        result = ContentServer_SubmitRating(static_cast<uint32_t>(profile->padIndex), share->GetEntryTask(index), rating,
                                      share->ratingBuffer, &task);
        if (result >= 0)
        {
            share->ratingRequest.task = task;
            share->ratingRequest.callerCallback = reinterpret_cast<void*>(callback);
            share->ratingRequest.callerData = userData;
            share->ratingRequest.onFinished = ContentShare_OnRatingSubmitted;
            ContentService_RegisterTask(service, task, &share->ratingRequest, share);
            share->ratingRequest.isRunning = 1;
            return true;
        }
    }
    if (callback)
        callback(false, userData, result);
    return false;
}

// 0x824A63F0. Reports listed entry index as offensive. The Xbox has Photos'
// Photos_OnReportSubmitted built in as the callback.
bool ContentShare_FlagForAdminInvestigation(ContentShare* share, Profile* profile, uint32_t index,
                                            ContentCallback callback, void* userData)
{
    uint32_t task = 0;
    ContentService* const service = ContentService_Get();
    if (IsOnline(profile) && service->isRunning &&
        ContentServer_FlagForAdminInvestigation(static_cast<uint32_t>(profile->padIndex), share->GetEntryTask(index), &task) >= 0)
    {
        share->flagRequest.task = task;
        share->flagRequest.callerCallback = reinterpret_cast<void*>(callback);
        share->flagRequest.callerData = userData;
        share->flagRequest.onFinished = ContentShare_OnFlagSubmitted;
        ContentService_RegisterTask(service, task, &share->flagRequest, share);
        share->flagRequest.isRunning = 1;
        return true;
    }
    if (callback)
        callback(false, userData, kFail);
    return false;
}

// 0x824A6530
void ContentShare_OnRatingSubmitted(bool ok, void* userData, int32_t result)
{
    auto* const share = static_cast<ContentShare*>(userData);
    const auto callback = reinterpret_cast<ContentCallback>(share->ratingRequest.callerCallback);
    share->ratingRequest.isRunning = 0;
    if (callback)
        callback(ok, share->ratingRequest.callerData, result);
}

// 0x824A6570
void ContentShare_OnFlagSubmitted(bool ok, void* userData, int32_t result)
{
    auto* const share = static_cast<ContentShare*>(userData);
    const auto callback = reinterpret_cast<ContentCallback>(share->flagRequest.callerCallback);
    share->flagRequest.isRunning = 0;
    if (callback)
        callback(ok, share->flagRequest.callerData, result);
}

// 0x824A65B0
uint32_t ContentShare::GetEntryTask(uint32_t index)
{
    return entries[index].fetchTask;
}

// 0x824A65C8. Lists shared content matching the query; owners are the first player or their friends.
int32_t ContentShare::BeginListing(Profile* profile, const void* queryParams, uint32_t first, uint32_t maxCount, uint32_t* task)
{
    const auto* query = static_cast<const ContentShareQuery*>(queryParams);
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    XSystemTime since = {};
    char16_t name[128] = {};
    uint64_t* owners = nullptr;
    uint32_t ownerCount = 0;
    float maxRating = 0.0f;
    float minRating = 0.0f;
    uint32_t flags = 0;
    if (query->pictureType)
        flags = 1;
    if (query->pictureType == 4 && query->level != 9)
        flags |= 4;
    if (query->vehicleType)
        flags |= 2;
    if (query->searchText && WString_Length(query->searchText) > 1)
    {
        flags |= 8;
        WString_Printf(name, 128, u"%%%ls%%", query->searchText);
    }
    if (query->recentOnly)
    {
        flags |= 0x10;
        XSystemTime now;
        uint64_t time = 0;
        GetLocalTime(&now);
        SystemTimeToFileTime(&now, &time);
        time += static_cast<uint64_t>(kFourDays);
        FileTimeToSystemTime(&time, &since);
    }
    bool byOwners = false;
    if (query->ownerFilter)
    {
        byOwners = true;
        if (query->ownerFilter == 2)
        {
            ownerCount = 1;
            owners = static_cast<uint64_t*>(Mem_Alloc(sizeof(uint64_t)));
            *owners = g_session.players[0]->xuid;
        }
        else
        {
            Friends_EnumerateAccepted(userIndex, &owners, nullptr, &ownerCount);
        }
    }
    if (query->ratingBand)
    {
        flags |= 0x60;
        if (query->ratingBand == 1)
        {
            minRating = 4.01f;
            maxRating = 5.0f;
        }
        else if (query->ratingBand == 2)
        {
            minRating = 3.01f;
            maxRating = 5.0f;
        }
        else if (query->ratingBand == 3)
        {
            minRating = maxRating;
            maxRating = 3.0f;
        }
    }
    if (query->filtersByLevel)
        flags |= 4;
    const int32_t result =
        ContentServer_ListPhotos(userIndex, query->pictureType, query->vehicleType, query->level, name, &since, maxRating, minRating,
                                 flags, byOwners, ownerCount, owners, first, maxCount, &totalEntries, entries, &listedCount, task);
    if (owners)
        Mem_Free(owners);
    return result;
}

// 0x8276EA28
int32_t ContentShare::BeginCount(Profile*, uint32_t*)
{
    return kFail;
}

// 0x824A6A48
bool ContentShare::ReadEntryAsync(uint32_t index, void (*callback)(bool ok, void* data, uint32_t size, void* userData),
                       void* userData)
{
    onEntryRead = callback;
    entryReadUserData = userData;
    if (isListing || isFetching)
        return false;
    dataReadUserData = this;
    onDataRead = ContentShare_OnEntryDataRead;
    return ContentListing_FetchEntryData(this, index, ContentListing_OnEntryDataFetched,
                                       static_cast<ContentListing*>(this));
}

// 0x824A6898
uint32_t ContentShare::GetEntryCount()
{
    return isListing ? 0 : totalEntries;
}

// 0x824A68B8. Listed entry index's details, for each out pointer given; false while a listing runs. The thumbnail
// is copied when *thumbnailSize holds it, and *thumbnailSize isn't changed.
bool ContentShare_GetEntryInfo(const ContentShare* share, uint32_t index, uint32_t* header, uint64_t* xuid,
                                   char16_t* title, XSystemTime* date, void* thumbnail, uint32_t* thumbnailSize,
                                   uint8_t* flag, float* rating)
{
    if (share->isListing)
        return false;
    const SharedContentEntry& entry = share->entries[index];
    if (thumbnail && *thumbnailSize >= entry.thumbnailSize)
        std::memcpy(thumbnail, entry.thumbnail, entry.thumbnailSize);
    if (header)
        *header = entry.worldIndex;
    if (title)
        WString_CopyN(title, 128, entry.title, 127);
    if (date)
        std::memcpy(date, &entry.date, sizeof(XSystemTime));
    if (flag)
        *flag = 0;
    if (xuid)
        *xuid = entry.authorXuid;
    if (rating)
        *rating = entry.rating;
    return true;
}

// 0x824A69D8
void ContentShare_OnEntryDataRead(bool ok, void* userData, void* data, uint32_t size, int32_t)
{
    auto* share = static_cast<ContentShare*>(userData);
    if (share->onEntryRead)
        share->onEntryRead(ok, data, size, share->entryReadUserData);
    if (data)
        Mem_Free(data);
}

// 0x824A26A0. The XUIDs and gamertags of the user's friends, leaving out pending requests.
void Friends_EnumerateAccepted(uint32_t userIndex, uint64_t** xuids, char (**names)[16], uint32_t* count)
{
    *count = 0;
    uint32_t start = 0;
    if (xuids)
        *xuids = nullptr;
    if (names)
        *names = nullptr;
    for (;;)
    {
        void* handle = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
        uint32_t size = 0;
        if (XFriendsCreateEnumerator(userIndex, start, 100, &size, &handle))
        {
            CloseHandle(handle);
            return;
        }
        auto* buffer = static_cast<uint8_t*>(Mem_Alloc(size));
        uint32_t returned = 0;
        const uint32_t error = XamEnumerate(handle, buffer, size, &returned, nullptr);
        start += returned;
        if (!error)
        {
            uint32_t accepted = 0;
            for (uint32_t i = 0; i < returned; ++i)
            {
                uint32_t state;
                std::memcpy(&state, buffer + i * kFriendSize + 24, sizeof(state));
                if (!(state & kFriendPending) && !(state & kFriendRequested))
                    ++accepted;
            }
            if (xuids)
            {
                *xuids = static_cast<uint64_t*>(*xuids ? Mem_Realloc(*xuids, 8 * (*count + accepted))
                                                       : Mem_Alloc(8 * accepted));
            }
            if (names)
            {
                *names = static_cast<char(*)[16]>(*names ? Mem_Realloc(*names, 16 * (*count + accepted))
                                                         : Mem_Alloc(16 * accepted));
            }
            for (uint32_t i = 0; i < returned; ++i)
            {
                const uint8_t* item = buffer + i * kFriendSize;
                uint32_t state;
                std::memcpy(&state, item + 24, sizeof(state));
                if ((state & kFriendPending) || (state & kFriendRequested))
                    continue;
                if (xuids)
                    std::memcpy(&(*xuids)[*count], item, sizeof(uint64_t));
                if (names)
                {
                    char* name = (*names)[*count];
                    uint32_t j = 0;
                    while (j < 16 && (name[j] = static_cast<char>(item[8 + j])) != 0)
                        ++j;
                    if (j == 16)
                        name[15] = 0;
                }
                ++*count;
            }
        }
        CloseHandle(handle);
        Mem_Free(buffer);
        if (error)
            return;
    }
}

// 0x824A6BB0
ReplayShare::~ReplayShare() = default;

void ReplayShare::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A6D60
uint32_t ReplayShare::GetEntryTask(uint32_t index)
{
    return entries[index].fetchTask;
}

// 0x824A6D78. Replays shared with the first player.
int32_t ReplayShare::BeginListing(Profile* profile, const void*, uint32_t first, uint32_t maxCount, uint32_t* task)
{
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    uint64_t xuid = 0;
    XUserGetXUID(userIndex, &xuid);
    return ContentServer_ListReplays(userIndex, xuid, 1, 0, 0, nullptr, first, maxCount, &this->ContentListing::totalEntries, entries,
                              &this->ContentListing::listedCount, task);
}

// 0x824A6C10
int32_t ReplayShare::BeginCount(Profile* profile, uint32_t* task)
{
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    uint64_t xuid = 0;
    XUserGetXUID(userIndex, &xuid);
    return ContentServer_CountReplays(userIndex, xuid, 1, 0, 0, nullptr, &countedTotal, countResult, &countedEntries, task);
}

// 0x824A71D0. Counts the replays shared with the profile for the Replays scene; offline, the scene hears 0.
bool ReplayShare_CountReplays(ReplayShare* share, Profile* profile, void* scene)
{
    uint32_t task = 0;
    if (IsOnline(profile) && ContentService_Get()->isRunning && ContentService_Get()->isRunning &&
        share->BeginCount(profile, &task) >= 0)
    {
        share->countRequest.callerCallback = reinterpret_cast<void*>(&Replays_OnFriendReplayCount);
        share->countRequest.callerData = scene;
        share->countRequest.isRunning = 1;
        share->countRequest.onFinished = ReplayShare_OnReplaysCounted;
        share->countRequest.task = task;
        ContentService_RegisterTask(ContentService_Get(), task, &share->countRequest, share);
        return true;
    }
    Replays_OnFriendReplayCount(false, scene, 0, kFail);
    return false;
}

// 0x824A72D0
void ReplayShare_OnReplaysCounted(bool ok, void* userData, int32_t result)
{
    auto* share = static_cast<ReplayShare*>(userData);
    const auto callback = reinterpret_cast<FriendReplayCountCallback>(share->countRequest.callerCallback);
    if (callback)
        callback(ok, share->countRequest.callerData, share->countedEntries, result);
    share->countRequest.isRunning = 0;
}

// 0x824A6C70. Listed entry index's date, thumbnail when it fits, whether its data is fetched and its author; false
// while a listing runs.
bool ReplayShare_GetEntryInfo(const ReplayShare* share, uint32_t index, XSystemTime* date, void* thumbnail,
                                        const uint32_t* thumbnailSize, uint8_t* downloaded, uint64_t* xuid)
{
    if (share->isListing)
        return false;
    const SharedContentEntry& entry = share->entries[index];
    if (thumbnail && *thumbnailSize >= entry.thumbnailSize)
        std::memcpy(thumbnail, entry.thumbnail, entry.thumbnailSize);
    if (date)
        std::memcpy(date, &entry.date, sizeof(XSystemTime));
    if (downloaded)
    {
        *downloaded = 0;
        uint32_t info[5] = {};
        if (ContentManager_GetDownloadInfo(entry.fetchTask, info) >= 0)
            *downloaded = info[2] == 4;
    }
    if (xuid)
        *xuid = entry.authorXuid;
    return true;
}

// 0x824A6EB8
BlueprintInbox::~BlueprintInbox() = default;

void BlueprintInbox::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x824A6D60
uint32_t BlueprintInbox::GetEntryTask(uint32_t index)
{
    return entries[index].fetchTask;
}

// 0x824A6F78
bool BlueprintInbox_GetEntryInfo(const BlueprintInbox* inbox, uint32_t index, char* name, uint32_t nameSize,
                            uint64_t* xuid, void* data, uint32_t* size)
{
    if (inbox->ContentListing::isListing)
        return false;
    const BlueprintInboxEntry& entry = inbox->entries[index];
    if (name)
        WString_ToAscii(name, entry.senderName, nameSize);
    if (data)
        std::memcpy(data, entry.blueprint, *size);
    else if (size)
        *size = entry.blueprintSize;
    if (xuid)
        *xuid = entry.senderXuid;
    return true;
}

// 0x824A7038. Blueprints shared with the first player.
int32_t BlueprintInbox::BeginListing(Profile* profile, const void*, uint32_t first, uint32_t maxCount, uint32_t* task)
{
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    uint64_t xuid = 0;
    XUserGetXUID(userIndex, &xuid);
    return ContentServer_ListBlueprints(userIndex, xuid, 1, 0, 0, nullptr, first, maxCount, &this->ContentListing::totalEntries, entries,
                              &this->ContentListing::listedCount, task);
}

// 0x824A6F18
int32_t BlueprintInbox::BeginCount(Profile* profile, uint32_t* task)
{
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    uint64_t xuid = 0;
    XUserGetXUID(userIndex, &xuid);
    return ContentServer_CountBlueprints(userIndex, xuid, 1, 0, 0, nullptr, &countedTotal, countResult, &countedEntries, task);
}

// 0x824A81F0
BlueprintOutbox::~BlueprintOutbox() = default;
// 0x824A8D78, the compiler's this-adjusting thunk to the deleting destructor for the ContentListing base

void BlueprintOutbox::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826B9BC8
bool BlueprintOutbox::HasTransfer()
{
    return false;
}

// 0x824A8280. The blueprint's data goes up with the request itself.
int32_t BlueprintOutbox::BeginUpload(Profile* profile, const void* params, uint32_t* transfer, uint32_t* task)
{
    const auto* upload = static_cast<const BlueprintUploadParams*>(params);
    char name[128] = {};
    char16_t author[128] = {};
    char16_t title[128] = {};
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    ContentUpload::uploadData = nullptr;
    ContentUpload::uploadSize = 0;
    if (!upload->blueprint)
        return kFail;
    XamUserGetName(userIndex, name, 128);
    WString_Printf(author, 128, u"%hs", name);
    WString_Printf(title, 128, u"%hs", upload->recipientName);
    return ContentServer_SendBlueprint(userIndex, ContentUpload::uploadSize, author, title, upload->recipientXuid, upload->blueprintSize,
                                    upload->blueprint, transfer, task);
}

// 0x824E3AD0
void BlueprintOutbox::ReleaseUploadData(void*)
{
}

// 0x824A5DB8
uint32_t BlueprintOutbox::GetEntryTask(uint32_t index)
{
    return entries[index].fetchTask;
}

// 0x824A83E8. The first player's own blueprints.
int32_t BlueprintOutbox::BeginListing(Profile* profile, const void*, uint32_t first, uint32_t maxCount, uint32_t* task)
{
    uint64_t xuid = 0;
    XUserGetXUID(static_cast<uint32_t>(profile->padIndex), &xuid);
    return ContentServer_ListBlueprints(static_cast<uint32_t>(profile->padIndex), 0, 0, 1, 1, &xuid, first, maxCount,
                              &this->ContentListing::totalEntries, entries, &this->ContentListing::listedCount, task);
}

// 0x824A8388
int32_t BlueprintOutbox::BeginCount(Profile* profile, uint32_t* task)
{
    const auto userIndex = static_cast<uint32_t>(profile->padIndex);
    uint64_t xuid = 0;
    XUserGetXUID(userIndex, &xuid);
    return ContentServer_CountBlueprints(userIndex, 0, 0, 1, 1, &xuid, &this->ContentListing::countedTotal, countResult,
                                       &this->ContentListing::countedEntries, task);
}

// 0x821BCDA8
PhotoAlbum* PhotoAlbum_Get()
{
    if (s_photoAlbumCreated)
        return s_photoAlbum;
    s_photoAlbumCreated = 1;
    void* memory = Mem_Alloc(sizeof(PhotoAlbum));
    s_photoAlbum = memory ? new (memory) PhotoAlbum() : nullptr;
    return s_photoAlbum;
}

// 0x8226CC68
ReplayAlbum* ReplayAlbum_Get()
{
    if (s_replayAlbumCreated)
        return s_replayAlbum;
    s_replayAlbumCreated = 1;
    void* memory = Mem_Alloc(sizeof(ReplayAlbum));
    s_replayAlbum = memory ? new (memory) ReplayAlbum() : nullptr;
    return s_replayAlbum;
}

// 0x824A6130
ContentShare* ContentShare_Get()
{
    if (s_contentShareCreated)
        return s_contentShare;
    s_contentShareCreated = 1;
    void* memory = Mem_Alloc(sizeof(ContentShare));
    s_contentShare = memory ? new (memory) ContentShare() : nullptr;
    return s_contentShare;
}

// 0x824A6AD0
ReplayShare* ReplayShare_Get()
{
    if (s_replayShareCreated)
        return s_replayShare;
    s_replayShareCreated = 1;
    void* memory = Mem_Alloc(sizeof(ReplayShare));
    s_replayShare = memory ? new (memory) ReplayShare() : nullptr;
    return s_replayShare;
}

// 0x824A6DF8
BlueprintInbox* BlueprintInbox_Get()
{
    if (s_blueprintInboxCreated)
        return s_blueprintInbox;
    s_blueprintInboxCreated = 1;
    void* memory = Mem_Alloc(sizeof(BlueprintInbox));
    s_blueprintInbox = memory ? new (memory) BlueprintInbox() : nullptr;
    return s_blueprintInbox;
}

// 0x824A8110
BlueprintOutbox* BlueprintOutbox_Get()
{
    if (s_blueprintOutboxCreated)
        return s_blueprintOutbox;
    s_blueprintOutboxCreated = 1;
    void* memory = Mem_Alloc(sizeof(BlueprintOutbox));
    s_blueprintOutbox = memory ? new (memory) BlueprintOutbox() : nullptr;
    return s_blueprintOutbox;
}
