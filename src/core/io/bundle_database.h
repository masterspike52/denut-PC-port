#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "assets/wave_bank.h"
#include "core/asset_id.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"
#include "core/io/file_requests.h"

struct BundleOwner;
struct Caff;

namespace platform
{
struct Event;
}

// One asset of a bundle: its id and the Caff symbol holding it.
struct BundleEntry
{
    AssetId id;
    uint32_t symbol;
};

// The bundle Caff's last symbol. Its arrays are 32-bit Caff addresses.
struct BundleHeader
{
    float version;
    uint32_t revision;
    uint32_t entries; // BundleEntry[entryCount]
    uint32_t entryCount;
    uint32_t dependencies; // AssetId[dependencyCount], the bundles mounted with this one
    uint32_t dependencyCount;
};

// vtable 0x820046E8; 752 bytes on the Xbox. A bundle mounted as a database; the content folder lists its assets,
// or a Caff from storage holds them. Poll mounts what it depends on; BundleDatabase_Activate requests every asset.
class BundleDatabase : public AssetDatabase
{
public:
    BundleDatabase(const char* directory, IoFile* file, uint8_t id, uint32_t deviceIndex, uint32_t sortKey,
                   int32_t priority, const AssetId* bundleId, AsyncCore* core, BundleOwner* owner,
                   void* storageData); // 0x8228FDA8
    ~BundleDatabase() override;        // deleting 0x8228FF40

    AssetDatabase* Clone() override;              // 0x8228FFB8
    uint32_t Start() override;                    // 0x82290020
    void Stop() override;                         // 0x82290118
    uint32_t Poll(FileManager* manager) override; // 0x82290508
    void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                 AssetDatabase** outDatabase, uintptr_t openContext) override;               // 0x82290C30
    void vf6() override;                                                                  // 0x824E3AD0
    void vf7() override;                                                                  // 0x824E3AD0
    uint32_t CollectMatching(const AssetNameFilter* filter, AssetIdList** list) override; // 0x82290E68
    uint32_t CollectByType(uint32_t type, AssetIdList** list) override;                   // 0x82290F20
    bool Contains(const AssetKey* key) override;                                          // 0x821DDD18
    AssetLoader* CreateLoader(IoFile* file) override;                                     // 0x82290E00
    void DestroyLoader(AssetLoader* loader) override;                                     // 0x82297AD0
    void ReleaseFile(IoFile* file) override;                                              // 0x82297AD0
    void AddAsset(const AssetKey* key, IoFile* file, uintptr_t unk) override;             // 0x824E3AD0
    void RemoveAsset(const AssetKey* key) override;                                              // 0x824E3AD0
    void AddIfMissing(const AssetKey* key, IoFile* file) override;                        // 0x824E3AD0
    bool SupportsReaders() override;                                                                 // 0x826B9BC8
    AssetFileReader* CreateReader(IoFile* file, void* unk, int32_t priority) override;            // 0x826B9BC8
    void DestroyReader(AssetFileReader* object) override;                                          // 0x824E3AD0
    AssetDatabaseTask* CreateAddTask(const AssetKey* key, uintptr_t unk, uint32_t unk2, IoFile** outFile) override; // 0x826B9BC8
    void DestroyAddTask(AssetDatabaseTask* task) override;                                          // 0x824E3AD0
    AssetDatabaseTask* CreateRemoveTask(const AssetKey* key, IoFile** file) override;                 // 0x826B9BC8
    void DestroyRemoveTask(AssetDatabaseTask* task) override;                                          // 0x824E3AD0
    virtual bool DependsOn(const BundleDatabase* other);                                  // 0x82290FB8

    std::shared_ptr<assets::ContentLoad> load; // port only: the header's, from the content folder
    IoFile* file;
    std::unordered_map<AssetId, const BundleEntry*> entries;
    Caff* caff = nullptr; // only from storage
    BundleHeader* header = nullptr;
    char directory[260];
    platform::Event* event;               // manual reset, set once Poll has finished
    std::atomic<int32_t> liveAssets = 0;  // its loaders and states
    BundleOwner* owner;
    void** assets = nullptr;              // what BundleDatabase_Activate's requests load into
    uint32_t dependenciesPosted = 0;
    uint32_t dependenciesLoaded = 0;
    AssetId bundleId;
    void* storageData; // from Storage_LoadAssetSync, released once parsed
    uint8_t fromStorage;
};

// vtable 0x8210F05C; 20 bytes on the Xbox. Keeps the bundle's Caff counted while the asset is loaded.
class BundleAssetState : public AssetState
{
public:
    BundleAssetState(BundleDatabase* database_, AssetKey* key_) : database(database_), key(key_) {}
    ~BundleAssetState() override; // 0x822915A0

    void ReleaseData() override; // 0x82291620
    uint32_t Size() override;    // 0x826C21E8, 20 on the Xbox
    void CloseFile() override;   // 0x82299328

    BundleDatabase* database;
    AssetKey* key;
};

// vtable 0x8210F1EC; 16 bytes on the Xbox. Hands out an asset that is already in the bundle's Caff, or loads it
// from the content folder.
class BundleAssetLoader : public AssetLoader
{
public:
    uint32_t Start(int32_t priority, void* userData) override;                        // 0x822942D0
    uint32_t Poll(FileManager* manager, IoResult* out) override;                       // 0x82294300
    AssetState* CreateState(const AssetKey* key, uint32_t unk, void* memory) override; // 0x822943E0
    uint32_t StateSize() override;                                                     // 0x826C21E8
    void vf5() override;                                                               // 0x824E3AD0
};

