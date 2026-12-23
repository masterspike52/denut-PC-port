#pragma once

#include <cstdint>

struct AudioEmitterHandle;
struct Entity;
struct VehicleBlock;
struct GameWorld;

// The vehicle's sounds and dials.

void Vehicle_GetClass_callback_helper_82234FE0(Entity* vehicle, float dt); // 0x82234FE0, its sounds' step
void Vehicle_UpdateRoadNoiseAudio(Entity* vehicle, float dt);              // 0x825F9B90
void Vehicle_PlaySuspensionHitSound(Entity* vehicle);                      // 0x825FA048
// Whether a sound of the vehicle's own goes for a touch on its block: with several blocks always.
bool Group825FA1C8(Entity* vehicle, const VehicleBlock* block); // 0x825FA1C8
bool Vehicle_PlayImpactSound(Entity* vehicle, const VehicleBlock* block, float strength, float sharpness,
                             AudioEmitterHandle* sound); // 0x825F9950
bool UsesStr_mass_amount_vehicle_825F9A98(Entity* vehicle, const VehicleBlock* block,
                                           AudioEmitterHandle* sound); // 0x825F9A98, its slide
// The cue it topples with, its slider and what that is set to, for one that isn't on its wheels.
void UsesStr_vehicle_topple_cubes(Entity* vehicle, const uint32_t** cue, const char** slider, float* value); // 0x8222DBB8
// Its riders' dials and the local players' indicators for it.
void Vehicle_GetClass_callback_helper_825FA3A8(Entity* vehicle, GameWorld* world); // 0x825FA3A8
