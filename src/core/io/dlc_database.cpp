#include "core/io/dlc_database.h"

#include <new>

#include "core/asset_id_list.h"
#include "core/asset_key.h"
#include "core/asset_name_filter.h"
#include "core/asset_names.h"
#include "core/io/file_requests.h"
#include "core/io/io_file.h"
#include "core/memory.h"

namespace
{
constexpr uint32_t kErrorFileNotFound = 2; // ERROR_FILE_NOT_FOUND
constexpr uint32_t kNoRevision = 0xFFFFFFFF;

// Inlined at every use: the first entry for the id, or null.
DlcEntry* FindEntry(DlcDatabase* database, const AssetId* id)
{
    for (DlcEntry* entry : database->entries)
    {
        if (Movie_SameAsset(entry, id))
            return entry;
    }
    return nullptr;
}

void FreeEntry(DlcEntry* entry)
{
    Mem_Free(entry->data);
    Mem_Free(entry);
}
} // namespace

// 0x82292DB8
DlcDatabase::DlcDatabase(uint8_t id_, uint32_t sortKey_, int32_t priority_)
{
    id = id_;
    sortKey = sortKey_;
    priority = priority_;
}

// 0x82292EB0. Only the vectors' storage goes; the entries themselves aren't freed.
DlcDatabase::~DlcDatabase() = default;

// 0x82292F48. The clone starts empty.
AssetDatabase* DlcDatabase::Clone()
{
    return new DlcDatabase(id, sortKey, priority);
}

// 0x826B9BC8
uint32_t DlcDatabase::Start()
{
    return kIoSuccess;
}

void DlcDatabase::Stop()
{
}

// 0x826B9BC8
uint32_t DlcDatabase::Poll(FileManager*)
{
    return kIoSuccess;
}

// 0x82292F98. Any entry for the key replaces the current file, whichever database it came from.
void DlcDatabase::Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                          AssetDatabase** outDatabase, uintptr_t)
{
    if (!FindEntry(this, &key->id))
    {
        *outFile = currentFile;
        *outDatabase = currentDatabase;
        return;
    }

    if (currentFile && currentDatabase)
        currentDatabase->ReleaseFile(currentFile);

    IoFileDesc desc;
    desc.revision = kNoRevision;
    auto* resolved = new EntryFile(desc);
    resolved->entry = key->id;
    *outFile = resolved;
    *outDatabase = this;
}

void DlcDatabase::vf6()
{
}

void DlcDatabase::vf7()
{
}

// 0x822934B8
uint32_t DlcDatabase::CollectMatching(const AssetNameFilter* filter, AssetIdList** list)
{
    AssetIdList* const out = *list;
    for (const DlcEntry* entry : entries)
    {
        if (!filter->count || AssetNameFilter_Matches(AssetNames_Find(&entry->id), filter->count, filter->tokens))
            AssetIdList_Add(out, &entry->id);
    }
    return kIoSuccess;
}

// 0x822935B8
uint32_t DlcDatabase::CollectByType(uint32_t type, AssetIdList** list)
{
    AssetIdList* const out = *list;
    for (const DlcEntry* entry : entries)
    {
        if (AssetId_GetType(entry->id) == type)
            AssetIdList_Add(out, &entry->id);
    }
    return kIoSuccess;
}

// 0x822936A8
bool DlcDatabase::Contains(const AssetKey* key)
{
    return FindEntry(this, &key->id) != nullptr;
}

// 0x82293170. The entry's data stays until the load's state releases it.
AssetLoader* DlcDatabase::CreateLoader(IoFile* file)
{
    const AssetId assetId = static_cast<EntryFile*>(file)->entry;
    if (DlcEntry* entry = FindEntry(this, &assetId))
        ++entry->loaders;

    auto* loader = new DlcAssetLoader;
    loader->database = this;
    loader->file = file;
    return loader;
}

// 0x82297AD0
void DlcDatabase::DestroyLoader(AssetLoader* loader)
{
    delete loader;
}

// 0x82297AD0
void DlcDatabase::ReleaseFile(IoFile* file)
{
    delete file;
}

void DlcDatabase::AddAsset(const AssetKey*, IoFile*, uintptr_t)
{
}

void DlcDatabase::RemoveAsset(const AssetKey*)
{
}

void DlcDatabase::AddIfMissing(const AssetKey*, IoFile*)
{
}

// 0x826B9BC8
bool DlcDatabase::SupportsReaders()
{
    return false;
}

// 0x826B9BC8
AssetFileReader* DlcDatabase::CreateReader(IoFile*, void*, int32_t)
{
    return nullptr;
}

void DlcDatabase::DestroyReader(AssetFileReader*)
{
}

