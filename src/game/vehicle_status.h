#pragma once

#include <cstdint>

struct Entity;
class MultiplayerObject;
struct VehicleBlock;
struct GameWorld;
struct ScreenDroplets;
struct TextureAsset;

// What a vehicle is hit with that lasts: frost, rust, lost grip and an EMP.

// Freezes the vehicle from the block, unless its shield takes it or it was frozen too recently.
void Vehicle_GetClass_callback_helper_82234970(Entity* vehicle, VehicleBlock* block, float seconds,
                                               float cooldown);                                  // 0x82234970
void Vehicle_GetClass_callback_helper_824150D8(Entity* vehicle, const VehicleBlock* block); // 0x824150D8
void Vehicle_GetClass_callback_helper_825FAB88(Entity* vehicle, float seconds, float grip); // 0x825FAB88
void Vehicle_GetClass_callback_helper_825FB838(GameWorld* world, uint32_t slot);            // 0x825FB838
void Vehicle_util_82313A48(ScreenDroplets* effects, float a, float b, uint32_t slot); // 0x82313A48, a new trail
void Vehicle_GetClass_callback_helper_82313D38(ScreenDroplets* effects, uint32_t slot); // 0x82313D38, a splat
bool Vehicle_shared_825FB488(Entity* vehicle, const uint32_t* cue, bool restart);       // 0x825FB488
void Vehicle_GetClass_callback_helper_825FA748(Entity* vehicle); // 0x825FA748, its riders' fuel and ammo dials
void Vehicle_GetClass_callback_helper_825FA950(Entity* vehicle, void* message); // 0x825FA950, the rust's messages
void Vehicle_GetClass_callback_helper_825FB760(Entity* vehicle, const Entity* ball); // 0x825FB760, one comes off
void Vehicle_UpdateEMPSparks(Entity* vehicle, float dt);                             // 0x825FAC40
void Vehicle_GetClass_callback_helper_825FAE48(Entity* vehicle, float dt);           // 0x825FAE48, its rust
void Vehicle_GetClass_callback_helper_825FB218(Entity* vehicle);                     // 0x825FB218, its frost
void Vehicle_GetClass_callback_helper_825FB568(Entity* vehicle, int32_t row);        // 0x825FB568, rust's damage
bool Vehicle_GetClass_callback_helper_825FB6A8(const Entity* vehicle); // 0x825FB6A8, whether it can still rust
bool Vehicle_shared_825F3200(MultiplayerObject* net);                  // 0x825F3200, whether its health is nearly gone
// Overlays the blocks, from value at low cells from the cell to 0 at high. more only raises amounts, without it they're
// only lowered; ask leaves out blocks that refuse frost.
void Vehicle_shared_825FB960(Entity* vehicle, const TextureAsset* overlay, const TextureAsset* normals, float low,
                             float high, float value, const uint32_t* cell, int32_t more, int32_t ask); // 0x825FB960
