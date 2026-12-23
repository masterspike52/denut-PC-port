#include "game/app.h"

#include <bit>
#include <cstdlib>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/asset_handlers.h"
#include "game/display.h"
#include "game/font_renderer.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

namespace
{
constexpr size_t kPathSize = 260;
constexpr size_t kAssetPathSize = 259;
constexpr size_t kAssetNameSize = 128;
constexpr uint32_t kSpareCacheFiles = 20;

// The kinds of a cache file.
constexpr int32_t kCacheFileTexture = 1;
constexpr int32_t kCacheFileOther = 2;
constexpr int32_t kCacheFileNone = 3;

// A record of an "aid_xuicachefile_" asset; the list ends with one of kind 0.
struct CacheFileRecord
{
    int32_t kind;       // 0x00, its kind
    int32_t nextOffset; // 0x04, the offset to the next
    AssetId assetId;    // 0x08, the asset
};

// An element of XuiPackageSlot::cacheFiles, 12 bytes on the Xbox: an asset the package keeps loaded.
struct CacheFile
{
    int32_t kind;    // 0x00, its kind
    AssetId assetId; // 0x04
    void* asset;     // 0x08, its data
};

int32_t g_lastTexturePackage = kXuiPackageCount; // 0x82DA29B0, the package the last texture was found in

// By XuiAssetHead::folder (off_82DA29B4), then by its kind (off_82DA29C0, off_82DA29D0).
const char* const kFolders[] = {"banjox", "common", "banjoxdlc"};
const char* const kKinds[] = {"", "aid_xuiscene", "aid_xuiskin", "aid_xuifont"};
const char* const kExtensions[] = {"", "xur", "xur", "ttf"};

const CacheFileRecord* NextRecord(const CacheFileRecord* record)
{
    return reinterpret_cast<const CacheFileRecord*>(reinterpret_cast<const uint8_t*>(record) + record->nextOffset);
}

uint32_t CountRecords(const CacheFileRecord* record)
{
    uint32_t count = 0;
    for (; record->kind; record = NextRecord(record))
        ++count;
    return count;
}

// The package's asset by the format, or nullptr when there's none or it lists nothing.
CacheFileRecord* LoadCacheFileList(const char* format, const XuiPackageSlot* package, uint32_t* count)
{
    *count = 0;
    char name[kAssetNameSize];
    String_Printf(name, sizeof(name), format, "aid_xuicachefile_", package->assetName);
    const AssetId id = AssetId_FromName(name, 0);
    const AssetKey key(id);
    if (!FileManager_Contains(&key, kAssetDatabaseAny))
        return nullptr;
    auto* const records = static_cast<CacheFileRecord*>(Asset_Get(&id, 0));
    *count = CountRecords(records);
    if (*count)
        return records;
    Asset_Release(records);
    return nullptr;
}

void AssetFileName(char* name, size_t size, const char* assetName, uint32_t kind, uint32_t folder)
{
    String_Printf(name, size, "%s_%s_%s.%s", kKinds[kind], kFolders[folder], assetName, kExtensions[kind]);
}

// 0x823B5E90. Loads the records' assets, keeping a reference to each texture; how many of them had a known kind.
int32_t XuiResources_AddCacheFiles(XuiPackageSlot* package, const CacheFileRecord* record, uint32_t count)
{
    int32_t known = 0;
    for (; count; --count)
    {
        auto* const file = static_cast<CacheFile*>(Array_Push(&package->cacheFiles));
        *file = {kCacheFileNone, 0, nullptr};
        ++package->cacheFileCount;
        if (!record)
            continue;
        if (record->kind == kCacheFileTexture || record->kind == kCacheFileOther)
        {
            ++known;
            const bool isTexture = record->kind == kCacheFileTexture;
            void* const data = isTexture && !record->assetId ? nullptr : Asset_Get(&record->assetId, 0);
            if (data)
            {
                if (isTexture)
                {
                    D3DTexture* texture = nullptr;
                    TextureResource_D3DTexture(static_cast<const TextureAsset*>(data), &texture);
                    D3DResource_AddRef(texture);
                }
                *file = {record->kind, record->assetId, data};
            }
        }
        record = record->kind ? NextRecord(record) : nullptr;
        if (record && !record->kind)
            record = nullptr;
    }
    return known;
}

// 0x823B6400. For qsort, by asset; the Xbox never calls two of them equal.
int XuiResources_CompareCacheFiles(const void* a, const void* b)
{
    const AssetId first = static_cast<const CacheFile*>(a)->assetId;
    const AssetId second = static_cast<const CacheFile*>(b)->assetId;
    return first < second ? -1 : first > second;
}

// 0x823B6420. For Array_BinarySearch, given an AssetId.
int32_t XuiResources_CompareCacheFileWithId(const void* element, const void* key)
{
    const AssetId id = *static_cast<const AssetId*>(key);
    const AssetId other = static_cast<const CacheFile*>(element)->assetId;
    if (other == id)
        return kSearchFound;
    return id >= other ? kSearchAfter : kSearchBefore;
}

// 0x823B5FD8. Loads the assets its "depends" list and its own name.
void XuiPackage_OnLoaded(XuiPackageSlot* package)
{
    uint32_t dependCount = 0;
    uint32_t count = 0;
    CacheFileRecord* const depends = LoadCacheFileList("%s%sdepends", package, &dependCount);
    CacheFileRecord* const own = LoadCacheFileList("%s%s", package, &count);
    if (!dependCount && !count)
        return;
    package->cacheFiles = Array_Create(sizeof(CacheFile), dependCount + count + kSpareCacheFiles);
    if (depends)
    {
        XuiResources_AddCacheFiles(package, depends, dependCount);
        Asset_Release(depends);
    }
    if (own)
    {
        XuiResources_AddCacheFiles(package, own, count);
        Asset_Release(own);
    }
    const Array* const files = package->cacheFiles;
    if (files->end > files->begin)
        std::qsort(files->begin, Array_Count(files), files->elementSize, XuiResources_CompareCacheFiles);
}

// 0x823B6208
void XuiPackage_OnUnloaded(XuiPackageSlot* package)
{
    if (!package->cacheFiles)
        return;
    for (uint32_t i = 0; i < package->cacheFileCount; ++i)
    {
        auto* const file = static_cast<CacheFile*>(Array_At(package->cacheFiles, i));
        if (file->kind == kCacheFileTexture)
        {
            D3DTexture* texture = nullptr;
            TextureResource_D3DTexture(static_cast<const TextureAsset*>(file->asset), &texture);
            Resource_UnbindAndRelease(&texture);
        }
        if (file->kind == kCacheFileTexture || file->kind == kCacheFileOther)
            Asset_Release(file->asset);
    }
    Mem_Free(package->cacheFiles);
    package->cacheFiles = nullptr;
    package->cacheFileCount = 0;
}

// 0x823B6380
CacheFile* XuiResources_FindCacheFile(int32_t package, const AssetId* id)
{
    const XuiPackageSlot& slot = g_xuiPackages[package];
    if (!slot.loadedData || !slot.cacheFiles || slot.cacheFiles->end <= slot.cacheFiles->begin)
        return nullptr;
    return static_cast<CacheFile*>(Array_BinarySearch(slot.cacheFiles, slot.cacheFiles->begin,
                                                      slot.cacheFiles->end - slot.cacheFiles->elementSize,
                                                      XuiResources_CompareCacheFileWithId, id));
}
} // namespace

