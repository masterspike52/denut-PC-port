#include "core/io/file_requests.h"

#include <cstring>
#include <cwchar>
#include <mutex>
#include <new>

#include "core/asset_key.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"
#include "core/io/async_file_system.h"
#include "core/io/content_database.h"
#include "core/io/file_streamer.h"
#include "core/io/io_queue.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/thread_registry.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "libraries/xam.h"
#include "platform/platform.h"

namespace
{
constexpr uint32_t kErrorFileNotFound = 2;      // ERROR_FILE_NOT_FOUND
constexpr uint32_t kErrorPathNotFound = 3;      // ERROR_PATH_NOT_FOUND
constexpr uint32_t kErrorAlreadyExists = 183;   // ERROR_ALREADY_EXISTS, the asset was already loaded
constexpr uint32_t kEntryWaitingOnChildren = 1; // StreamerEntry result states
constexpr uint32_t kEntryLoaded = 2;
constexpr int32_t kDefaultPriority = 2;
constexpr uint32_t kErrorDeviceNotConnected = 1167; // ERROR_DEVICE_NOT_CONNECTED

// The content description the thumbnail lookup takes, laid out like the XDK's XCONTENT_DATA.
struct ContentData
{
    uint32_t deviceId;
    uint32_t contentType;
    wchar_t displayName[128];
    char fileName[43];
};

void RunOnLoaded(FileManager* manager, StreamerEntry* entry, void* userData, LoadAssetRequest* request)
{
    AssetTypeHandler* handler = FileManager_Handler(manager, entry->key->GetType());
    if (handler && handler->onLoaded)
        handler->onLoaded(&entry->result, userData, request);
}

void RunOnFinished(FileManager* manager, StreamerEntry* entry, void* userData)
{
    AssetTypeHandler* handler = FileManager_Handler(manager, entry->key->GetType());
    if (handler && handler->onFinished)
        handler->onFinished(&entry->result, userData);
}

// Inlined twice into LoadAssetRequest::Poll: the load is over, so its data can be looked up.
void PublishLoad(FileManager* manager, StreamerEntry* entry)
{
    FileStreamer* streamer = &manager->streamer;
    std::lock_guard guard(streamer->lock);
    --streamer->loadsInFlight;
    streamer->byData.insert({entry->result.buffer.load(), entry});
}

// Inlined into every post function: queues the request, or frees it if the queue refuses.
uint32_t PostRequest(FileRequest* request, IoResult* result)
{
    if (g_fileManager->requests->Push(request, false))
        return IoResult_Free(request, nullptr, result);
    return kIoSuccess;
}

// Inlined into the AssetRequestData callbacks.
void RunCallback(IoResult* result, AssetRequestData* data)
{
    if (data->callback)
        data->callback(result, data->callbackData);
}
} // namespace

// 0x826D2B20
LoadAssetRequest::~LoadAssetRequest()
{
    LoadAssetRequest::Cancel();
}

// 0x826D2C10. Only the request that created the entry loads it. The Xbox passes userData
// to Resolve and CreateState as an allocation hint, which the port has no use for.
void LoadAssetRequest::Begin(FileManager* manager)
{
    if (!created)
        return;

    IoFile* file = nullptr;
    FileManager_Resolve(manager, entry->key, entry->database, &database, &file, 0, false);
    if (!file || !database)
    {
        failed = 1;
        return;
    }

    entry->database = database->id;
    ++database->useCount;
    loader = database->CreateLoader(file);
    if (priority < 0)
        priority = database->priority;

    void* memory = IoAllocBlock(loader->StateSize());
    state = loader->CreateState(entry->key, 0, memory);
    entry->state = state;
    loader->state = state;
    state->file = file;
    loader->Start(priority, userData);
}

