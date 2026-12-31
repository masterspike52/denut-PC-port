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
void Vehicle_Freeze(Entity* vehicle, VehicleBlock* block, float seconds,
                                               float cooldown);                                  // 0x82234970
void Vehicle_SendFreeze(Entity* vehicle, const VehicleBlock* block); // 0x824150D8
void Vehicle_ReduceGrip(Entity* vehicle, float seconds, float grip); // 0x825FAB88
void World_SplatViewport(GameWorld* world, uint32_t slot);            // 0x825FB838
void ScreenDroplets_AddTrail(ScreenDroplets* effects, float a, float b, uint32_t slot); // 0x82313A48, a new trail
void ScreenDroplets_AddSplat(ScreenDroplets* effects, uint32_t slot); // 0x82313D38, a splat
bool Vehicle_PlayFrostCue(Entity* vehicle, const uint32_t* cue, bool restart);       // 0x825FB488
void Vehicle_ShowFuelAndAmmoDials(Entity* vehicle); // 0x825FA748, its riders' fuel and ammo dials
void Vehicle_HandleRustMessage(Entity* vehicle, void* message); // 0x825FA950, the rust's messages
void Vehicle_DetachRustBall(Entity* vehicle, const Entity* ball); // 0x825FB760, one comes off
void Vehicle_UpdateEMPSparks(Entity* vehicle, float dt);                             // 0x825FAC40
void Vehicle_UpdateRust(Entity* vehicle, float dt);           // 0x825FAE48, its rust
void Vehicle_UpdateFrost(Entity* vehicle);                     // 0x825FB218, its frost
void Vehicle_ApplyRustDamage(Entity* vehicle, int32_t row);        // 0x825FB568, rust's damage
bool Vehicle_CanStillRust(const Entity* vehicle); // 0x825FB6A8, whether it can still rust
bool VehicleNetObj_RemovesRustBalls(MultiplayerObject* net);                  // 0x825F3200, whether its health is nearly gone
// Overlays the blocks, from value at low cells from the cell to 0 at high. more only raises amounts, without it they're
// only lowered; ask leaves out blocks that refuse frost.
void Vehicle_OverlayBlocksFromCell(Entity* vehicle, const TextureAsset* overlay, const TextureAsset* normals, float low,
                             float high, float value, const uint32_t* cell, int32_t more, int32_t ask); // 0x825FB960
