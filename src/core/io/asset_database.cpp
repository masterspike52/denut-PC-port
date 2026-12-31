#include "core/io/asset_database.h"

#include <cstdio>
#include <mutex>

#include "core/asset_id_list.h"
#include "core/asset_key.h"
#include "core/asset_name_filter.h"
#include "core/asset_names.h"
#include "core/io/asset_loader.h"
#include "core/io/async_core.h"
#include "core/io/async_file_system.h"
#include "core/io/file_manager.h"
#include "core/io/io_file.h"
#include "core/string_util.h"
#include "core/text_reader.h"
#include "game/localization.h"
#include "platform/platform.h"

namespace
{
constexpr uint32_t kLocTextSharedId = 0x115E8B39; // the one LocText asset that isn't per language
constexpr uint32_t kNoRevision = 0xFFFFFFFF;
constexpr float kBundleIndexVersion = 281.41f; // accepted for bundles whatever their current version

uint32_t LockTag()
{
    return platform::CurrentThreadId() + 1;
}

// Inlined into BuildAssetPath and Resolve: per-language text lives in its own directory.
bool IsLocalizedText(AssetId id)
{
    return AssetId_GetType(id) == AssetType_LocText && g_languageIndex && id != kLocTextSharedId;
}

// Inlined into Poll: whether an index line's version is still loadable.
bool IsCurrentVersion(AssetId id, float version)
{
    if (version <= 1.0f)
        return true;
    const uint32_t type = AssetId_GetType(id);
    if (version + 0.01f >= AssetType_GetVersion(type))
        return true;
    return (type == AssetType_Bundle || type == AssetType_StreamBundle) && version == kBundleIndexVersion;
}

void FreeResult(IoResult* result)
{
    if (result)
        IoResult_Delete(result);
}
} // namespace

// 0x82291648
IndexedAssetDatabase::IndexedAssetDatabase(const char* directory_, IoFile* indexFile_, uint8_t id_,
                                           uint32_t deviceIndex_, uint32_t sortKey_, int32_t priority_,
                                           AsyncCore* core_)
    : indexFile(indexFile_)
{
    id = id_;
    sortKey = sortKey_;
    priority = priority_;
    core = core_;
    deviceIndex = deviceIndex_;
    String_CopyTruncated(directory, sizeof(directory), directory_);
}

// 0x82291798
IndexedAssetDatabase::~IndexedAssetDatabase()
{
    RecursiveLock_Enter(&lock, 0, LockTag());
    if (platform::Event* event = lock.event.exchange(nullptr))
        platform::DestroyEvent(event);
}

// 0x82291820
AssetDatabase* IndexedAssetDatabase::Clone()
{
    return new IndexedAssetDatabase(directory, indexFile, id, deviceIndex, sortKey, priority, core);
}

// 0x82291880. Reads db_index.txt; the lock stays held until Poll has parsed it.
uint32_t IndexedAssetDatabase::Start()
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    uint32_t status = AsyncCore_PostOpen(core, indexFile, priority, nullptr, nullptr, &openResult);
    if (!status)
    {
        status = AsyncCore_PostRead(core, indexFile, indexFile->bufferOwner, 0, 0, nullptr, nullptr, nullptr,
                                    priority, nullptr, nullptr, &readResult);
        if (!status)
            status = AsyncCore_PostClose(core, indexFile, priority, nullptr, nullptr, &closeResult);
    }
    IoThread_Kick();
    return status ? status : kIoPending;
}

void IndexedAssetDatabase::Stop()
{
}