// 0x826D2DA8. Copies the entry's result to the caller's each poll; a failed load drops this request's reference.
uint32_t LoadAssetRequest::Poll(FileManager* manager)
{
    IoResult& loaded = entry->result;
    if (created)
    {
        if (!loader)
        {
            loaded.status.store(kErrorFileNotFound, std::memory_order_release);
            result->buffer.store(nullptr, std::memory_order_release);
        }
        else if (loaded.state == kEntryWaitingOnChildren)
        {
            if (childrenPosted != childrenDone)
                return kIoPending;
            RunOnFinished(manager, entry, userData);
            --database->useCount;
            database->DestroyLoader(loader);
            loaded.state.store(kEntryLoaded, std::memory_order_release);
            PublishLoad(manager, entry);
        }
        else
        {
            const uint32_t status = loader->Poll(manager, &loaded);
            loaded.status.store(status, std::memory_order_release);
            if (status != kIoPending && status != kIoIncomplete)
            {
                if (!status)
                    RunOnLoaded(manager, entry, userData, this);
                if (childrenPosted)
                {
                    loaded.state.store(kEntryWaitingOnChildren, std::memory_order_release);
                    return kIoPending;
                }
                if (!status)
                    RunOnFinished(manager, entry, userData);
                --database->useCount;
                database->DestroyLoader(loader);
                loader = nullptr;
                PublishLoad(manager, entry);
            }
        }
    }

    const uint32_t status = loaded.status;
    result->buffer.store(loaded.buffer.load(), std::memory_order_release);
    result->state.store(loaded.state.load(), std::memory_order_release);
    if (static_cast<int32_t>(loaded.unk14) > 0)
        result->unk14 = 1;
    result->size.store(loaded.size.load(), std::memory_order_release);
    result->gpuSize.store(loaded.gpuSize.load(), std::memory_order_release);

    if (status == kIoPending || status == kIoIncomplete || loaded.state == kEntryWaitingOnChildren)
        return status;

    if (group)
    {
        ++group->childrenDone;
        group = nullptr;
    }
    if (status && entry)
    {
        FileStreamer* streamer = &manager->streamer;
        uint16_t refs;
        {
            std::lock_guard guard(streamer->lock);
            refs = --entry->refCount;
            if (!refs)
            {
                --streamer->loadsInFlight;
                FileStreamer_RemoveEntry(streamer, entry);
                if (state)
                    state->CloseFile();
                StreamerEntry_Free(entry);
                --streamer->entryCount;
            }
        }
        if (!refs)
        {
            entry = nullptr;
            state = nullptr;
        }
    }
    return status;
}

// 0x826D2B88. Marks the entry finished with and lets the pump free it.
void LoadAssetRequest::Cancel()
{
    if (state)
        state->CloseFile();
    if (entry)
    {
        entry->result.state.store(kIoResultComplete, std::memory_order_release);
        std::lock_guard guard(entry->streamer->lock);
        --entry->requestsInFlight;
    }
}

// 0x826D31F8
AddAssetRequest::~AddAssetRequest()
{
    delete key;
}

// 0x826D3278
void AddAssetRequest::Begin(FileManager* manager)
{
    database = FileManager_FindDatabase(manager, databaseId);
    if (!database)
        return;
    task = database->vf20(key, fetchContext, unk24, &file);
    if (!task)
        return;
    ++database->useCount;
    task->Start(priority, userData);
}

// 0x826D3310. On success every loaded copy of the key is moved aside, so the next request loads it afresh.
uint32_t AddAssetRequest::Poll(FileManager* manager)
{
    if (!task)
        return kErrorFileNotFound;
    const uint32_t status = task->Poll();
    if (status == kIoPending || status == kIoIncomplete)
        return status;

    if (!status)
    {
        FileStreamer* streamer = &manager->streamer;
        {
            std::lock_guard guard(streamer->lock);
            while (StreamerEntry* entry = FileStreamer_Find(streamer, key, kAssetDatabaseAny))
                FileStreamer_MoveToReloading(streamer, entry);
        }
        database->AddAsset(key, file, fetchContext);
    }
    --database->useCount;
    database->vf21(task);
    return status;
}

bool AddAssetRequest::OnlyFlushes() const
{
    return task && task->OnlyFlushes();
}

