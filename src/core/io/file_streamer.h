#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/asset_id.h"
#include "core/io/io_command.h"

class AssetKey;
class AssetState;
class FileManager;
class FileStreamer;
class LoadAssetRequest;

// 44 bytes on the Xbox, followed in the same block by the copy of its key.
struct StreamerEntry
{
    StreamerEntry(AssetKey* key_, uint8_t database_, uint8_t freeWhenUnused_, FileStreamer* streamer_)
        : key(key_), database(database_), freeWhenUnused(freeWhenUnused_), streamer(streamer_)
    {
        result.status.store(kIoIncomplete);
    }

    AssetKey* key;
    IoResult result = {};
    uint8_t database;       // the database that resolved it; 0xFF matches any
    uint8_t freeWhenUnused; // freed once its last reference is released
    uint16_t refCount = 0;
    AssetState* state = nullptr;
    uint8_t requestsInFlight = 0;
    FileStreamer* streamer;
};

// 0x826D0038 constructs it: 280 bytes on the Xbox, at FileManager+108.
// Tracks every loaded or loading asset by key and by data.
class FileStreamer
{
public:
    uint32_t unk00 = 88;
    std::unordered_map<AssetId, StreamerEntry*> entries;
    std::unordered_multimap<AssetId, StreamerEntry*> reloading; // replaced by a newer load of the same key
    std::unordered_map<void*, StreamerEntry*> byData;
    std::vector<StreamerEntry*> released; // freed by the pump once no request still uses them
    std::recursive_mutex lock;
    int32_t loadsInFlight = 0;
    int32_t entryCount = 0;
};

extern std::atomic<int32_t> g_assetWaitDepth; // callers inside an asset wait or release

StreamerEntry* FileStreamer_CreateEntry(FileStreamer* streamer, const AssetKey* key, uint8_t database,
                                        uint8_t freeWhenUnused, void* memory);                   // 0x826D0220
StreamerEntry* FileStreamer_Find(FileStreamer* streamer, const AssetKey* key, uint8_t database);  // 0x822417E8
StreamerEntry* FileStreamer_FindByData(FileStreamer* streamer, void* data);                       // 0x821F4E60
void FileStreamer_MoveToReloading(FileStreamer* streamer, StreamerEntry* entry);                  // 0x826D06D8
void FileStreamer_RemoveEntry(FileStreamer* streamer, StreamerEntry* entry);                      // 0x826D05E8
void StreamerEntry_Free(StreamerEntry* entry);                                                    // 0x826D07C0
bool FileStreamer_AcquireEntry(FileStreamer* streamer, const AssetKey* key, uint8_t database, uint32_t reload,
                               uint8_t freeWhenUnused, void* userData, StreamerEntry** outEntry,
                               LoadAssetRequest* group, IoCallback callback, bool* created); // 0x821F03D0
uint32_t FileStreamer_Pump(FileStreamer* streamer, FileManager* manager);                    // 0x826D0910
uint32_t FileStreamer_Release(FileStreamer* streamer, void* data, uint32_t* outRefs, FileManager* manager); // 0x82204C88
uint32_t FileStreamer_HasPending(FileStreamer* streamer, FileManager* manager, uint32_t force);            // 0x826D0300
void FileStreamer_WaitForPending(uint32_t force);                                                         // 0x8228F068

uint32_t Asset_Release(void* data);  // 0x82204DF0
uint32_t Asset_GetSize(void* data);  // 0x8228F0F0