// 0x82291968. Each index line is "<name> <revision> <version>"; stale versions only get their name registered.
// A failed read leaves the three results allocated, as the original does.
uint32_t IndexedAssetDatabase::Poll(FileManager*)
{
    const uint32_t status = closeResult->status;
    if (status)
    {
        if (status != kIoPending && status != kIoIncomplete)
            RecursiveLock_Leave(&lock);
        return status;
    }

    void* buffer = readResult->buffer;
    TextReader reader{static_cast<const char*>(buffer), static_cast<const char*>(buffer),
                      static_cast<int32_t>(indexFile->size.load())};
    reader.line[0] = '\0';
    for (const char* line = TextReader_NextLine(&reader); line; line = TextReader_NextLine(&reader))
    {
        char name[128] = {};
        uint32_t revision = 0;
        float version = 0.0f;
        std::sscanf(line, "%127s %u %f", name, &revision, &version);
        const AssetId assetId = AssetId_FromName(name, 0);

        AssetNames_Register(name);
        if (IsCurrentVersion(assetId, version))
        {
            RecursiveLock_Enter(&lock, 1, LockTag());
            entries.insert({assetId, {assetId, revision}});
            RecursiveLock_Leave(&lock);
        }
    }

    AsyncCore_ReleaseBuffer(core, buffer, indexFile->bufferOwner);
    FreeResult(openResult);
    FreeResult(readResult);
    FreeResult(closeResult);
    RecursiveLock_Leave(&lock);
    return kIoSuccess;
}

// 0x82291BB0. Files from 0x83 and UPDATE: are kept; otherwise a newer revision here replaces the current file.
void IndexedAssetDatabase::Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase,
                                   IoFile** outFile, AssetDatabase** outDatabase, uintptr_t openContext)
{
    RecursiveLock_Enter(&lock, 1, LockTag());

    if (currentDatabase && (currentDatabase->id == kAssetDatabaseDlc || currentDatabase->id == kAssetDatabaseUpdate))
    {
        *outDatabase = currentDatabase;
        *outFile = currentFile;
        RecursiveLock_Leave(&lock);
        return;
    }

    auto it = entries.find(key->Key());
    if (it == entries.end())
    {
        RecursiveLock_Leave(&lock);
        return;
    }

    const uint32_t revision = it->second.revision;
    char path[kIoPathSize];
    AssetDatabase_BuildAssetPath(path, &key->id, id == kAssetDatabaseUpdate ? "UPDATE:\\" : g_gameRootPath,
                                 directory);

    IoFileDesc desc;
    desc.deviceIndex = deviceIndex;
    desc.bufferOwner = 1;
    desc.path = path;
    desc.revision = revision;

    if (currentFile)
    {
        if (id != kAssetDatabaseUpdate && revision <= currentFile->revision)
        {
            if (!IsLocalizedText(key->id))
            {
                *outFile = currentFile;
                *outDatabase = currentDatabase;
                RecursiveLock_Leave(&lock);
                return;
            }
            desc.revision = kNoRevision;
        }
        if (currentDatabase)
            currentDatabase->ReleaseFile(currentFile);
    }

    *outFile = AsyncCore_OpenFile(core, desc, openContext);
    *outDatabase = this;
    RecursiveLock_Leave(&lock);
}

void IndexedAssetDatabase::vf6()
{
}

void IndexedAssetDatabase::vf7()
{
}

// 0x82291F20. An empty filter matches every asset.
uint32_t IndexedAssetDatabase::CollectMatching(const AssetNameFilter* filter, AssetIdList** list)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    AssetIdList* const out = *list;
    for (const auto& [assetId, entry] : entries)
    {
        const AssetId found = entry.id;
        if (!filter->count || AssetNameFilter_Matches(AssetNames_Find(&found), filter->count, filter->tokens))
            AssetIdList_Add(out, &found);
    }
    RecursiveLock_Leave(&lock);
    return kIoSuccess;
}

// 0x82292038
uint32_t IndexedAssetDatabase::CollectByType(uint32_t type, AssetIdList** list)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    AssetIdList* const out = *list;
    for (const auto& [assetId, entry] : entries)
    {
        if (AssetId_GetType(entry.id) == type)
            AssetIdList_Add(out, &entry.id);
    }
    RecursiveLock_Leave(&lock);
    return kIoSuccess;
}

// 0x82292140
bool IndexedAssetDatabase::Contains(const AssetKey* key)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    const bool found = entries.count(key->Key()) != 0;
    RecursiveLock_Leave(&lock);
    return found;
}

