#pragma once

#include <cstdint>
#include <vector>

#include "core/asset_id.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"

// 20 bytes on the Xbox, from Mem_Alloc. One asset whose data was handed to the database in memory.
struct DlcEntry
{
    AssetId id;
    void* data; // Mem_Alloc memory the entry owns
    uint32_t size;
    uint32_t loaders; // loads using the data; a removed entry waits in orphans until 0
    uint32_t unk10;
};

// vtable 0x8210F110; 76 bytes on the Xbox. Assets added at run time from memory, through DlcAddTask and
// DlcRemoveTask; Engine_Init mounts it as database 0x83.
class DlcDatabase : public AssetDatabase
{
public:
    DlcDatabase(uint8_t id, uint32_t sortKey, int32_t priority); // 0x82292DB8
    ~DlcDatabase() override;                                     // 0x82292E60, the deleting form of 0x82292EB0

    AssetDatabase* Clone() override;              // 0x82292F48
    uint32_t Start() override;                    // 0x826B9BC8
    void Stop() override;                         // 0x824E3AD0
    uint32_t Poll(FileManager* manager) override; // 0x826B9BC8
    void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                 AssetDatabase** outDatabase, uintptr_t openContext) override;               // 0x82292F98
    void vf6() override;                                                                  // 0x824E3AD0
    void vf7() override;                                                                  // 0x824E3AD0
    uint32_t CollectMatching(const AssetNameFilter* filter, AssetIdList** list) override; // 0x822934B8
    uint32_t CollectByType(uint32_t type, AssetIdList** list) override;                   // 0x822935B8
    bool Contains(const AssetKey* key) override;                                          // 0x822936A8
    AssetLoader* CreateLoader(IoFile* file) override;                                     // 0x82293170
    void DestroyLoader(AssetLoader* loader) override;                                     // 0x82297AD0
    void ReleaseFile(IoFile* file) override;                                              // 0x82297AD0
    void AddAsset(const AssetKey* key, IoFile* file, uintptr_t unk) override;             // 0x824E3AD0
    void RemoveAsset(const AssetKey* key) override;                                              // 0x824E3AD0
    void AddIfMissing(const AssetKey* key, IoFile* file) override;                        // 0x824E3AD0
    bool SupportsReaders() override;                                                                 // 0x826B9BC8
    AssetFileReader* CreateReader(IoFile* file, void* unk, int32_t priority) override;            // 0x826B9BC8
    void DestroyReader(AssetFileReader* object) override;                                          // 0x824E3AD0
    AssetDatabaseTask* CreateAddTask(const AssetKey* key, uintptr_t fetchContext, uint32_t unk2, IoFile** outFile) override; // 0x822937A0
    void DestroyAddTask(AssetDatabaseTask* task) override;                                          // 0x82297AD0
    AssetDatabaseTask* CreateRemoveTask(const AssetKey* key, IoFile** file) override;                 // 0x82293808
    void DestroyRemoveTask(AssetDatabaseTask* task) override;                                          // 0x82297AD0

    std::vector<DlcEntry*> entries;
    std::vector<DlcEntry*> orphans; // removed while still loaded; freed by the last loader's release
};

// vtable 0x8210F1C4; 20 bytes on the Xbox. Gives back the load's use of its entry.
class DlcAssetState : public AssetState
{
public:
    DlcAssetState(DlcDatabase* database_, AssetId assetId_) : database(database_), assetId(assetId_) {}

    void ReleaseData() override; // 0x82294240
    uint32_t Size() override;    // 0x826C21E8, 20 on the Xbox
    void CloseFile() override;   // 0x82299328

    DlcDatabase* database;
    AssetId assetId;
};

// vtable 0x8210F1AC; 20 bytes on the Xbox. Hands out an entry's data as it is.
class DlcAssetLoader : public AssetLoader
{
public:
    uint32_t Start(int32_t priority, void* userData) override;                        // 0x826B9BC8
    uint32_t Poll(FileManager* manager, IoResult* out) override;                       // 0x82294018
    AssetState* CreateState(const AssetKey* key, uint32_t unk, void* memory) override; // 0x82294200
    uint32_t StateSize() override;                                                     // 0x826C21E8
    void vf5() override;                                                               // 0x824E3AD0
};

// vtable 0x8210F1D4; 24 bytes on the Xbox. CreateAddTask's task: fetches the asset's data and adds it as an entry.
class DlcAddTask : public AssetDatabaseTask
{
public:
    DlcAddTask(DlcDatabase* database_, const AssetKey* key_, uintptr_t fetchContext)
        : database(database_), key(key_), fetchContext(fetchContext)
    {
    }

    void Start(int32_t priority, void* userData) override; // 0x82294250
    uint32_t Poll() override;                              // 0x826B9BC8

    DlcDatabase* database;
    IoFile* file = nullptr;
    uint32_t unk0C = 0;
    const AssetKey* key;
    uintptr_t fetchContext; // passed to the fetch callback
};

// vtable 0x8210F18C; 24 bytes on the Xbox. CreateRemoveTask's task: removes the asset's entries.
class DlcRemoveTask : public AssetDatabaseTask
{
public:
    DlcRemoveTask(DlcDatabase* database_, IoFile* file_, const AssetKey* key_)
        : database(database_), file(file_), key(key_)
    {
    }

    void Start(int32_t priority, void* userData) override; // 0x82293FA0
    uint32_t Poll() override;                              // 0x826B9BC8

    DlcDatabase* database;
    IoFile* file;
    uint32_t unk0C = 0;
    const AssetKey* key;
};

void DlcDatabase_ReleaseLoad(DlcDatabase* database, const AssetId* id); // 0x82293298, a load's release
void* DlcDatabase_AddAsset(DlcDatabase* database, const AssetId* id, void* data,
                               uint32_t size);                        // 0x82293868, adds an entry
void DlcDatabase_RemoveAsset(DlcDatabase* database, const AssetId* id);     // 0x82293938, removes its entries
