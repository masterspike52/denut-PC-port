#pragma once

#include <atomic>
#include <cstdint>
#include <unordered_map>

#include "core/asset_id.h"
#include "core/io/io_alloc.h"
#include "core/recursive_lock.h"

class AssetKey;
class AssetLoader;
class AsyncCore;
class AssetFileReader; // 0x8210F0F4
class FileManager;
class IoFile;
struct AssetIdList;
struct AssetNameFilter;
struct IoResult;

constexpr uint8_t kAssetDatabaseAny = 0xFF;    // matches every database
constexpr uint8_t kAssetDatabaseDebug = 0x81;  // the debug directory on GAME:
constexpr uint8_t kAssetDatabaseDlc = 0x83;    // resolved files from it are never replaced
constexpr uint8_t kAssetDatabaseUpdate = 0xA6; // UPDATE:\, whose files always win

// What CreateAddTask and CreateRemoveTask return, driven by AddAssetRequest and RemoveAssetRequest requests.
// IndexedAssetDatabase never makes one, so only the two slots those requests call are known.
class AssetDatabaseTask
{
public:
    virtual ~AssetDatabaseTask() = default;
    virtual void Start(int32_t priority, void* userData) = 0;
    virtual uint32_t Poll() = 0;
    virtual bool OnlyFlushes() const { return false; } // port only: as in FileRequest
};

// Base vtable 0x82166EC8. A set of assets the file manager can resolve keys against.
class AssetDatabase : public IoAllocated
{
public:
    virtual ~AssetDatabase() = default; // 0x826CF288
    virtual AssetDatabase* Clone() = 0;
    virtual uint32_t Start() = 0;
    virtual void Stop() = 0;
    virtual uint32_t Poll(FileManager* manager) = 0; // bundles post their dependencies to the manager
    virtual void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase,
                         IoFile** outFile, AssetDatabase** outDatabase, uintptr_t openContext) = 0;
    virtual void vf6() = 0;
    virtual void vf7() = 0;
    virtual uint32_t CollectMatching(const AssetNameFilter* filter, AssetIdList** list) = 0;
    virtual uint32_t CollectByType(uint32_t type, AssetIdList** list) = 0;
    virtual bool Contains(const AssetKey* key) = 0;
    virtual AssetLoader* CreateLoader(IoFile* file) = 0;
    virtual void DestroyLoader(AssetLoader* loader) = 0;
    virtual void ReleaseFile(IoFile* file) = 0;
    virtual void AddAsset(const AssetKey* key, IoFile* file, uintptr_t unk) = 0;
    virtual void RemoveAsset(const AssetKey* key) = 0;
    virtual void AddIfMissing(const AssetKey* key, IoFile* file) = 0;
    virtual bool SupportsReaders() = 0; // FileManager_Resolve can skip databases that return false
    virtual AssetFileReader* CreateReader(IoFile* file, void* unk, int32_t priority) = 0;
    virtual void DestroyReader(AssetFileReader* object) = 0;
    // unk is the write request's value for the fetch callback, a pointer on the Xbox.
    virtual AssetDatabaseTask* CreateAddTask(const AssetKey* key, uintptr_t unk, uint32_t unk2, IoFile** outFile) = 0;
    virtual void DestroyAddTask(AssetDatabaseTask* task) = 0;
    virtual AssetDatabaseTask* CreateRemoveTask(const AssetKey* key, IoFile** file) = 0;
    virtual void DestroyRemoveTask(AssetDatabaseTask* task) = 0;

    uint8_t id = 0;
    uint32_t sortKey = 0; // FileManager keeps its databases in ascending order of this
    int32_t priority = 0; // the I/O priority of its reads
    std::atomic<uint32_t> status = 0;
    std::atomic<int32_t> useCount = 0; // loaders in flight; a retired database waits for 0
    int32_t retiredFrames = 0;
    AsyncCore* core = nullptr;
    uint32_t deviceIndex = 0;
};

// One line of db_index.txt.
struct AssetIndexEntry
{
    AssetId id;
    uint32_t revision;
};

// vtable 0x8210F078; 400 bytes. Assets listed in <dir>db_index.txt, stored as <dir>tt\bb\bb\bb files.
class IndexedAssetDatabase : public AssetDatabase
{
public:
    IndexedAssetDatabase(const char* directory, IoFile* indexFile, uint8_t id, uint32_t deviceIndex,
                         uint32_t sortKey, int32_t priority, AsyncCore* core); // 0x82291648
    ~IndexedAssetDatabase() override;                                         // 0x82291798

    AssetDatabase* Clone() override; // 0x82291820
    uint32_t Start() override;       // 0x82291880
    void Stop() override;            // 0x824E3AD0, does nothing
    uint32_t Poll(FileManager* manager) override; // 0x82291968
    void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                 AssetDatabase** outDatabase, uintptr_t openContext) override;               // 0x82291BB0
    void vf6() override;                                                                  // 0x824E3AD0
    void vf7() override;                                                                  // 0x824E3AD0
    uint32_t CollectMatching(const AssetNameFilter* filter, AssetIdList** list) override; // 0x82291F20
    uint32_t CollectByType(uint32_t type, AssetIdList** list) override;                   // 0x82292038
    bool Contains(const AssetKey* key) override;                                          // 0x82292140
    AssetLoader* CreateLoader(IoFile* file) override;                                     // 0x82291EA0
    void DestroyLoader(AssetLoader* loader) override;                                     // 0x82297AD0
    void ReleaseFile(IoFile* file) override;                                              // 0x822921E8
    void AddAsset(const AssetKey* key, IoFile* file, uintptr_t unk) override;             // 0x822921F0
    void RemoveAsset(const AssetKey* key) override;                                              // 0x824E3AD0
    void AddIfMissing(const AssetKey* key, IoFile* file) override;                        // 0x82292298
    bool SupportsReaders() override;                                                                 // 0x826B9BD0
    AssetFileReader* CreateReader(IoFile* file, void* unk, int32_t priority) override;            // 0x82292380
    void DestroyReader(AssetFileReader* object) override;                                          // 0x82292428
    AssetDatabaseTask* CreateAddTask(const AssetKey* key, uintptr_t unk, uint32_t unk2, IoFile** outFile) override; // 0x826B9BC8
    void DestroyAddTask(AssetDatabaseTask* task) override;                                          // 0x824E3AD0
    AssetDatabaseTask* CreateRemoveTask(const AssetKey* key, IoFile** file) override;                 // 0x826B9BC8
    void DestroyRemoveTask(AssetDatabaseTask* task) override;                                          // 0x824E3AD0

    IoResult* openResult = nullptr;
    IoResult* readResult = nullptr;
    IoResult* closeResult = nullptr;
    IoFile* indexFile;
    std::unordered_map<AssetId, AssetIndexEntry> entries;
    char directory[260];
    RecursiveLock lock = {}; // held from Start until the index is parsed
};

void AssetDatabase_BuildAssetPath(char* out, const AssetId* id, const char* device,
                                  const char* directory);                   // 0x8228C3A8
uint32_t AssetDatabase_Mount(const char* directory, uint8_t id, const char* device); // 0x8228C278
void AssetDatabase_FindByType(uint32_t type, uint8_t database, AssetIdList** list);  // 0x826CC1D0
