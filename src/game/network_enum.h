#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "core/asset_id.h"

// A record of a "network enum" asset Live_Init loads, 20 bytes; the tables below hold them by load order.
struct NetworkEnumRecord
{
    AssetId assetId;         // 0x00, the asset id
    uint32_t weight;         // 0x04
    uint32_t hasNetObj;      // 0x08, Object_Create sets isNetworked on objects made from the asset while it's set
    uint32_t isSpecialBlock; // 0x0C
    uint32_t hasControls;    // 0x10
};

extern uint32_t g_networkEnumCount;                       // the records loaded
extern std::map<uint32_t, uint32_t> g_networkEnumIndices; // an asset id's index
extern std::vector<uint32_t> g_networkEnumAssets;         // the asset ids
extern std::vector<uint32_t> g_networkEnumWeights;        // each weight
extern std::vector<bool> g_networkEnumSpecialBlocks;      // each isSpecialBlock, set or clear
extern std::vector<bool> g_networkEnumHasNetObj;          // each hasNetObj
extern std::vector<bool> g_networkEnumHasControls;        // each hasControls
// The code the indices go in, weighted by each weight; Live_Init makes it.
extern class HuffmanTree* g_networkEnumHuffman;

void Live_LoadNetworkEnumAsset(const AssetId* id);    // 0x82358B70, adds the asset's records
uint32_t NetworkEnum_FindIndex(const AssetId* id);    // 0x82358D90, the Xbox traps on an unknown id
bool Common_util_helper_82358CD0(const AssetId* id);  // 0x82358CD0, the id's hasNetObj; false for an unknown id
