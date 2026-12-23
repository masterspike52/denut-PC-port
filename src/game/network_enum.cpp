#include "game/network_enum.h"

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"

uint32_t g_networkEnumCount;                       // 0x82E0B140
std::map<uint32_t, uint32_t> g_networkEnumIndices; // 0x82E1B9C0
std::vector<uint32_t> g_networkEnumAssets;         // 0x82E1B9E0
std::vector<uint32_t> g_networkEnumWeights;        // 0x82E1B9F8
std::vector<bool> g_networkEnumSpecialBlocks;      // 0x82E1BA10
std::vector<bool> g_networkEnumHasNetObj;          // 0x82E1BA34
std::vector<bool> g_networkEnumHasControls;        // 0x82E1BA58
HuffmanTree* g_networkEnumHuffman;                 // 0x82E0AEDC

// 0x82358B70. A record's index is the count of records before it; the Xbox reserves g_networkEnumCount in each table.
void Live_LoadNetworkEnumAsset(const AssetId* id)
{
    void* const data = Asset_Get(id, 0);
    const uint32_t count = Asset_GetSize(data) / sizeof(NetworkEnumRecord);
    g_networkEnumCount += count;
    g_networkEnumAssets.reserve(g_networkEnumCount);
    g_networkEnumWeights.reserve(g_networkEnumCount);
    g_networkEnumSpecialBlocks.reserve(g_networkEnumCount);
    g_networkEnumHasNetObj.reserve(g_networkEnumCount);
    g_networkEnumHasControls.reserve(g_networkEnumCount);
    const auto* const records = static_cast<const NetworkEnumRecord*>(data);
    for (uint32_t i = 0; i < count; ++i)
    {
        const NetworkEnumRecord& record = records[i];
        g_networkEnumIndices.insert({record.assetId, static_cast<uint32_t>(g_networkEnumAssets.size())});
        g_networkEnumAssets.push_back(record.assetId);
        g_networkEnumWeights.push_back(record.weight);
        g_networkEnumSpecialBlocks.push_back(record.isSpecialBlock != 0);
        g_networkEnumHasNetObj.push_back(record.hasNetObj != 0);
        g_networkEnumHasControls.push_back(record.hasControls != 0);
    }
    Asset_Release(data);
}

// 0x82358D90
uint32_t NetworkEnum_FindIndex(const AssetId* id)
{
    return g_networkEnumIndices.at(*id);
}

// 0x82358CD0
bool Common_util_helper_82358CD0(const AssetId* id)
{
    if (g_networkEnumIndices.find(*id) == g_networkEnumIndices.end())
        return false;
    return g_networkEnumHasNetObj[NetworkEnum_FindIndex(id)];
}