// 0x826D3690. Deletes the key without clearing it, as the original does.
void AddAssetRequest::Cancel()
{
    delete key;
}

// 0x826D3400
RemoveAssetRequest::~RemoveAssetRequest()
{
    delete key;
}

// 0x826D3480
void RemoveAssetRequest::Begin(FileManager* manager)
{
    database = FileManager_FindDatabase(manager, databaseId);
    if (!database)
        return;
    task = database->vf22(key, &file);
    if (!task)
        return;
    ++database->useCount;
    task->Start(priority, userData);
}

// 0x826D3510
uint32_t RemoveAssetRequest::Poll(FileManager* manager)
{
    if (!database)
        return kErrorPathNotFound;
    if (!task)
        return kErrorFileNotFound;
    const uint32_t status = task->Poll();
    if (status == kIoPending || status == kIoIncomplete)
        return status;

    if (!status)
    {
        FileStreamer* streamer = &manager->streamer;
        {
            std::lock_guard guard(streamer->lock);
            while (StreamerEntry* entry = FileStreamer_Find(streamer, key, kAssetDatabaseAny))
                FileStreamer_MoveToReloading(streamer, entry);
        }
        database->vf15(key);
    }
    --database->useCount;
    database->vf23(task);
    return status;
}

// 0x826D3690
void RemoveAssetRequest::Cancel()
{
    delete key;
}

// 0x826D3610
ResolveAssetRequest::~ResolveAssetRequest()
{
    delete key;
}

// 0x826D36B8. The callback gets 0xFF and no file when no database has the key.
void ResolveAssetRequest::Begin(FileManager* manager)
{
    FileManager_Resolve(manager, key, databaseId, &database, &file, 0, false);
    if (!file)
    {
        resolved(key, kAssetDatabaseAny, nullptr, userData);
        return;
    }
    resolved(key, database->id, file, userData);
    database->ReleaseFile(file);
}

// 0x826B9BC8
uint32_t ResolveAssetRequest::Poll(FileManager*)
{
    return kIoSuccess;
}

// 0x826D3690
void ResolveAssetRequest::Cancel()
{
    delete key;
}

// 0x821F01E0. Returns 183 when the asset was already loaded; the callback has then run already.
uint32_t AssetRequest_Post(const AssetKey* key, uint8_t database, int32_t priority, uint32_t reload,
                           uint8_t freeWhenUnused, LoadAssetRequest* group, IoCallback callback, void* userData)
{
    FileManager* manager = g_fileManager;
    if (group)
        ++group->childrenPosted;

    StreamerEntry* entry = nullptr;
    bool created = false;
    if (!FileStreamer_AcquireEntry(&manager->streamer, key, database, reload, freeWhenUnused, userData, &entry,
                                   group, callback, &created))
        return kErrorAlreadyExists;

    auto* result = new (IoAlloc(sizeof(IoResult))) IoResult{};
    result->status.store(kIoIncomplete);

    auto* request = new LoadAssetRequest(callback, userData, result, 1);
    if (request)
    {
        request->priority = priority;
        request->reload = reload;
        request->entry = entry;
        request->group = group;
        request->freeWhenUnused = freeWhenUnused;
        request->created = created;
    }
    return PostRequest(request, result);
}

// 0x826CC928
uint32_t Class82159308_util_826CC928(const AssetKey* key, IoFile* file, uint8_t database, uintptr_t fetchContext,
                                     IoCallback callback, void* userData)
{
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_CreateAutoFree(&ownsResult);
    auto* request = new AddAssetRequest(callback, userData, result, ownsResult);
    if (request)
    {
        request->key = key->Clone(0);
        request->databaseId = database;
        request->priority = kDefaultPriority;
        request->fetchContext = fetchContext;
        request->file = file;
    }
    return PostRequest(request, result);
}

