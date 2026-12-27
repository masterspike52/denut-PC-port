#include "core/io/file_streamer.h"

#include <new>

#include "core/asset_key.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"
#include "core/io/async_file_system.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/thread_registry.h"
#include "game/loading_screen.h"
#include "platform/platform.h"

std::atomic<int32_t> g_assetWaitDepth; // 0x82E18240

namespace
{
constexpr uint32_t kErrorFileNotFound = 2;  // ERROR_FILE_NOT_FOUND
constexpr uint32_t kErrorInvalidHandle = 6; // ERROR_INVALID_HANDLE
constexpr uint32_t kNoReferences = 0xFFFF;

// Inlined into Pump and Release: frees an entry no request uses any more.
void ReleaseEntry(FileStreamer* streamer, StreamerEntry* entry, FileManager* manager)
{
    if (AssetTypeHandler* handler = FileManager_Handler(manager, entry->key->GetType()); handler && handler->onReleased)
        handler->onReleased(entry->result.buffer, entry->key);
    StreamerEntry_Free(entry);
    --streamer->entryCount;
}

// Inlined twice into HasPending: moves unreferenced entries of one map to the released list.
template <typename Map>
uint32_t CollectUnused(FileStreamer* streamer, Map& map)
{
    uint32_t count = 0;
    for (auto it = map.begin(); it != map.end();)
    {
        StreamerEntry* entry = it->second;
        if (entry->refCount)
        {
            ++it;
            continue;
        }
        ++count;
        it = map.erase(it);
        streamer->byData.erase(entry->result.buffer.load());
        streamer->released.push_back(entry);
    }
    return count;
}
} // namespace

// 0x826D0220. The key is copied into the same block, right after the entry.
StreamerEntry* FileStreamer_CreateEntry(FileStreamer* streamer, const AssetKey* key, uint8_t database,
                                        uint8_t freeWhenUnused, void* memory)
{
    AssetKey* copy = key->CopyTo(0, static_cast<uint8_t*>(memory) + sizeof(StreamerEntry));
    StreamerEntry* entry = memory ? new (memory) StreamerEntry(copy, database, freeWhenUnused, streamer) : nullptr;
    streamer->entries.emplace(copy->Key(), entry);
    ++streamer->entryCount;
    return entry;
}

// 0x822417E8
StreamerEntry* FileStreamer_Find(FileStreamer* streamer, const AssetKey* key, uint8_t database)
{
    auto it = streamer->entries.find(key->Key());
    if (it == streamer->entries.end())
        return nullptr;
    StreamerEntry* entry = it->second;
    if (entry->key->Compare(key))
        return nullptr;
    if (database != kAssetDatabaseAny && database != entry->database)
        return nullptr;
    return entry;
}

// 0x821F4E60
StreamerEntry* FileStreamer_FindByData(FileStreamer* streamer, void* data)
{
    auto it = streamer->byData.find(data);
    return it == streamer->byData.end() ? nullptr : it->second;
}

// 0x826D06D8. A new load of the key takes its place; the old entry lives on until released.
void FileStreamer_MoveToReloading(FileStreamer* streamer, StreamerEntry* entry)
{
    const AssetId id = entry->key->Key();
    auto it = streamer->entries.find(id);
    if (it == streamer->entries.end() || it->second != entry)
        return;
    streamer->entries.erase(it);
    streamer->reloading.emplace(id, entry);
}

// 0x826D05E8. Erases the key from the live map whichever entry holds it, as the original does.
void FileStreamer_RemoveEntry(FileStreamer* streamer, StreamerEntry* entry)
{
    const AssetId id = entry->key->Key();
    if (!streamer->entries.erase(id))
        streamer->reloading.erase(id);
    streamer->byData.erase(entry->result.buffer.load());
}

// 0x826D07C0
void StreamerEntry_Free(StreamerEntry* entry)
{
    if (entry->state)
    {
        entry->state->ReleaseData();
        delete entry->state;
    }
    IoFree(entry);
}

