#include <cstddef>
#include <cstring>

#include "assets/loader.h"
#include "core/io/bundle_database.h"

namespace assets
{
namespace
{
bool ReadAids(const Json* list, std::vector<uint32_t>* out)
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

template <typename T>
void Append(const T* data, size_t count, std::vector<uint8_t>* out)
{
    const auto* const bytes = reinterpret_cast<const uint8_t*>(data);
    out->insert(out->end(), bytes, bytes + count * sizeof(T));
}
} // namespace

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

// The header, the dependencies, then the entries. Their symbols stay 0: the assets come from their own files.
bool BuildBundle(const InstalledFile& file, BuiltAsset* out)
{
    BundleFile bundle;
    if (!ReadBundle(file, &bundle))
        return false;
    BundleHeader header = {};
    header.version = bundle.version;
    header.revision = bundle.revision;
    header.dependencies = sizeof(header);
    header.dependencyCount = static_cast<uint32_t>(bundle.dependencies.size());
    header.entries = static_cast<uint32_t>(sizeof(header) + bundle.dependencies.size() * sizeof(AssetId));
    header.entryCount = static_cast<uint32_t>(bundle.entries.size());

    std::vector<uint8_t>& bytes = out->blob.bytes;
    Append(&header, 1, &bytes);
    Append(bundle.dependencies.data(), bundle.dependencies.size(), &bytes);
    for (const uint32_t id : bundle.entries)
    {
        const BundleEntry entry = {id, 0};
        Append(&entry, 1, &bytes);
    }
    out->blob.pointers = {offsetof(BundleHeader, dependencies), offsetof(BundleHeader, entries)};
    out->size = static_cast<uint32_t>(bytes.size());
    return true;
}

// The stream file's own layout: the header, the dependencies, then the entries, which have no range in a file here.
bool BuildStreamBundle(const InstalledFile& file, BuiltAsset* out)
{
    BundleFile bundle;
    if (!ReadBundle(file, &bundle))
        return false;
    StreamBundleHeader header = {};
    header.version = bundle.version;
    header.entrySize = sizeof(StreamBundleEntry);
    header.entryCount = static_cast<uint32_t>(bundle.entries.size());
    header.revision = bundle.revision;
    header.dependencyCount = static_cast<uint32_t>(bundle.dependencies.size());

    std::vector<uint8_t>& bytes = out->blob.bytes;
    Append(&header, 1, &bytes);
    Append(bundle.dependencies.data(), bundle.dependencies.size(), &bytes);
    for (const uint32_t id : bundle.entries)
    {
        const StreamBundleEntry entry = {id, 0, 0};
        Append(&entry, 1, &bytes);
    }
    out->size = static_cast<uint32_t>(bytes.size());
    return true;
}
} // namespace assets
