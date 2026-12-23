#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/vehicle_block_grid.h"

struct Array;
struct Entity;
struct Entity_C40;
struct Profile;
struct GameWorld;
struct VehicleBlueprint;

// The cell's place in the world: its offset from the grid's centre, turned by the vehicle and moved to it.
void Vehicle_GridPosToWorld(Entity* vehicle, const uint32_t* packed, Vec4* out); // 0x825EE018
VehicleBlock* Vehicle_GetSingleBlock(Entity* vehicle); // 0x825EE2D0, null unless it has one block
void VehicleBlockGrid_GetCentroidGridPos(VehicleBlockGrid* grid, uint32_t* out); // 0x825EB660
// Which axis the vector lies on, 0 to 2 for x, y and z either way, else -1.
int32_t entityMindPlayer_shared_82367CC0(const Vec4& v); // 0x82367CC0
// Visits the cells the block fills where it sits on its vehicle.
int32_t entityStateJumpAtVehicle_util(const VehicleBlock* block, BlockCellVisitor visitor,
                                      void* context); // 0x8260E6A0

// Where the other vehicle goes and how it turns to put its origin cell at the position on the vehicle.
void entityMindPlayer_util_825E7C00(Entity* vehicle, Entity* other, const uint32_t* position, const Vec4* rotation,
                                    Vec4* outPosition, Vec4* outRotation); // 0x825E7C00
void entityMindPlayer_util_825E7E00(Entity* vehicle); // 0x825E7E00, clears the local players' editor marks
void Vehicle_util_825E7E90(Entity* vehicle, int32_t add); // 0x825E7E90, counts an editor holding it

int32_t Vehicle_util_callback_825EC2A0(const uint32_t* cell, void* context); // 0x825EC2A0
// Whether the other grid's cells, turned and moved to the position, land only on empty or 0x40-flagged cells.
bool Vehicle_util_825EB4A8(VehicleBlockGrid* grid, VehicleBlockGrid* other, const uint32_t* position,
                           const Vec4* rotation, GameWorld* world, Profile* player,
                           uint32_t* flags); // 0x825EB4A8
// Whether the other vehicle's shape cast from from to to hits anything but the two; with only, just the vehicle.
bool entityMindPlayer_util_825EC8C8(Entity* vehicle, Entity* other, const Vec4* to, const Vec4* from,
                                    const Vec4* rotation, int32_t only); // 0x825EC8C8
// Whether the other vehicle's shape at the position overlaps anything but the two; then clears flag 2.
bool Vehicle_util_helper_825ECA40(Entity* vehicle, Entity* other, const Vec4* position, const Vec4* rotation,
                                  uint32_t* flags); // 0x825ECA40
// Whether the other vehicle fits on the vehicle at the position: under 250 blocks with extra, the cells free with
// cells, nothing in the way, and with touch, a point of each meeting.
bool Vehicle_util_825ECBF8(Entity* vehicle, Entity* other, const uint32_t* position, const Vec4* rotation,
                           Profile* player, int32_t touch, int32_t cells, uint32_t* flags,
                           int32_t extra); // 0x825ECBF8
// Marks the block points of the two vehicles that meet facing each other, adding the vehicle's blocks to touched.
int32_t Vehicle_util_825EEA98(Entity* vehicle, Entity* other, const uint32_t* position, const Vec4* rotation,
                              Array** touched); // 0x825EEA98

// The vehicle's blueprint; without out it replaces g_keptSaveRecord.
void Vehicle_BuildSaveRecord(Entity* vehicle, VehicleBlueprint** out); // 0x825F90B8
void UsesStr_player(Entity* vehicle, VehicleBlueprint* out);          // 0x825F8BD8, fills it
extern VehicleBlueprint* g_keptSaveRecord;

// Respawns the vehicle from its blueprint turned by its part of kind 2's block, giving the new one.
Entity* entityMindPlayer_util_8254BED8(GameWorld* world, Entity* vehicle);             // 0x8254BED8
Entity* entityMindPlayer_util_helper_8254C278(GameWorld* world, Entity* vehicle,
                                              Entity_C40* part);                              // 0x8254C278
// Whether the shape at the position overlaps nothing but skip and, for flag 8201, the player's vehicles.
bool World_TestShapeNoPenetration(void* physics, const void* shape, void* skip, Profile* player, const Vec4& position,
                                  const Vec4& rotation); // 0x8254F9E8
// Finds room for the blueprint or the vehicle at the position turned by the yaw: 1 when found by the search, 2 or 3
// from the level's shapes, else 0.
int32_t Common_util_8254ED80(GameWorld* world, const AssetId* blueprint, Entity* ignore, Entity* vehicle,
                             float yaw, int32_t search, Entity* avatar, Vec4* outPosition, Vec4 position,
                             Vec4* outRotation); // 0x8254ED80
// Steps the shape from start by step up to count times; at the first free place in sight of the eye, keeps it in
// outPosition when nearer start than what found holds.
int32_t Common_util_helper_8254F840(GameWorld* world, void* physics, const void* shape, void* skip,
                                    Profile* player, int32_t count, int32_t* found, Vec4* outPosition, Entity* ignore,
                                    Entity* vehicle, const Vec4& eye, const Vec4& start, const Vec4& rotation,
                                    const Vec4& step); // 0x8254F840
