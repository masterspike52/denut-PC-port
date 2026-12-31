#pragma once

#include <cstdint>

#include "core/asset_id.h"

// A loaded bundle; its index in g_bundleSlots is the id of the database that serves it.
struct BundleSlot
{
    AssetId id;
    uint32_t useCount; // BundleSlots_Acquire adds one when the bundle is already loaded
};

constexpr int kBundleSlotCount = 128;

extern BundleSlot g_bundleSlots[kBundleSlotCount];

// The lists BundleSlots_Acquire keeps in a bundle loader: a world's 0x11A4 to 0x15A4.
struct BundleOwner
{
    AssetId bundles[kBundleSlotCount];        // the ones it asked for itself
    AssetId specialBundles[kBundleSlotCount]; // 0x200, the Bundle_IsSpecial ones, dependencies included
    uint8_t hasSpecialBundles;                // 0x400
};

// Inlined in both loaders and both bundle databases' Poll: <GAME:\>bundle\tt\bbbbbb.
void AssetBundle_BuildPath(char* path, AssetId id);

bool Bundle_IsSpecial(const AssetId* id); // 0x8228BEE8
// False when the bundle was already loaded; true when it took a new slot, or found none free.
bool BundleSlots_Acquire(BundleOwner* owner, const AssetId* id, uint8_t* slot, bool dependency); // 0x8228B930
int32_t BundleSlots_Release(const AssetId* id); // 0x8228BCD8
void BundleSlots_UnloadUnused(); // port-only: inlined in BundleOwner_UnloadSpecialBundles and Level_Destroy
bool BundleOwner_DropTextureMips(BundleOwner* owner); // 0x8228C0A8
void BundleOwner_UnloadSpecialBundles(BundleOwner* owner);          // 0x8228BE30
bool BundleOwner_RestoreTextureMips(BundleOwner* owner);        // 0x8228BFF8

// The Xbox leaves a status or leftover r3 in r3, but no caller reads it.
void AssetBundle_Load(BundleOwner* owner, const AssetId* id, bool activate, bool fromStorage,
                      bool fromUpdate);                                       // 0x8228B5F0
void AssetBundle_LoadStream(BundleOwner* owner, const AssetId* id, bool wait); // 0x8228BAC8
void AssetBundle_LoadLocalized(BundleOwner* owner, const char* name, bool fromStorage,
                               bool fromUpdate); // 0x8228B4C0
void Game_LoadCommonBundles();                   // 0x8228B390
