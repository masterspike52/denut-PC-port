#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/entity.h"

struct ModelInstance;

// The Havok bodies an avatar gets from its model's assets, and its ragdoll.

extern AssetId g_trophyHouseHavokAsset;    // aid_havok_..._showdowntown_..._trophyhouse
extern AssetId g_trophyHouseDlcHavokAsset; // the DLC's, which takes its place

// Its own rigidBody: on its Havok asset's shape, or in a replay without one a capsule of the replay object's size.
void avatar_util_helper_822AB560(Entity* entity); // 0x822AB560
// Its bodyParts, and the systems of the Havok assets they come from: the asset with the id (its own havokAsset
// for null) lists them per attachment of the model, else each attachment's model names its own. depth is 0 at first.
void avatar_HandleMessage_helper_822AE098(Entity* entity, ModelInstance* model, const AssetId* id,
                                          int32_t depth); // 0x822AE098, the Xbox takes &model->attachments
void avatar_MakeAllBodiesFixed(Entity* entity); // 0x822ADDD0, those of its bodyParts and movingParts

// avatar_ragdoll.cpp. The ragdoll in the asset, matched with the model's bones; the caller frees it.
Entity_7B4* UsesStr_PART_s(const ModelInstance* model, const AssetId* asset); // 0x823715E0
// Its bodies, posed as the entity's bones are. With flags' first set the root body is keyframed.
Entity_7B0* avatar_HandleMessage_helper_82370620(Entity* entity, Entity_7B4* holder,
                                                 const uint8_t* flags); // 0x82370620
void avatar_HandleMessage_helper_82372370(const Entity_7B4* holder, void** chain,
                                          HavokArray* chains); // 0x82372370, its powered chain and a copy of that's
// Places the entry's body in the world, its own transform kept under that one, and gives it back.
void* avatar_HandleMessage_helper_82373438(const Entity_7B0_00_Entry* entry, const Matrix44& world,
                                           uint32_t filterInfo); // 0x82373438