// 0x823B5D78. Past the last package the Xbox reads the button frame names after them, which count as loaded.
int32_t XuiPackage_Load(int32_t package, const char* name)
{
    if (package >= kXuiPackageCount || g_xuiPackages[package].loadedData)
        return 1;
    XuiPackageSlot& slot = g_xuiPackages[package];
    char16_t path[kPathSize];
    WString_Printf(path, kPathSize, u"%hs%hs%hs", "assetMan://", "aid_xuipackage_", slot.assetName);
    const bool loaded = XuiResourceLoadAllNoLoc(path, &slot.loadedData, &slot.loadedSize) >= 0;
    slot.loadedBy = name;
    if (loaded)
        XuiPackage_OnLoaded(&slot);
    return loaded;
}

// 0x823B5E28
void XuiPackage_Unload(int32_t package)
{
    XuiPackageSlot& slot = g_xuiPackages[package];
    if (!slot.loadedData)
        return;
    XuiFree(slot.loadedData);
    slot.loadedData = nullptr;
    slot.loadedSize = 0;
    slot.loadedBy = nullptr;
    XuiPackage_OnUnloaded(&slot);
}

// 0x823B62B0. Looks in the package the last one was found in first.
TextureRecord* XuiPackage_FindTexture(const AssetId* id)
{
    const AssetId asset = *id;
    const CacheFile* file = nullptr;
    if (g_lastTexturePackage != kXuiPackageCount)
        file = XuiResources_FindCacheFile(g_lastTexturePackage, &asset);
    for (int32_t i = 0; !file && i < kXuiPackageCount; ++i)
    {
        if (i == g_lastTexturePackage)
            continue;
        file = XuiResources_FindCacheFile(i, &asset);
        if (file)
            g_lastTexturePackage = i;
    }
    if (!file || !file->asset)
        return nullptr;
    D3DTexture* texture = nullptr;
    TextureResource_D3DTexture(static_cast<const TextureAsset*>(file->asset), &texture);
    D3DResource_AddRef(texture);
    return static_cast<TextureRecord*>(file->asset);
}