// 0x821F03D0. Returns false when the asset is already loaded; the callback has then run already.
bool FileStreamer_AcquireEntry(FileStreamer* streamer, const AssetKey* key, uint8_t database, uint32_t reload,
                               uint8_t freeWhenUnused, void* userData, StreamerEntry** outEntry,
                               LoadAssetRequest* group, IoCallback callback, bool* created)
{
    std::lock_guard guard(streamer->lock);
    *created = false;

    StreamerEntry* entry = FileStreamer_Find(streamer, key, database);
    bool load = true;
    if (!entry)
    {
        void* memory = IoAllocBlock(key->Size() + sizeof(StreamerEntry));
        *outEntry = FileStreamer_CreateEntry(streamer, key, database, freeWhenUnused, memory);
    }
    else
    {
        *outEntry = entry;
        if (reload)
        {
            FileStreamer_MoveToReloading(streamer, entry);
        }
        else if (entry->result.state == kIoResultComplete && entry->result.status == kIoSuccess)
        {
            ++entry->refCount;
            callback(&entry->result, userData);
            if (group)
                ++group->childrenDone;
            return false;
        }
        else
        {
            load = false;
        }
    }

    if (load)
    {
        ++streamer->loadsInFlight;
        *created = true;
    }
    ++(*outEntry)->refCount;
    ++(*outEntry)->requestsInFlight;
    return true;
}

// 0x826D0910. Frees released entries once no request still uses them.
uint32_t FileStreamer_Pump(FileStreamer* streamer, FileManager* manager)
{
    std::lock_guard guard(streamer->lock);
    uint32_t count = 0;
    for (auto it = streamer->released.begin(); it != streamer->released.end();)
    {
        ++count;
        StreamerEntry* entry = *it;
        if (entry->requestsInFlight)
        {
            ++it;
            continue;
        }
        it = streamer->released.erase(it);
        ReleaseEntry(streamer, entry, manager);
    }
    return count;
}

// 0x82204C88. Drops one reference to the asset that owns data.
uint32_t FileStreamer_Release(FileStreamer* streamer, void* data, uint32_t* outRefs, FileManager* manager)
{
    std::lock_guard guard(streamer->lock);
    uint32_t refs = kNoReferences;
    StreamerEntry* entry = FileStreamer_FindByData(streamer, data);
    if (entry && entry->refCount)
    {
        refs = --entry->refCount;
        if (!refs && entry->freeWhenUnused)
            FileStreamer_RemoveEntry(streamer, entry);
    }
    if (outRefs)
        *outRefs = refs;

    if (!entry)
        return kErrorFileNotFound;
    if (refs == kNoReferences)
        return kErrorInvalidHandle;

    if (!refs && entry->freeWhenUnused)
    {
        if (entry->requestsInFlight)
            streamer->released.push_back(entry);
        else
            ReleaseEntry(streamer, entry, manager);
    }
    return kIoSuccess;
}

// 0x826D0300. Holds the I/O thread off new requests while it moves every unreferenced asset to the released list.
uint32_t FileStreamer_HasPending(FileStreamer* streamer, FileManager* manager, uint32_t force)
{
    if (!force)
    {
        bool idle;
        {
            std::lock_guard guard(manager->lock);
            idle = !FileManager_IsBusy(manager);
        }
        if (!idle)
            return 1;
    }

    if (!manager->mountsInFlight)
        manager->mounting = 1;
    ++manager->mountsInFlight;

    while (!manager->requestsHeldBack)
    {
        if (manager->waitCallback)
            manager->waitCallback();
        platform::YieldThread();
    }
    while (!streamer->lock.try_lock())
    {
        if (manager->waitCallback)
            manager->waitCallback();
        platform::YieldThread();
    }

    uint32_t count = CollectUnused(streamer, streamer->entries);
    count += CollectUnused(streamer, streamer->reloading);
    count += static_cast<uint32_t>(streamer->released.size());
    streamer->lock.unlock();

    if (!--manager->mountsInFlight)
        manager->mounting = 0;
    return count;
}

// 0x8228F068
void FileStreamer_WaitForPending(uint32_t force)
{
    ++g_assetWaitDepth;
    while (FileStreamer_HasPending(&g_fileManager->streamer, g_fileManager, force))
    {
        LoadingScreen_KeepAlive();
        IoThread_Kick();
    }
    --g_assetWaitDepth;
}

// 0x82204DF0. Returns the asset's remaining references, or 0xFFFF if it had none.
uint32_t Asset_Release(void* data)
{
    const int32_t depth = ++g_assetWaitDepth;
    uint32_t refs = 0;
    FileStreamer_Release(&g_fileManager->streamer, data, &refs, g_fileManager);
    if (!ThreadRegistry_GetSlot(platform::CurrentThreadId()) && depth == 1)
        LoadingScreen_KeepAlive();
    --g_assetWaitDepth;
    return refs;
}

// 0x8228F0F0. The .data and .gpu sizes of a loaded asset.
uint32_t Asset_GetSize(void* data)
{
    FileStreamer* streamer = &g_fileManager->streamer;
    std::lock_guard guard(streamer->lock);
    StreamerEntry* entry = FileStreamer_FindByData(streamer, data);
    return entry ? entry->result.size + entry->result.gpuSize : 0;
}