// 0x822937A0
AssetDatabaseTask* DlcDatabase::CreateAddTask(const AssetKey* key, uintptr_t fetchContext, uint32_t, IoFile** outFile)
{
    *outFile = nullptr;
    return new DlcAddTask(this, key, fetchContext);
}

// 0x82297AD0
void DlcDatabase::DestroyAddTask(AssetDatabaseTask* task)
{
    delete task;
}

// 0x82293808
AssetDatabaseTask* DlcDatabase::CreateRemoveTask(const AssetKey* key, IoFile** file)
{
    return new DlcRemoveTask(this, *file, key);
}

// 0x82297AD0
void DlcDatabase::DestroyRemoveTask(AssetDatabaseTask* task)
{
    delete task;
}

// 0x82294240
void DlcAssetState::ReleaseData()
{
    DlcDatabase_ReleaseLoad(database, &assetId);
}

// 0x826C21E8
uint32_t DlcAssetState::Size()
{
    return sizeof(DlcAssetState);
}

// 0x82299328
void DlcAssetState::CloseFile()
{
    delete file;
}

// 0x826B9BC8
uint32_t DlcAssetLoader::Start(int32_t, void*)
{
    return kIoSuccess;
}

// 0x82294018. Leaves the status to the caller.
uint32_t DlcAssetLoader::Poll(FileManager*, IoResult* out)
{
    const AssetId assetId = static_cast<EntryFile*>(file)->entry;
    const DlcEntry* entry = FindEntry(static_cast<DlcDatabase*>(database), &assetId);
    void* data = entry ? entry->data : nullptr;
    out->buffer.store(data, std::memory_order_release);
    out->size.store(entry ? entry->size : 0, std::memory_order_release);
    out->gpuSize.store(0, std::memory_order_release);
    return data ? kIoSuccess : kErrorFileNotFound;
}

// 0x82294200
AssetState* DlcAssetLoader::CreateState(const AssetKey* key, uint32_t, void* memory)
{
    if (!memory)
        return nullptr;
    return new (memory) DlcAssetState(static_cast<DlcDatabase*>(database), key->id);
}

// 0x826C21E8
uint32_t DlcAssetLoader::StateSize()
{
    return sizeof(DlcAssetState);
}

void DlcAssetLoader::vf5()
{
}

// 0x82294250. userData is the request's AssetRequestData; the Xbox returns 0, or 1627 when the fetch fails.
void DlcAddTask::Start(int32_t, void* userData)
{
    void* data = nullptr;
    uint32_t size = 0;
    if (static_cast<AssetRequestData*>(userData)->fetch(fetchContext, &data, &size))
        DlcDatabase_AddAsset(database, &key->id, data, size);
    else
        DlcDatabase_RemoveAsset(database, &key->id);
}

// 0x826B9BC8
uint32_t DlcAddTask::Poll()
{
    return kIoSuccess;
}

// 0x82293FA0
void DlcRemoveTask::Start(int32_t, void*)
{
    DlcDatabase_RemoveAsset(database, &key->id);
}

// 0x826B9BC8
uint32_t DlcRemoveTask::Poll()
{
    return kIoSuccess;
}

// 0x82293298. Drops a load's use of the live entry and of every orphan with the id; an orphan is freed at 0.
// The Xbox does both, so a reloaded asset's release also counts against its removed copy.
void DlcDatabase_ReleaseLoad(DlcDatabase* database, const AssetId* id)
{
    if (DlcEntry* entry = FindEntry(database, id))
        --entry->loaders;

    std::vector<DlcEntry*>& orphans = database->orphans;
    for (auto it = orphans.begin(); it != orphans.end(); ++it)
    {
        DlcEntry* orphan = *it;
        if (Movie_SameAsset(orphan, id) && !--orphan->loaders)
        {
            Mem_Free(orphan->data);
            orphans.erase(it);
            Mem_Free(orphan);
            return;
        }
    }
}

// 0x82293868. Replaces any entry for the id; returns the data.
void* DlcDatabase_AddAsset(DlcDatabase* database, const AssetId* id, void* data, uint32_t size)
{
    DlcDatabase_RemoveAsset(database, id);
    auto* entry = static_cast<DlcEntry*>(Mem_Alloc(sizeof(DlcEntry)));
    *entry = {*id, data, size, 0, 0};
    database->entries.push_back(entry);
    return entry->data;
}

// 0x82293938. Entries still being loaded move to the orphans; the rest are freed.
void DlcDatabase_RemoveAsset(DlcDatabase* database, const AssetId* id)
{
    std::vector<DlcEntry*>& entries = database->entries;
    for (auto it = entries.begin(); it != entries.end();)
    {
        DlcEntry* entry = *it;
        if (!Movie_SameAsset(entry, id))
        {
            ++it;
            continue;
        }
        if (entry->loaders)
            database->orphans.push_back(entry);
        else
            FreeEntry(entry);
        it = entries.erase(it);
    }
}