// 0x826CCA60
uint32_t Group8228F978_826CCA60(const AssetKey* key, uint8_t database, void* userData)
{
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_CreateAutoFree(&ownsResult);
    auto* request = new RemoveAssetRequest(AssetBundle_OnLoaded, userData, result, ownsResult);
    if (request)
    {
        request->key = key->Clone(0);
        request->databaseId = database;
        request->priority = kDefaultPriority;
    }
    return PostRequest(request, result);
}

// 0x826CCD18
uint32_t Class82157E70_util_helper(const AssetKey* key, uint8_t database, void* userData)
{
    uint32_t ownsResult = 0;
    IoResult* result = IoResult_CreateAutoFree(&ownsResult);
    auto* request = new ResolveAssetRequest(Class82157E70_util_callback_8228E180, userData, result, ownsResult);
    if (request)
    {
        request->key = key->Clone(0);
        request->databaseId = database;
        request->resolved = Class82157E70_util_callback_8228E128;
    }
    return PostRequest(request, result);
}

// 0x8228F160
void AssetRequest_OnLoaded(IoResult* result, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    if (!result->status && data->outData)
        *data->outData = result->buffer.load(std::memory_order_acquire);
    RunCallback(result, data);
    Mem_Free(data);
}

// 0x8228B5E8
void AssetBundle_OnLoaded(IoResult*, void* userData)
{
    platform::SetEvent(static_cast<AssetRequestData*>(userData)->event);
}

// 0x8228E180
void Class82157E70_util_callback_8228E180(IoResult* result, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    RunCallback(result, data);
    Mem_Free(data);
}

// 0x8228F930. The same code as 0x8228E180.
void meFileReadNow_helper_8228F930(IoResult* result, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    RunCallback(result, data);
    Mem_Free(data);
}

// 0x8228F880. A reader for the asset from whichever database has it; null when none does.
AssetFileReader* Music_Init_callback_helper_8228F880(const AssetId* id, int32_t priority)
{
    AssetKey key(*id);
    AssetRequestData data = {};
    data.id = *id;
    AssetDatabase* database = nullptr;
    IoFile* file = nullptr;
    FileManager_Resolve(g_fileManager, &key, kAssetDatabaseAny, &database, &file, reinterpret_cast<uintptr_t>(&data),
                        true);
    return database ? database->vf18(file, &data, priority) : nullptr;
}

// 0x8228E128
void Class82157E70_util_callback_8228E128(const AssetKey* key, uint8_t databaseId, IoFile*, void* userData)
{
    AssetDatabase* database = FileManager_FindDatabase(g_fileManager, databaseId);
    if (database)
    {
        auto* data = static_cast<AssetRequestData*>(userData);
        ContentDatabase_GetThumbnail(database, &key->id, data->thumbnail, data->thumbnailSize);
    }
}

// 0x82297C48. Reads the thumbnail of the content stored under the id.
bool ContentDatabase_GetThumbnail(AssetDatabase* database, const uint32_t* id, void* thumbnail,
                                uint32_t* thumbnailSize)
{
    ContentDatabaseEntry* entry = ContentDatabase_CopyEntry(database, id);
    if (!entry)
        return false;

    ContentData content;
    content.deviceId = entry->deviceId;
    content.contentType = 1;
    String_Printf(content.fileName, sizeof(content.fileName), "0x%08x", *id);
    wcscpy_s(content.displayName, 128, entry->packageTitle);
    const uint32_t userIndex = static_cast<uint32_t>(static_cast<ContentDatabase*>(database)->profile->padIndex);
    const uint32_t result = XamContentGetDeviceState(content.deviceId, nullptr)
                                ? kErrorDeviceNotConnected
                                : XamContentGetThumbnail(userIndex, &content, thumbnail, thumbnailSize, nullptr);
    Mem_Free(entry);
    return result == 0;
}