// One asset of a stream bundle; the port leaves its range of the stream bundle file at 0.
struct StreamBundleEntry
{
    AssetId id;
    uint32_t offset;
    uint32_t size;
};

// The first 20 bytes of a stream bundle file. The table after it lists the dependencies, then the entries.
struct StreamBundleHeader
{
    float version;
    uint32_t entrySize;
    uint32_t entryCount;
    uint32_t revision;
    uint32_t dependencyCount;
};

// vtable 0x8210F258; 732 bytes on the Xbox. A stream bundle mounted as a database, whose assets the Xbox reads
// from its open file one range at a time.
class StreamBundleDatabase : public AssetDatabase
{
public:
    StreamBundleDatabase(const char* directory, IoFile* file, uint8_t id, uint32_t deviceIndex, uint32_t sortKey,
                         int32_t priority, const AssetId* bundleId, AsyncCore* core,
                         BundleOwner* owner); // 0x82294858
    ~StreamBundleDatabase() override;         // deleting 0x822949B8

    AssetDatabase* Clone() override;              // 0x82294A20
    uint32_t Start() override;                    // 0x82294A88
    void Stop() override;                         // 0x82294B48
    uint32_t Poll(FileManager* manager) override; // 0x82294C18
    void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                 AssetDatabase** outDatabase, uintptr_t openContext) override;               // 0x822950C0
    void vf6() override;                                                                  // 0x824E3AD0
    void vf7() override;                                                                  // 0x824E3AD0
    uint32_t CollectMatching(const AssetNameFilter* filter, AssetIdList** list) override; // 0x822953A8
    uint32_t CollectByType(uint32_t type, AssetIdList** list) override;                   // 0x82295458
    bool Contains(const AssetKey* key) override;                                          // 0x822954F8
    AssetLoader* CreateLoader(IoFile* file) override;                                     // 0x822952E8
    void DestroyLoader(AssetLoader* loader) override;                                     // 0x82297AD0
    void ReleaseFile(IoFile* file) override;                                              // 0x82295590
    void AddAsset(const AssetKey* key, IoFile* file, uintptr_t unk) override;             // 0x824E3AD0
    void RemoveAsset(const AssetKey* key) override;                                              // 0x824E3AD0
    void AddIfMissing(const AssetKey* key, IoFile* file) override;                        // 0x824E3AD0
    bool SupportsReaders() override;                                                                 // 0x826B9BD0
    AssetFileReader* CreateReader(IoFile* file, void* unk, int32_t priority) override;            // 0x822955C8
    void DestroyReader(AssetFileReader* object) override;                                          // 0x82295678
    AssetDatabaseTask* CreateAddTask(const AssetKey* key, uintptr_t unk, uint32_t unk2, IoFile** outFile) override; // 0x826B9BC8
    void DestroyAddTask(AssetDatabaseTask* task) override;                                          // 0x824E3AD0
    AssetDatabaseTask* CreateRemoveTask(const AssetKey* key, IoFile** file) override;                 // 0x826B9BC8
    void DestroyRemoveTask(AssetDatabaseTask* task) override;                                          // 0x824E3AD0

    bool IsLoaded() const; // inlined: the event is set once Poll has finished

    std::shared_ptr<assets::ContentLoad> load; // port only: the header's and the table's, in one block
    IoFile* file;
    StreamBundleHeader* header = nullptr;
    AssetId* table = nullptr;              // the dependencies, then the entries
    StreamBundleEntry* tableEntries = nullptr;
    char directory[260];
    platform::Event* event; // manual reset, set once Poll has finished
    BundleOwner* owner;
    AssetId bundleId; // port only
    std::unordered_map<AssetId, const StreamBundleEntry*> entries;
};

// vtable 0x82001504; 24 bytes on the Xbox. Direct reads of one asset: the Xbox reads its range of the stream
// bundle file, the port its installed file; a wave bank's reads complete later, on another thread.
class StreamBundleReader : public AssetFileReader
{
public:
    StreamBundleReader(AssetDatabase* database_, IoFile* file_, int32_t priority_)
        : AssetFileReader(database_, file_, priority_)
    {
    }

    void Open(IoCallback callback, void* userData) override; // 0x82296298
    void Read(uint32_t offset, uint32_t size, void* buffer, void** outBuffer, uint32_t* outSize,
              IoCallback callback, void* userData) override; // 0x821B2580
    void Close(IoCallback callback, void* userData) override; // 0x82296318
    uint32_t FileSize() override;                             // 0x82296398

    std::vector<uint8_t> bytes; // port only: the installed file, while it's open
    std::unique_ptr<assets::WaveBankFile> waveBank; // port only: instead of bytes for a wave bank
};

void BundleDependency_OnLoaded(IoResult* result, void* userData); // 0x822904E0
void BundleDatabase_Activate(AssetDatabase* database);           // 0x82290A88
// Releases what BundleDatabase_Activate requested, then does the same for the loaded bundles it depends on.
void BundleDatabase_Deactivate(AssetDatabase* database); // 0x822901F0
void BundleDatabase_DeactivateById(const AssetId* id);             // 0x8228BD58
void BundleDatabase_DropMips(AssetDatabase* database, bool deep);         // 0x822903D8, drops its models' texture mips
void BundleDatabase_DropMipsById(const AssetId* id, bool deep);        // 0x8228C1E8, for the bundle the id names
void BundleDatabase_RestoreMips(AssetDatabase* database, bool deep);         // 0x822902A0, gets them back
void BundleDatabase_RestoreMipsById(const AssetId* id, bool deep);        // 0x8228C158, for the bundle the id names