// 0x823B7828
bool XuiTypeface_Register(App* app, int32_t index, bool isDefault)
{
    const XuiAssetDesc& typeface = g_typefaceAssets[index];
    char file[kPathSize];
    AssetFileName(file, sizeof(file), typeface.name, typeface.kind, typeface.folder);
    char16_t path[kPathSize];
    WString_Printf(path, kPathSize, u"%hs%hs", "assetMan://", file);
    char16_t family[kPathSize];
    WString_Printf(family, kPathSize, u"%hs", typeface.familyOrPrefix);
    XuiTypeface descriptor{};
    descriptor.name = family;
    descriptor.locator = path;
    descriptor.baselineAdjust = std::bit_cast<float>(typeface.fontSizeBits);
    const bool registered = XuiRegisterTypeface(&descriptor, isDefault) >= 0;
    if (registered && isDefault)
        app->hasDefaultTypeface = 1;
    return registered;
}

// 0x823B7950. A scene's base path is its package in memory; a skin's or font's has its file name too.
void XuiAsset_GetPaths(const XuiAssetHead* asset, uintptr_t loadedBy, char16_t* basePath, char16_t* scenePath)
{
    constexpr uint32_t kSkin = 2;
    constexpr uint32_t kFont = 3;
    const XuiPackageSlot& package = g_xuiPackages[asset->packageIndex];
    if (!package.loadedData)
        XuiPackage_Load(static_cast<int32_t>(asset->packageIndex), reinterpret_cast<const char*>(loadedBy));
    char memory[kPathSize];
    String_Printf(memory, sizeof(memory), "%s%X,%X#", "memory://", Caff_Address(package.loadedData), package.loadedSize);
    char file[kPathSize];
    AssetFileName(file, sizeof(file), asset->name, asset->kind, asset->folder);
    WString_Printf(basePath, kAssetPathSize, u"%hs", memory);
    WString_Printf(scenePath, kAssetPathSize, u"%hs", file);
    if (asset->kind >= kSkin && asset->kind <= kFont)
        WString_AppendS(basePath, kAssetPathSize, scenePath);
}
