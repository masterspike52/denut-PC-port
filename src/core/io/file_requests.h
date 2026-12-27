#pragma once

#include <atomic>
#include <cstdint>

#include "core/asset_id.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"

class AssetDatabaseTask;
class AssetKey;
class AssetLoader;
class AssetState;
class BundleDatabase;
class AssetFileReader;
class IoFile;
struct Profile;
struct StreamerEntry;

namespace platform
{
struct Event;
}

// vtable 0x82167044; 64 bytes on the Xbox. Loads one asset into its streamer entry.
// Its type's onLoaded handler can post child loads with this request as their group.
class LoadAssetRequest : public FileRequest
{
public:
    using FileRequest::FileRequest;
    ~LoadAssetRequest() override; // 0x826D2B20

    void Begin(FileManager* manager) override;    // 0x826D2C10
    uint32_t Poll(FileManager* manager) override; // 0x826D2DA8
    void Cancel() override;                       // 0x826D2B88

    int32_t priority = 0; // negative uses the database's
    uint32_t reload = 0;
    AssetDatabase* database = nullptr;
    AssetLoader* loader = nullptr;
    StreamerEntry* entry = nullptr;
    LoadAssetRequest* group = nullptr; // the parent load counting this one as a child
    uint32_t childrenPosted = 0;
    uint32_t childrenDone = 0;
    uint8_t freeWhenUnused = 0;
    uint8_t created = 0; // this request does the load; otherwise it waits on another's
    uint32_t failed = 0;
    AssetState* state = nullptr;
};

// vtable 0x82167054; 52 bytes on the Xbox. Runs a database's vf20 task, then records the key in it.
class AddAssetRequest : public FileRequest
{
public:
    using FileRequest::FileRequest;
    ~AddAssetRequest() override; // 0x826D31F8

    void Begin(FileManager* manager) override;    // 0x826D3278
    uint32_t Poll(FileManager* manager) override; // 0x826D3310
    void Cancel() override;                       // 0x826D3690
    bool OnlyFlushes() const override;

    AssetKey* key = nullptr;
    uint8_t databaseId = 0;
    int32_t priority = 2;
    uintptr_t fetchContext = 0; // 0x20, for the fetch callback
    uint32_t unk24 = 0;
    AssetDatabase* database = nullptr;
    IoFile* file = nullptr;
    AssetDatabaseTask* task = nullptr;
};

// vtable 0x82167064; 44 bytes on the Xbox. Runs a database's vf22 task, then passes the key to its vf15.
class RemoveAssetRequest : public FileRequest
{
public:
    using FileRequest::FileRequest;
    ~RemoveAssetRequest() override; // 0x826D3400

    void Begin(FileManager* manager) override;    // 0x826D3480
    uint32_t Poll(FileManager* manager) override; // 0x826D3510
    void Cancel() override;                       // 0x826D3690

    AssetKey* key = nullptr;
    uint8_t databaseId = 0;
    int32_t priority = 2;
    AssetDatabase* database = nullptr;
    IoFile* file = nullptr; // 0x24, vf22 can fill it in
    AssetDatabaseTask* task = nullptr;
};

using ResolvedCallback = void (*)(const AssetKey* key, uint8_t databaseId, IoFile* file, void* userData);

// vtable 0x82167074; 40 bytes on the Xbox. Resolves a key and hands the file to a callback.
class ResolveAssetRequest : public FileRequest
{
public:
    using FileRequest::FileRequest;
    ~ResolveAssetRequest() override; // 0x826D3610

    void Begin(FileManager* manager) override;    // 0x826D36B8
    uint32_t Poll(FileManager* manager) override; // 0x826B9BC8
    void Cancel() override;                       // 0x826D3690

    AssetKey* key = nullptr;
    uint8_t databaseId = 0;
    AssetDatabase* database = nullptr;
    IoFile* file = nullptr;
    ResolvedCallback resolved = nullptr;
};

// Called with the vf20 request's unk; true when it filled in data and size.
using AssetDataFetch = bool (*)(uintptr_t unk, void** data, uint32_t* size);

// 320 bytes on the Xbox, zeroed. The userData of Asset_Request and the bundle requests.
struct AssetRequestData
{
    IoFile* file;    // Storage_SaveAssetAsync's file, deleted once it's written
    void* thumbnail; // 0x04, buffer for a content thumbnail lookup
    void** outData;  // receives the loaded data
    AssetId id;
    IoCallback callback; // run with callbackData once the load is done
    void* callbackData;
    platform::Event* event; // set by AssetBundle_OnLoaded
    AssetDataFetch fetch;   // 0x1C, gives the DLC database's vf20 task the asset's data
    uint8_t unk20[0x12C - 0x20];
    uint32_t* thumbnailSize; // 0x12C, in and out
    uint8_t slot;            // 0x130, the bundle slot AssetBundle_Load is mounting
    BundleDatabase* parent;  // 0x134, the bundle a dependency's load is counted against
    uint32_t allowsFailure;  // 0x138, Asset_Get's failed loads show the dirty-disc error while clear
    Profile* profile;        // 0x13C, the profile Player_OnInviteAccepted mounts storage for
};

extern std::atomic<int32_t> g_syncLoadCount; // synchronous loads in flight, each holding a g_syncLoadEvents event

void Class82157E70_util_callback_8228E128(const AssetKey* key, uint8_t databaseId, IoFile* file,
                                          void* userData); // 0x8228E128, fetches a content thumbnail
bool ContentDatabase_GetThumbnail(AssetDatabase* database, const uint32_t* id, void* thumbnail,
                                uint32_t* thumbnailSize); // 0x82297C48
bool ContentDatabase_SetThumbnail(AssetDatabase* database, const uint32_t* id, const void* thumbnail, uint32_t size,
                                Profile* profile); // 0x82297D08

uint32_t AssetRequest_Post(const AssetKey* key, uint8_t database, int32_t priority, uint32_t reload,
                           uint8_t freeWhenUnused, LoadAssetRequest* group, IoCallback callback,
                           void* userData); // 0x821F01E0
uint32_t Class82159308_util_826CC928(const AssetKey* key, IoFile* file, uint8_t database, uintptr_t fetchContext,
                                     IoCallback callback, void* userData); // 0x826CC928
uint32_t Group8228F978_826CCA60(const AssetKey* key, uint8_t database, void* userData); // 0x826CCA60
uint32_t Class82157E70_util_helper(const AssetKey* key, uint8_t database, void* userData); // 0x826CCD18

void AssetRequest_OnLoaded(IoResult* result, void* userData);                  // 0x8228F160
void AssetBundle_OnLoaded(IoResult* result, void* userData);                   // 0x8228B5E8
void Class82157E70_util_callback_8228E180(IoResult* result, void* userData);   // 0x8228E180
void meFileReadNow_helper_8228F930(IoResult* result, void* userData);          // 0x8228F930
AssetFileReader* Music_Init_callback_helper_8228F880(const AssetId* id, int32_t priority); // 0x8228F880
uint32_t Asset_Request(const AssetId* id, void** outData, int32_t priority, LoadAssetRequest* group,
                       uint8_t freeWhenUnused, IoCallback callback, void* callbackData); // 0x8228ECA0
platform::Event* AssetGet_TakeEvent();                             // 0x8228F810
void AssetGet_OnLoaded(IoResult* result, void* userData);         // 0x82241780
void* Asset_Get(const AssetId* id, uint8_t freeWhenUnused);       // 0x8222E6F0, waits for the load
