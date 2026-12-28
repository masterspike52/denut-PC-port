#include "core/asset_names.h"

#include "core/string_util.h"

std::map<AssetId, AssetName> g_assetNames;

// 0x8228C4F8. The stored name is copied before AssetId_FromName, which upper-cases XACT cue names.
void AssetNames_Register(const char* name)
{
    AssetName entry = {};
    String_CopyTruncated(entry.name, sizeof(entry.name), name);

    const AssetId id = AssetId_FromName(name, '\0');
    if (g_assetNames.find(id) != g_assetNames.end())
        return;
    g_assetNames.emplace(AssetId_FromName(name, '\0'), entry);
}

// 0x8228C468
const char* AssetNames_Find(const AssetId* id)
{
    auto it = g_assetNames.find(*id);
    if (it == g_assetNames.end())
        return nullptr;
    return it->second.name;
}
