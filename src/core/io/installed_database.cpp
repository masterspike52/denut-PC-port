#include "core/io/installed_database.h"

#include <cstdint>

#include "assets/content.h"
#include "core/asset_id.h"
#include "core/asset_key.h"
#include "core/io/asset_database.h"
#include "core/io/asset_loader.h"
#include "core/io/file_manager.h"
#include "core/io/io_file.h"

namespace
{
constexpr uint8_t kDatabaseId = 0xFE;
constexpr int32_t kReadPriority = 2; // as bundles have

thread_local int t_scopes = 0;

bool IsOffered(AssetId id)
{
    return AssetId_GetType(id) != AssetType_Bundle && assets::Content_Has(id);
}

class InstalledDatabase : public AssetDatabase
{
public:
    InstalledDatabase()
    {
        id = kDatabaseId;
        sortKey = UINT32_MAX; // after all others
        priority = kReadPriority;
    }

    void Resolve(const AssetKey* key, IoFile* currentFile, AssetDatabase* currentDatabase, IoFile** outFile,
                 AssetDatabase** outDatabase, uintptr_t) override
    {
        const bool isTaken = currentDatabase || !IsOffered(key->id);
        *outFile = isTaken ? currentFile : new EntryFile(IoFileDesc{});
        *outDatabase = isTaken ? currentDatabase : this;
    }
    bool Contains(const AssetKey* key) override { return t_scopes > 0 && IsOffered(key->id); }

    AssetLoader* CreateLoader(IoFile* resolved) override
    {
        auto* const loader = new StreamedAssetLoader; // it only needs the asset's id
        loader->database = this;
        loader->bundleId = 0;
        delete resolved;
        return loader;
    }
    void DestroyLoader(AssetLoader* loader) override { delete loader; }
    void ReleaseFile(IoFile* file) override { delete file; }

    // It's put among the others once and for all, and never listed nor written to.
    AssetDatabase* Clone() override { return this; }
    uint32_t Start() override { return kIoSuccess; }
    void Stop() override {}
    uint32_t Poll(FileManager*) override { return kIoSuccess; }
    void vf6() override {}
    void vf7() override {}
    uint32_t CollectMatching(const AssetNameFilter*, AssetIdList**) override { return kIoSuccess; }
    uint32_t CollectByType(uint32_t, AssetIdList**) override { return kIoSuccess; }
    void AddAsset(const AssetKey*, IoFile*, uintptr_t) override {}
    void RemoveAsset(const AssetKey*) override {}
    void AddIfMissing(const AssetKey*, IoFile*) override {}
    bool SupportsReaders() override { return false; } // it has no files to read bit by bit
    AssetFileReader* CreateReader(IoFile*, void*, int32_t) override { return nullptr; }
    void DestroyReader(AssetFileReader*) override {}
    AssetDatabaseTask* CreateAddTask(const AssetKey*, uintptr_t, uint32_t, IoFile**) override { return nullptr; }
    void DestroyAddTask(AssetDatabaseTask*) override {}
    AssetDatabaseTask* CreateRemoveTask(const AssetKey*, IoFile**) override { return nullptr; }
    void DestroyRemoveTask(AssetDatabaseTask*) override {}
};
} // namespace

void InstalledDatabase_Mount()
{
    static const bool isMounted = [] { return FileManager_InsertDatabase(g_fileManager, new InstalledDatabase), true; }();
    static_cast<void>(isMounted);
}

InstalledAssetsScope::InstalledAssetsScope()
{
    ++t_scopes;
}

InstalledAssetsScope::~InstalledAssetsScope()
{
    --t_scopes;
}
