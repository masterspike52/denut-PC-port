#include <cstring>

#include "assets/loader.h"
#include "core/io/bundle_database.h"
#include "platform/low_heap.h"

namespace assets
{
namespace
{
struct BundleFile
{
    float version = 0.0f;
    uint32_t revision = 0;
    std::vector<AssetId> dependencies;
    std::vector<AssetId> entries;
};

bool ReadAids(const Json* list, std::vector<AssetId>* out)
{
    if (!list || list->GetKind() != Json::Kind::Array)
        return false;
    out->resize(list->Count());
    for (size_t i = 0; i < out->size(); ++i)
    {
        if (!ReadAid(list->At(i), &(*out)[i]))
            return false;
    }
    return true;
}

bool ReadBundle(const InstalledFile& file, BundleFile* out)
{
    Json document;
    if (!file.ReadJson(&document))
        return false;
    const Json* const version = document.Find("version");
    const Json* const revision = document.Find("revision");
    uint64_t number = 0;
    if (!version || !revision || !version->GetFloat(&out->version) || !revision->GetUnsigned(&number))
        return false;
    out->revision = static_cast<uint32_t>(number);
    return ReadAids(document.Find("dependencies"), &out->dependencies) &&
           ReadAids(document.Find("assets"), &out->entries);
}

// A block for a header, then the two arrays.
uint8_t* AllocBundle(size_t header, size_t dependencies, size_t entries, LoadedAsset* out)
{
    out->size = static_cast<uint32_t>(header + dependencies + entries);
    out->address = platform::low_heap::Alloc(out->size, 16);
    return static_cast<uint8_t*>(out->address);
}
} // namespace

// Its symbols stay 0: the assets come from their own files.
bool LoadBundle(const InstalledFile& file, LoadedAsset* out)
{
    BundleFile bundle;
    if (!ReadBundle(file, &bundle))
        return false;
    const size_t dependencyBytes = bundle.dependencies.size() * sizeof(AssetId);
    uint8_t* const block =
        AllocBundle(sizeof(BundleHeader), dependencyBytes, bundle.entries.size() * sizeof(BundleEntry), out);
    if (!block)
        return false;

    auto* const header = reinterpret_cast<BundleHeader*>(block);
    auto* const dependencies = reinterpret_cast<AssetId*>(header + 1);
    auto* const entries = reinterpret_cast<BundleEntry*>(dependencies + bundle.dependencies.size());
    header->version = bundle.version;
    header->revision = bundle.revision;
    header->entries = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(entries));
    header->entryCount = static_cast<uint32_t>(bundle.entries.size());
    header->dependencies = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(dependencies));
    header->dependencyCount = static_cast<uint32_t>(bundle.dependencies.size());
    std::memcpy(dependencies, bundle.dependencies.data(), dependencyBytes);
    for (size_t i = 0; i < bundle.entries.size(); ++i)
        entries[i] = {bundle.entries[i], 0};
    return true;
}

// The stream file's own layout: the header, the dependencies, then the entries, which have no range in a file here.
bool LoadStreamBundle(const InstalledFile& file, LoadedAsset* out)
{
    BundleFile bundle;
    if (!ReadBundle(file, &bundle))
        return false;
    const size_t dependencyBytes = bundle.dependencies.size() * sizeof(AssetId);
    uint8_t* const block = AllocBundle(sizeof(StreamBundleHeader), dependencyBytes,
                                       bundle.entries.size() * sizeof(StreamBundleEntry), out);
    if (!block)
        return false;

    auto* const header = reinterpret_cast<StreamBundleHeader*>(block);
    auto* const dependencies = reinterpret_cast<AssetId*>(header + 1);
    auto* const entries = reinterpret_cast<StreamBundleEntry*>(dependencies + bundle.dependencies.size());
    header->version = bundle.version;
    header->entrySize = sizeof(StreamBundleEntry);
    header->entryCount = static_cast<uint32_t>(bundle.entries.size());
    header->revision = bundle.revision;
    header->dependencyCount = static_cast<uint32_t>(bundle.dependencies.size());
    std::memcpy(dependencies, bundle.dependencies.data(), dependencyBytes);
    for (size_t i = 0; i < bundle.entries.size(); ++i)
        entries[i] = {bundle.entries[i], 0, 0};
    return true;
}
} // namespace assets
