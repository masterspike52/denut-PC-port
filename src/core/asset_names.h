#pragma once

#include <map>

#include "core/asset_id.h"

struct AssetName
{
    char name[128];
};

// Names seen in the database indexes, keyed by asset id.
extern std::map<AssetId, AssetName> g_assetNames; // 0x82E1B364

void AssetNames_Register(const char* name);    // 0x8228C4F8
const char* AssetNames_Find(const AssetId* id); // 0x8228C468, nullptr when unknown
