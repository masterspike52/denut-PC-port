#pragma once

#include <set>

#include <cstdint>

#include "core/asset_id.h"

struct IoResult;
struct Profile;

// A bundle request, Mem_Alloc'd, 28 bytes on the Xbox.
struct BundleRequest
{
    int32_t state;       // 0x00, 0 done, 1 still loading, 2 loaded with its asset, 3 to drop
    void* asset;         // 0x04, the asset, released at state 2
    uint32_t assetSize;  // 0x08, the asset's size once it's loaded
    AssetId assetId;     // 0x0C, the asset to load
    uint8_t isReleasing; // 0x10, set, after a barrier, before the asset is released
    uint8_t unk11[3];
    Profile* player; // 0x14, the player whose storage an id up to 1000 loads from
    uint8_t unk18;   // 0x18
    uint8_t unk19[3];
};

// The load's callback: state 2 with the asset's size, or 3 when the load failed.
void BundleRequest_OnLoaded(IoResult* result, void* request); // 0x8228A720

// Bundle requests waiting to finish; Game_Update drops each one once it's done.
extern std::set<BundleRequest*> g_pendingBundleSet; // 0x82E1B344

void Game_Update(); // 0x82283BB0
// Frees the request unless it's still loading, which keeps it in g_pendingBundleSet; true once freed.
bool BundleRequest_IsDone(BundleRequest* request); // 0x8228A780