// 0x82291EA0
AssetLoader* IndexedAssetDatabase::CreateLoader(IoFile* file)
{
    return new LooseAssetLoader(this, file);
}

// 0x82297AD0
void IndexedAssetDatabase::DestroyLoader(AssetLoader* loader)
{
    delete loader;
}

// 0x822921E8
void IndexedAssetDatabase::ReleaseFile(IoFile* file)
{
    AsyncCore_CloseFile(core, file);
}

// 0x822921F0
void IndexedAssetDatabase::AddAsset(const AssetKey* key, IoFile* file, uintptr_t)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    entries.insert({key->id, {key->id, file->revision}});
    RecursiveLock_Leave(&lock);
}

void IndexedAssetDatabase::RemoveAsset(const AssetKey*)
{
}

// 0x82292298
void IndexedAssetDatabase::AddIfMissing(const AssetKey* key, IoFile* file)
{
    RecursiveLock_Enter(&lock, 1, LockTag());
    if (!entries.count(key->Key()))
        AddAsset(key, file, 0);
    RecursiveLock_Leave(&lock);
}

// 0x826B9BD0
bool IndexedAssetDatabase::SupportsReaders()
{
    return true;
}

// 0x82292380. A priority of -1 uses the database's own.
AssetFileReader* IndexedAssetDatabase::CreateReader(IoFile* file, void*, int32_t priority_)
{
    return new AssetFileReader(this, file, priority_ == -1 ? priority : priority_);
}

// 0x82292428
void IndexedAssetDatabase::DestroyReader(AssetFileReader* object)
{
    if (object->file)
        AsyncCore_CloseFile(core, object->file);
    delete object;
}

// 0x826B9BC8
AssetDatabaseTask* IndexedAssetDatabase::CreateAddTask(const AssetKey*, uintptr_t, uint32_t, IoFile**)
{
    return nullptr;
}

void IndexedAssetDatabase::DestroyAddTask(AssetDatabaseTask*)
{
}

// 0x826B9BC8
AssetDatabaseTask* IndexedAssetDatabase::CreateRemoveTask(const AssetKey*, IoFile**)
{
    return nullptr;
}

void IndexedAssetDatabase::DestroyRemoveTask(AssetDatabaseTask*)
{
}

// 0x8228C3A8. Per-language text is a flat <loctext dir>%08x; everything else is <dir>tt\bb\bb\bb.
void AssetDatabase_BuildAssetPath(char* out, const AssetId* id, const char* device, const char* directory)
{
    const AssetId value = *id;
    if (IsLocalizedText(value))
    {
        String_Printf(out, kIoPathSize, "%s%s%08x", device, g_locTextDir, value);
        return;
    }
    String_Printf(out, kIoPathSize, "%s%s%02x\\%02x\\%02x\\%02x", device, directory, value >> 24,
                  (value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
}

// 0x8228C278. Adds the database at <device><directory> if it has a db_index.txt.
uint32_t AssetDatabase_Mount(const char* directory, uint8_t id, const char* device)
{
    char path[kIoPathSize];
    String_Printf(path, sizeof(path), "%s%s%s", device, directory, "db_index.txt");
    const uint32_t status = platform::FileStatus(path);
    if (status)
        return status;

    IoFileDesc desc;
    desc.path = path;
    IoFile* indexFile = AsyncCore_OpenFile(g_asyncCore, desc, 0);

    IndexedAssetDatabase database(directory, indexFile, id, 0, 2, 2, g_asyncCore);
    FileManager_AddDatabase(&database, nullptr, nullptr);
    IoThread_Kick();
    return kIoSuccess;
}

// 0x826CC1D0
void AssetDatabase_FindByType(uint32_t type, uint8_t database, AssetIdList** list)
{
    FileManager* manager = g_fileManager;
    std::lock_guard guard(manager->lock);
    for (AssetDatabase* candidate : manager->databases)
    {
        if (database == kAssetDatabaseAny || database == candidate->id)
            candidate->CollectByType(type, list);
    }
}
