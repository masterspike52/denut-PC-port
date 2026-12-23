#pragma once

#include <cstdint>

#include "core/math.h"

struct VehicleBlock;
struct VehicleBlockGrid;

// A packed grid position: x in the top 11 bits, y in the next 10 and z in the low 11, each signed.
inline int32_t PackedGridPos_X(uint32_t packed)
{
    return static_cast<int32_t>(packed) >> 21;
}
inline int32_t PackedGridPos_Y(uint32_t packed)
{
    return static_cast<int32_t>(packed << 11) >> 22;
}
inline int32_t PackedGridPos_Z(uint32_t packed)
{
    return static_cast<int32_t>(packed << 21) >> 21;
}
inline uint32_t PackedGridPos_Make(int32_t x, int32_t y, int32_t z)
{
    return (static_cast<uint32_t>(x) << 21) | ((static_cast<uint32_t>(y) & 0x3FF) << 11) |
           (static_cast<uint32_t>(z) & 0x7FF);
}
// The inlined sum and difference, each field wrapping on its own.
inline uint32_t PackedGridPos_Add(uint32_t a, uint32_t b)
{
    return PackedGridPos_Make(PackedGridPos_X(a) + PackedGridPos_X(b), PackedGridPos_Y(a) + PackedGridPos_Y(b),
                              PackedGridPos_Z(a) + PackedGridPos_Z(b));
}
inline uint32_t PackedGridPos_Sub(uint32_t a, uint32_t b)
{
    return PackedGridPos_Make(PackedGridPos_X(a) - PackedGridPos_X(b), PackedGridPos_Y(a) - PackedGridPos_Y(b),
                              PackedGridPos_Z(a) - PackedGridPos_Z(b));
}

extern const Vec4 kBlockTurns[24];             // quaternions, by a block's turn
extern const Vec4 kBlockTurnZAxes[24];         // the z axis each one turns to
extern const Vec4 kBlockTurnYAxes[24];         // the y axis each one turns to
extern const Vec4 kBlockTurnNegativeXAxes[24]; // and the x axis, negated
extern const Vec4 kInverseTurnZAxes[24];
extern const Vec4 kInverseTurnNegativeXAxes[24];

Vec4 Common_util_82366DC0(const uint32_t* packed);                    // 0x82366DC0, its fields as floats, w 0
void PackedGridPos_SetFromFloats(uint32_t* out, const Vec4& position); // 0x82366E38, each rounded half away from 0
// Adds the vector, rounded to the nearest cell, or takes it away.
void PackedGridPos_AddVector(uint32_t* packed, const Vec4* offset, int32_t subtract); // 0x82367260
void PackedGridPos_Max(uint32_t* out, const uint32_t* a, const uint32_t* b); // 0x82366F10, per field
void PackedGridPos_Min(uint32_t* out, const uint32_t* a, const uint32_t* b); // 0x82366F98, per field
void vehicleBlock_util_82367368(uint32_t* out, const Vec4* rotation, const uint32_t* packed); // 0x82367368
int32_t entityStateDriveVehicle_util_82367D30(const Vec4& rotation); // 0x82367D30, the nearest kBlockTurns entry

// Calls the visitor with each cell the block fills, turned and moved to the position, until one gives 0.
using BlockCellVisitor = int32_t (*)(const uint32_t* cell, void* context);
int32_t vehicleBlock_util_8260E780(const VehicleBlock* block, uint32_t position, BlockCellVisitor visitor,
                                   void* context, const Vec4& rotation); // 0x8260E780
int32_t VehicleBlockGrid_VisitSetCell(const uint32_t* cell, void* context); // 0x825EC308
void VehicleBlockGrid_Resize(VehicleBlockGrid* grid, uint32_t size);       // 0x825EBC60
void VehicleBlockGrid_ShiftBlocksAndRebuild(VehicleBlockGrid* grid, const uint32_t* delta); // 0x825EC1A8
// Moves the blocks so their lowest corner is the origin; gives the move and whether there was one.
bool VehicleBlockGrid_NormalizeOrigin(VehicleBlockGrid* grid, uint32_t* out); // 0x825EB928
struct Array;
uint32_t VehicleNetObj_util_helper(const Array* blocks); // 0x8254DCE0, the blocks' packed size
void VehicleNetObj_util_8260E4A0(const VehicleBlock* block, uint32_t* min, uint32_t* max,
                                 bool local);           // 0x8260E4A0
void VehicleBlockGrid_UpdateBounds(VehicleBlockGrid* grid); // 0x825EBD48
int32_t Math_RoundToInt(float value);                       // 0x82366A68, halves away from 0
int32_t VehicleBlockGrid_GetSize(VehicleBlockGrid* grid, int32_t axis); // 0x825EB6B0, updating the bounds if stale
bool VehicleBlockGrid_IsPosInBounds(VehicleBlockGrid* grid, const uint32_t* packed); // 0x825EB408
VehicleBlock* VehicleBlockGrid_GetCell(VehicleBlockGrid* grid, const uint32_t* packed); // 0x825EB168
void VehicleBlockGrid_GetSizePacked(VehicleBlockGrid* grid, uint32_t* out); // 0x825EB700
void VehicleBlockGrid_UpdateWeightedCentroid(VehicleBlockGrid* grid);      // 0x825EBE38
void VehicleBlockGrid_GridPosToCentroidSpace(VehicleBlockGrid* grid, const uint32_t* packed,
                                             Vec4* out); // 0x825EB108
// The grid's box about its centre, from a cell's near corner; without blocks it's half a cell each way.
void VehicleBlockGrid_GetLocalBounds(VehicleBlockGrid* grid, Vec4* min, Vec4* max); // 0x825EB7D0
Vec4 entityMindPlayer_util_82367020(const uint32_t* a, const uint32_t* b); // 0x82367020, a less b as floats, w 0
Vec4 vehicleBlock_util_82367190(const uint32_t* a, const uint32_t* b);     // 0x82367190, a plus b as floats, w 0

struct Entity;
// How far the vehicle's blocks reach below its origin, turned by the rotation or its own snapped to a block turn.
float Vehicle_util_8254B478(Entity* vehicle, const Vec4* rotation); // 0x8254B478
// Places a spawned vehicle at the position; raise adds Vehicle_util_8254B478's value to y, centre offsets by its
// blocks.
void Common_util_8254E9B0(Entity* vehicle, Vec4 position, uint8_t raise, uint8_t centre); // 0x8254E9B0
// Whether the two vehicles' grids hold the same blocks in the same cells, either turned or mirrored.
bool EntityAvatarCPUGamePlayCreatorLocator_util(Entity* vehicle, Entity* shape); // 0x8254C590
bool EntityAvatarCPUGamePlayCreatorLocator_util_helper(VehicleBlockGrid* grid, VehicleBlockGrid* other,
                                                       int32_t orientation, int32_t axis, const Vec4& size,
                                                       const Vec4& otherSize); // 0x8254C798