// 0x82297D08. Sets the thumbnail of the content stored under the id; when the profile's user can't, user 0
// tries with 0x80 added to the file name's first character.
bool ContentDatabase_SetThumbnail(AssetDatabase* database, const uint32_t* id, const void* thumbnail, uint32_t size,
                                Profile* profile)
{
    ContentDatabaseEntry* entry = ContentDatabase_CopyEntry(database, id);
    if (!entry)
        return false;

    ContentData content;
    content.deviceId = entry->deviceId;
    content.contentType = 1;
    String_Printf(content.fileName, sizeof(content.fileName), "0x%08x", *id);
    wcscpy_s(content.displayName, 128, entry->packageTitle);
    uint32_t result =
        j_XamContentSetThumbnail(static_cast<uint32_t>(profile->padIndex), &content, thumbnail, size, nullptr);
    if (result)
    {
        content.fileName[0] = static_cast<char>(content.fileName[0] + 0x80);
        result = j_XamContentSetThumbnail(0, &content, thumbnail, size, nullptr);
    }
    Mem_Free(entry);
    return result == 0;
}

// 0x8228ECA0. Loads an asset from any database; the main thread keeps the loading screen alive meanwhile.
uint32_t Asset_Request(const AssetId* id, void** outData, int32_t priority, LoadAssetRequest* group,
                       uint8_t freeWhenUnused, IoCallback callback, void* callbackData)
{
    AssetKey key(*id);
    auto* data = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(data, 0, sizeof(AssetRequestData));
    data->outData = outData;
    data->callback = callback;
    data->callbackData = callbackData;
    data->id = *id;

    if (AssetRequest_Post(&key, kAssetDatabaseAny, priority, 0, freeWhenUnused, group, AssetRequest_OnLoaded,
                          data) != kErrorAlreadyExists)
        IoThread_Kick();
    if (!ThreadRegistry_GetSlot(platform::CurrentThreadId()))
        LoadingScreen_KeepAlive();
    return kIoSuccess;
}

std::atomic<int32_t> g_syncLoadCount; // 0x82E1823C

// 0x8228F810. Each nested synchronous load takes the next of the two events.
platform::Event* AssetGet_TakeEvent()
{
    const int32_t index = g_syncLoadCount.fetch_add(1);
    platform::ResetEvent(g_syncLoadEvents[index]);
    return g_syncLoadEvents[index];
}

// 0x82241780
void AssetGet_OnLoaded(IoResult* result, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    std::atomic_thread_fence(std::memory_order_acquire);
    if (result->status)
    {
        // The Xbox then shows its dirty-disc error, which never returns; the PC has none.
        if (!data->allowsFailure)
            g_discReadFailed = 1;
    }
    else
    {
        *data->outData = result->buffer.load(std::memory_order_acquire);
    }
    std::atomic_thread_fence(std::memory_order_release);
    platform::SetEvent(data->event);
}

// 0x8222E6F0. Loads an asset and waits for it, keeping the loading screen alive; null on failure.
void* Asset_Get(const AssetId* id, uint8_t freeWhenUnused)
{
    // The retail Banjoland act 5 game 4 challenge is swapped for the DLC's.
    const AssetId retail = AssetId_FromName("aid_challenge_banjox_banjoland_act5_game4", 0);
    const AssetId dlc = AssetId_FromName("aid_challenge_banjoxdlc_banjoland_act5_game4", 0);
    if (Movie_SameAsset(id, &retail))
        id = &dlc;
    void* loaded = nullptr;
    if (!*id)
        return nullptr;

    AssetKey key(*id);
    AssetRequestData data = {};
    data.outData = &loaded;
    data.id = *id;
    data.event = AssetGet_TakeEvent();
    std::atomic_thread_fence(std::memory_order_release);
    if (AssetRequest_Post(&key, kAssetDatabaseAny, kDefaultPriority, 0, freeWhenUnused, nullptr, AssetGet_OnLoaded,
                          &data) != kErrorAlreadyExists)
    {
        IoThread_Kick();
        LoadingScreen_KeepAlive();
        if (!platform::TryWaitEvent(data.event))
        {
            while (!platform::WaitEventFor(data.event, 1))
                LoadingScreen_KeepAlive();
        }
    }
    g_syncLoadCount.fetch_sub(1);
    return loaded;
}
