#pragma once

#include <cstdint>

#include "core/math.h"

struct Entity;
struct InlineArray;
struct Profile;
struct VehicleBlock;
struct VehicleBlockPoint;
struct WorldQuery;
struct GameWorld;

extern const Vec4 kTurnUpAxes[24]; // what each of kBlockTurns's turns takes to the y axis

Vec4 Vehicle_util_823670E0(const uint32_t* packed, const Vec4& offset); // 0x823670E0, the cell plus the offset
void Vehicle_shared_82615F60(const Entity* vehicle, const Vec4* local, Vec4* out); // 0x82615F60, in the world
// The cell the block's point faces.
void Vehicle_GetClass_callback_helper_82616210(const VehicleBlock* block, const VehicleBlockPoint* point,
                                               uint32_t* out); // 0x82616210
// The vehicle's block point nearest the target's position; onlyFree leaves out those that face a filled cell.
void Vehicle_GetClass_callback_helper_825EEF70(Entity* vehicle, const Entity* target, int32_t onlyFree,
                                               VehicleBlockPoint** point,
                                               VehicleBlock** block); // 0x825EEF70
VehicleBlock* Vehicle_shared_8260FEC8(const Entity* vehicle, const Vec4* position); // 0x8260FEC8, the nearest

// Whether what is carried can go back where it was on the vehicle, bit 0, and is in sight there, bit 1.
int32_t Vehicle_GetClass_callback_helper_825E81F0(Entity* vehicle, Entity* carried, Profile* player,
                                                  uint32_t* position, Vec4* rotation); // 0x825E81F0
int32_t Vehicle_util_helper_825E8388(Entity* vehicle, Entity* other, VehicleBlock* block,
                                     VehicleBlock* otherBlock, const VehicleBlockPoint* otherPoint,
                                     const VehicleBlockPoint* point, uint32_t* outPosition, Vec4* outRotation,
                                     Profile* player, GameWorld* world); // 0x825E8388
void Vehicle_util_helper_825E8808(Entity* vehicle, Entity* other, VehicleBlock* block,
                                  VehicleBlock* otherBlock, const uint32_t* position, const Vec4* rotation,
                                  GameWorld* world, uint32_t* flags); // 0x825E8808
void Vehicle_util_helper_825E8950(WorldQuery* query, Entity* vehicle, Entity* other, const uint32_t* position,
                                  const Vec4* rotation, uint16_t* flags); // 0x825E8950
// Where the other vehicle's block would be in the world with that one at the position on the vehicle.
void Vehicle_shared_825E8A68(Entity* vehicle, const VehicleBlock* block, const uint32_t* position,
                             const Vec4* rotation, Vec4* out); // 0x825E8A68

// Where an editor holds the vehicle, also kept in its heldPosition and heldRotation.
void Vehicle_util_825E86C0(Entity* vehicle, Vec4* position, Vec4* rotation); // 0x825E86C0
// The rotation turned level: about the y axis to the block turn nearest it, then that turn.
void Vehicle_util_helper_82367570(Vec4* out, const Vec4& rotation); // 0x82367570
// How many cells the vehicle must go up for the other to fit under it at the packed offset, turned by the entry.
float Vehicle_util_8224D340(Entity* vehicle, Entity* other, const uint32_t* offset, int32_t rotation); // 0x8224D340

// Damages the vehicle's blocks within the radius that no nearer one covers, by the damage table's row, and adds them
// to hit; 0 online or behind a shield.
int32_t Vehicle_GetClass_callback_helper_8223F138(Entity* vehicle, const Vec4* centre, float radius, int32_t row,
                                                  float scale, InlineArray* hit); // 0x8223F138
int Compare_FloatAt4Ascending(const void* a, const void* b);                      // 0x825DAC40
