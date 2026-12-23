#include "game/vehicle_block_grid.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/level_shapes.h"

namespace
{
constexpr float kHalf = 0x1.6A09EEp-1f; // the Xbox's 0x3F3504F7, a hair over sqrt(0.5)

int32_t RoundAway(float value)
{
    return static_cast<int32_t>(value >= 0.0f ? value + 0.5f : value - 0.5f);
}
} // namespace

const Vec4 kBlockTurns[24] = { // 0x82DA1730
    {0.0f, 0.0f, 0.0f, 1.0f},       {0.0f, 0.0f, kHalf, -kHalf},    {0.0f, 0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, kHalf, kHalf},     {0.0f, 1.0f, 0.0f, 0.0f},       {kHalf, kHalf, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f},       {kHalf, -kHalf, 0.0f, 0.0f},    {0.0f, kHalf, 0.0f, kHalf},
    {0.5f, 0.5f, 0.5f, 0.5f},       {kHalf, 0.0f, kHalf, 0.0f},     {0.5f, -0.5f, 0.5f, -0.5f},
    {0.0f, kHalf, 0.0f, -kHalf},    {0.5f, -0.5f, -0.5f, 0.5f},     {kHalf, 0.0f, -kHalf, 0.0f},
    {0.5f, 0.5f, -0.5f, -0.5f},     {-0.5f, -0.5f, -0.5f, 0.5f},    {0.0f, -kHalf, -kHalf, 0.0f},
    {0.5f, -0.5f, -0.5f, -0.5f},    {kHalf, 0.0f, 0.0f, -kHalf},    {-0.5f, -0.5f, 0.5f, -0.5f},
    {kHalf, 0.0f, 0.0f, kHalf},     {0.5f, -0.5f, 0.5f, 0.5f},      {0.0f, -kHalf, kHalf, 0.0f},
};

const Vec4 kBlockTurnZAxes[24] = { // 0x82DA18B0
    {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},
    {-1.0f, 0.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},
    {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f},
};

const Vec4 kBlockTurnYAxes[24] = { // 0x82DA1A30
    {0.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
};

const Vec4 kBlockTurnNegativeXAxes[24] = { // 0x82DA1BB0
    {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 1.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f},
};

const Vec4 kInverseTurnZAxes[24] = { // 0x82DA1D30
    {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f},
    {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f},
};

const Vec4 kInverseTurnNegativeXAxes[24] = { // 0x82DA2030
    {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},
    {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},
    {0.0f, -1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},
};

// 0x82366DC0
Vec4 Common_util_82366DC0(const uint32_t* packed)
{
    return Vec4{static_cast<float>(PackedGridPos_X(*packed)), static_cast<float>(PackedGridPos_Y(*packed)),
                static_cast<float>(PackedGridPos_Z(*packed)), 0.0f};
}

// 0x82366E38
void PackedGridPos_SetFromFloats(uint32_t* out, const Vec4& position)
{
    *out = PackedGridPos_Make(RoundAway(position.x), RoundAway(position.y), RoundAway(position.z));
}

// 0x82366F10
void PackedGridPos_Max(uint32_t* out, const uint32_t* a, const uint32_t* b)
{
    const uint32_t first = *a;
    const uint32_t second = *b;
    *out = PackedGridPos_Make(std::max(PackedGridPos_X(first), PackedGridPos_X(second)),
                              std::max(PackedGridPos_Y(first), PackedGridPos_Y(second)),
                              std::max(PackedGridPos_Z(first), PackedGridPos_Z(second)));
}

// 0x82366F98
void PackedGridPos_Min(uint32_t* out, const uint32_t* a, const uint32_t* b)
{
    const uint32_t first = *a;
    const uint32_t second = *b;
    *out = PackedGridPos_Make(std::min(PackedGridPos_X(first), PackedGridPos_X(second)),
                              std::min(PackedGridPos_Y(first), PackedGridPos_Y(second)),
                              std::min(PackedGridPos_Z(first), PackedGridPos_Z(second)));
}

// 0x82367260. Halves round to even here, unlike PackedGridPos_SetFromFloats.
void PackedGridPos_AddVector(uint32_t* packed, const Vec4* offset, int32_t subtract)
{
    const uint32_t cell = PackedGridPos_Make(static_cast<int32_t>(std::nearbyint(offset->x)),
                                             static_cast<int32_t>(std::nearbyint(offset->y)),
                                             static_cast<int32_t>(std::nearbyint(offset->z)));
    *packed = subtract ? PackedGridPos_Sub(*packed, cell) : PackedGridPos_Add(*packed, cell);
}

// 0x82367368. The position turned by the quaternion.
void vehicleBlock_util_82367368(uint32_t* out, const Vec4* rotation, const uint32_t* packed)
{
    PackedGridPos_SetFromFloats(out, Quat_Rotate(*rotation, Common_util_82366DC0(packed)));
}

// 0x82367D30. The entry whose turned z and y axes are closest to the rotation's; -1 when none comes out above 0.
int32_t entityStateDriveVehicle_util_82367D30(const Vec4& rotation)
{
    constexpr float kFloor = 1.1754944e-38f; // FLT_MIN
    const Vec4 z = Quat_Rotate(rotation, Vec4{0.0f, 0.0f, 1.0f, 0.0f});
    const Vec4 y = Quat_Rotate(rotation, Vec4{0.0f, 1.0f, 0.0f, 0.0f});
    int32_t best = -1;
    float bestScore = kFloor;
    for (int32_t i = 0; i < 24; ++i)
    {
        const Vec4& zi = kBlockTurnZAxes[i];
        const Vec4& yi = kBlockTurnYAxes[i];
        const float score = (y.x * yi.x + y.y * yi.y + y.z * yi.z) + (z.x * zi.x + z.y * zi.y + z.z * zi.z);
        if (score > bestScore)
        {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

// 0x8260E780
int32_t vehicleBlock_util_8260E780(const VehicleBlock* block, uint32_t position, BlockCellVisitor visitor,
                                   void* context, const Vec4& rotation)
{
    int32_t result = 1;
    for (const uint32_t* it = block->cells; it < block->cellsEnd && result; ++it)
    {
        uint32_t cell;
        vehicleBlock_util_82367368(&cell, &rotation, it);
        cell = PackedGridPos_Add(cell, position);
        result &= visitor(&cell, context);
    }
    return result;
}

namespace
{
// VehicleBlockGrid_VisitSetCell's context: the grid and the block to put in the cells.
struct SetCellContext
{
    VehicleBlockGrid* grid;
    VehicleBlock* block;
};
} // namespace

// 0x825EC308
int32_t VehicleBlockGrid_VisitSetCell(const uint32_t* cell, void* context)
{
    const auto* const set = static_cast<const SetCellContext*>(context);
    VehicleBlockGrid* const grid = set->grid;
    grid->cells[PackedGridPos_Z(grid->size) * PackedGridPos_X(*cell) + PackedGridPos_Y(*cell) * grid->layerSize +
                PackedGridPos_Z(*cell)] = set->block;
    return 1;
}

// 0x825EBC60. Remakes the cells at the new size, then puts each of the vehicle's blocks back in them.
void VehicleBlockGrid_Resize(VehicleBlockGrid* grid, uint32_t size)
{
    if (grid->size == size)
        return;
    const int32_t x = PackedGridPos_X(size);
    const int32_t z = PackedGridPos_Z(size);
    auto* const cells = static_cast<VehicleBlock**>(
        Mem_AllocZeroed(static_cast<uint32_t>(sizeof(VehicleBlock*) * PackedGridPos_Y(size) * z * x)));
    if (grid->cells)
        Mem_Free(grid->cells);
    grid->cells = cells;
    grid->size = size;
    grid->layerSize = z * x;
    Entity* const vehicle = grid->vehicle;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        SetCellContext context{grid, entry->block};
        vehicleBlock_util_8260E780(entry->block, entry->block->cell, VehicleBlockGrid_VisitSetCell, &context,
                                   kBlockTurns[entry->block->turn]);
    }
}

// 0x825EC1A8. Moves each of the vehicle's blocks by the delta and puts them in the emptied cells; the sizes go stale.
void VehicleBlockGrid_ShiftBlocksAndRebuild(VehicleBlockGrid* grid, const uint32_t* delta)
{
    if (grid->cells)
        std::memset(grid->cells, 0, sizeof(VehicleBlock*) * PackedGridPos_Y(grid->size) * grid->layerSize);
    grid->sizesAreStale = 1;
    Entity* const vehicle = grid->vehicle;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        VehicleBlock* const block = entry->block;
        block->cell = PackedGridPos_Add(block->cell, *delta);
        SetCellContext context{grid, block};
        vehicleBlock_util_8260E780(block, block->cell, VehicleBlockGrid_VisitSetCell, &context,
                                   kBlockTurns[block->turn]);
    }
}

// 0x825EB928. Shifts the blocks so the lowest corner of their boxes is the origin, then resizes the cells to fit.
bool VehicleBlockGrid_NormalizeOrigin(VehicleBlockGrid* grid, uint32_t* out)
{
    uint32_t lowest = 0;
    bool first = true;
    Entity* const vehicle = grid->vehicle;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        uint32_t min;
        uint32_t max;
        VehicleNetObj_util_8260E4A0(entry->block, &min, &max, false);
        if (first)
        {
            first = false;
            PackedGridPos_Min(&lowest, &min, &max);
            continue;
        }
        uint32_t corner;
        PackedGridPos_Min(&corner, &min, &max);
        PackedGridPos_Min(&lowest, &lowest, &corner);
    }
    const uint32_t delta = PackedGridPos_Sub(0, lowest);
    const bool moved = delta != 0;
    if (moved)
    {
        VehicleBlockGrid_ShiftBlocksAndRebuild(grid, &delta);
        uint32_t size;
        VehicleBlockGrid_GetSizePacked(grid, &size);
        VehicleBlockGrid_Resize(grid, size);
    }
    if (out)
        *out = delta;
    return moved;
}

// 0x8254DCE0. The packed size of the blocks' boxes together, counting the origin; 1 by 1 by 1 without blocks.
uint32_t VehicleNetObj_util_helper(const Array* blocks)
{
    if (blocks->begin == blocks->end)
        return PackedGridPos_Make(1, 1, 1);
    uint32_t lowest = 0;
    uint32_t highest = 0;
    for (const uint8_t* it = blocks->begin; it < blocks->end; it += blocks->elementSize)
    {
        uint32_t min;
        uint32_t max;
        VehicleNetObj_util_8260E4A0(*reinterpret_cast<VehicleBlock* const*>(it), &min, &max, false);
        PackedGridPos_Min(&lowest, &lowest, &min);
        PackedGridPos_Min(&lowest, &lowest, &max);
        PackedGridPos_Max(&highest, &highest, &min);
        PackedGridPos_Max(&highest, &highest, &max);
    }
    return PackedGridPos_Add(PackedGridPos_Sub(highest, lowest), PackedGridPos_Make(1, 1, 1));
}

// 0x8260E4A0. The block's box: as it's stored when local, else turned by its turn and moved to its cell.
void VehicleNetObj_util_8260E4A0(const VehicleBlock* block, uint32_t* min, uint32_t* max, bool local)
{
    if (local)
    {
        *min = block->boxMin;
        *max = block->boxMax;
        return;
    }
    const uint32_t position = block->cell;
    const Vec4 rotation = kBlockTurns[block->turn];
    vehicleBlock_util_82367368(min, &rotation, &block->boxMin);
    vehicleBlock_util_82367368(max, &rotation, &block->boxMax);
    *max = PackedGridPos_Add(*max, position);
    *min = PackedGridPos_Add(*min, position);
}

// 0x825EBD48. The grid's sizes from the largest corner of its vehicle's blocks, and their and their cells' count.
void VehicleBlockGrid_UpdateBounds(VehicleBlockGrid* grid)
{
    uint32_t extent = 0;
    uint32_t blocks = 0;
    int32_t total = 0;
    Entity* const vehicle = grid->vehicle;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        uint32_t min;
        uint32_t max;
        VehicleNetObj_util_8260E4A0(entry->block, &min, &max, false);
        PackedGridPos_Max(&extent, &extent, &min);
        PackedGridPos_Max(&extent, &extent, &max);
        total += entry->block->cellList.count;
        ++blocks;
    }
    grid->filledCellCount = total;
    grid->sizesAreStale = 0;
    grid->blockCount = blocks;
    grid->sizeX = PackedGridPos_X(extent) + 1;
    grid->sizeY = PackedGridPos_Y(extent) + 1;
    grid->sizeZ = PackedGridPos_Z(extent) + 1;
    grid->cellCount = grid->sizeX * grid->sizeY * grid->sizeZ;
}

// 0x82366A68
int32_t Math_RoundToInt(float value)
{
    int32_t result = static_cast<int32_t>(value);
    const float fraction = value - static_cast<float>(result);
    if (value < 0.0f)
    {
        if (fraction <= -0.5f)
            --result;
    }
    else if (fraction >= 0.5f)
    {
        ++result;
    }
    return result;
}

// 0x825EB6B0. The cells along x, y or z.
int32_t VehicleBlockGrid_GetSize(VehicleBlockGrid* grid, int32_t axis)
{
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    const int32_t sizes[3] = {grid->sizeX, grid->sizeY, grid->sizeZ};
    return sizes[axis];
}

// 0x825EB408
bool VehicleBlockGrid_IsPosInBounds(VehicleBlockGrid* grid, const uint32_t* packed)
{
    const int32_t x = VehicleBlockGrid_GetSize(grid, 0);
    if (PackedGridPos_X(*packed) < 0 || PackedGridPos_X(*packed) >= x)
        return false;
    const int32_t y = VehicleBlockGrid_GetSize(grid, 1);
    if (PackedGridPos_Y(*packed) < 0 || PackedGridPos_Y(*packed) >= y)
        return false;
    const int32_t z = VehicleBlockGrid_GetSize(grid, 2);
    return PackedGridPos_Z(*packed) >= 0 && PackedGridPos_Z(*packed) < z;
}

// 0x825EB168. The block in the cell, or null for an empty one or one outside the grid.
VehicleBlock* VehicleBlockGrid_GetCell(VehicleBlockGrid* grid, const uint32_t* packed)
{
    if (!VehicleBlockGrid_IsPosInBounds(grid, packed))
        return nullptr;
    return grid->cells[PackedGridPos_Z(grid->size) * PackedGridPos_X(*packed) +
                       PackedGridPos_Y(*packed) * grid->layerSize + PackedGridPos_Z(*packed)];
}

// 0x825EB700. The cells along x, y and z, packed.
void VehicleBlockGrid_GetSizePacked(VehicleBlockGrid* grid, uint32_t* out)
{
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    *out = PackedGridPos_Make(grid->sizeX, grid->sizeY, grid->sizeZ);
}

// 0x825EBE38. The blocks' centres, each turned by its turn and moved to its cell, averaged by their mass.
void VehicleBlockGrid_UpdateWeightedCentroid(VehicleBlockGrid* grid)
{
    Entity* const vehicle = grid->vehicle;
    grid->centre = Vec4{};
    grid->mass = 0.0f;
    grid->weightedSum = Vec4{};
    for (const Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        const VehicleBlock* const block = entry->block;
        const float weight = block->massProperties.mass;
        grid->mass += weight;
        const Vec4& mass = block->massProperties.centerOfMass;
        const Vec4 centre = Quat_Rotate(kBlockTurns[block->turn], Vec4{mass.x, mass.y, mass.z, 0.0f});
        const Vec4 cell = Common_util_82366DC0(&block->cell);
        Vec4& sum = grid->weightedSum;
        sum = Vec4{(cell.x + centre.x) * weight + sum.x, (cell.y + centre.y) * weight + sum.y,
                   (cell.z + centre.z) * weight + sum.z, (cell.w + centre.w) * weight + sum.w};
    }
    if (!(grid->mass <= 0.0f))
    {
        const float scale = 1.0f / grid->mass;
        const Vec4& sum = grid->weightedSum;
        grid->centre = Vec4{sum.x * scale, sum.y * scale, sum.z * scale, sum.w * scale};
    }
    grid->centreIsStale = 0;
}

// 0x825EB108. The cell as floats, less the blocks' weighted centre.
void VehicleBlockGrid_GridPosToCentroidSpace(VehicleBlockGrid* grid, const uint32_t* packed, Vec4* out)
{
    const Vec4 cell = Common_util_82366DC0(packed);
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    const Vec4& centre = grid->centre;
    *out = Vec4{cell.x - centre.x, cell.y - centre.y, cell.z - centre.z, cell.w - centre.w};
}

// 0x825EB7D0. The Xbox leaves min's w unset when the grid has blocks.
void VehicleBlockGrid_GetLocalBounds(VehicleBlockGrid* grid, Vec4* min, Vec4* max)
{
    constexpr float kHalfCell = 0.5f; // flt_82000B88; kVehicleCameraFixedSettings's 0x5C is its negative
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    if (!grid->blockCount)
    {
        *min = Vec4{-kHalfCell, -kHalfCell, -kHalfCell, -kHalfCell};
        *max = Vec4{kHalfCell, kHalfCell, kHalfCell, kHalfCell};
        return;
    }
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    const float x = -grid->centre.x - kHalfCell;
    const float y = -grid->centre.y - kHalfCell;
    const float z = -grid->centre.z - kHalfCell;
    *min = Vec4{x, y, z, 0.0f};
    max->x = static_cast<float>(static_cast<uint32_t>(VehicleBlockGrid_GetSize(grid, 0))) + x;
    max->y = static_cast<float>(static_cast<uint32_t>(VehicleBlockGrid_GetSize(grid, 1))) + y;
    max->z = static_cast<float>(static_cast<uint32_t>(VehicleBlockGrid_GetSize(grid, 2))) + z;
}

// 0x82367020
Vec4 entityMindPlayer_util_82367020(const uint32_t* a, const uint32_t* b)
{
    return Vec4{static_cast<float>(PackedGridPos_X(*a) - PackedGridPos_X(*b)),
                static_cast<float>(PackedGridPos_Y(*a) - PackedGridPos_Y(*b)),
                static_cast<float>(PackedGridPos_Z(*a) - PackedGridPos_Z(*b)), 0.0f};
}

// 0x82367190
Vec4 vehicleBlock_util_82367190(const uint32_t* a, const uint32_t* b)
{
    return Vec4{static_cast<float>(PackedGridPos_X(*a) + PackedGridPos_X(*b)),
                static_cast<float>(PackedGridPos_Y(*a) + PackedGridPos_Y(*b)),
                static_cast<float>(PackedGridPos_Z(*a) + PackedGridPos_Z(*b)), 0.0f};
}

// 0x8254B478. Minus the lowest y of the grid's box corners, turned; 0 without blocks or with noEditBlockCount set.
float Vehicle_util_8254B478(Entity* vehicle, const Vec4* rotation)
{
    Vec4 turn = rotation ? *rotation : vehicle->rotation;
    if (vehicle->noEditBlockCount)
        return 0.0f;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    if (!grid->blockCount)
        return 0.0f;
    turn = kBlockTurns[entityStateDriveVehicle_util_82367D30(turn)];
    Vec4 min;
    Vec4 max;
    VehicleBlockGrid_GetLocalBounds(grid, &min, &max);
    const Vec4 corners[8] = {
        min,
        {max.x, min.y, min.z, 0.0f},
        {min.x, min.y, max.z, 0.0f},
        {max.x, min.y, max.z, 0.0f},
        {min.x, max.y, min.z, 0.0f},
        {max.x, max.y, min.z, 0.0f},
        {min.x, max.y, max.z, 0.0f},
        max,
    };
    float lowest = 0.0f;
    for (int i = 0; i < 8; ++i)
    {
        const float y = Quat_Rotate(turn, corners[i]).y;
        if (i == 0 || !(y >= lowest))
            lowest = y;
    }
    return -lowest;
}

// 0x8254E9B0. Centring moves it by its grid's weighted centre less the middle cell, at y 0, turned by its yaw.
void Common_util_8254E9B0(Entity* vehicle, Vec4 position, uint8_t raise, uint8_t centre)
{
    constexpr uint32_t kOneCell = 0x00200801; // unk_82105F0C: 1 along x, y and z
    constexpr float kHalfScale = 0.5f;       // flt_82000B88
    if (!raise && !centre)
        return;
    if (raise)
        position.y += Vehicle_util_8254B478(vehicle, nullptr);
    if (centre)
    {
        VehicleBlockGrid* const grid = &vehicle->blockGrid;
        uint32_t size;
        VehicleBlockGrid_GetSizePacked(grid, &size);
        const Vec4 cells = entityMindPlayer_util_82367020(&size, &kOneCell);
        const Vec4 middle{cells.x * kHalfScale, cells.y * kHalfScale, cells.z * kHalfScale, cells.w * kHalfScale};
        if (grid->centreIsStale)
            VehicleBlockGrid_UpdateWeightedCentroid(grid);
        const Vec4 offset{grid->centre.x - middle.x, 0.0f, grid->centre.z - middle.z, grid->centre.w - middle.w};
        float angles[3];
        Common_util_82217FD0(vehicle, angles);
        float sine;
        float cosine;
        Math_SinCos(angles[1] * kHalfScale, &sine, &cosine);
        const Vec4 turned = Quat_Rotate(Vec4{0.0f, sine, 0.0f, cosine}, offset);
        position = Vec4{position.x + turned.x, position.y + turned.y, position.z + turned.z, position.w + turned.w};
    }
    Common_util_821D23E0(vehicle, &position, nullptr, 0, 0);
}

namespace
{
// Per orientation, the sign each axis is mirrored by, and whether it then counts back from the far side.
const float kGridMirrorSigns[8][3] = {{1.0f, 1.0f, 1.0f},   {-1.0f, 1.0f, 1.0f},   {-1.0f, 1.0f, -1.0f}, // 0x82100190
                                  {1.0f, 1.0f, -1.0f},  {1.0f, -1.0f, 1.0f},   {-1.0f, -1.0f, 1.0f},
                                  {-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f}};
const Vec4 kGridMirrorFarSides[8] = {{0.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f, 0.0f}, // 0x821001F0
                              {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 0.0f, 0.0f},
                              {1.0f, 1.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 1.0f, 0.0f}};

Vec4 GridSizes(VehicleBlockGrid* grid)
{
    const auto z = static_cast<float>(VehicleBlockGrid_GetSize(grid, 2));
    const auto y = static_cast<float>(VehicleBlockGrid_GetSize(grid, 1));
    const auto x = static_cast<float>(VehicleBlockGrid_GetSize(grid, 0));
    return Vec4{x, y, z, 0.0f};
}
} // namespace

// 0x8254C798. Whether each cell of the grid holds a block with the same asset as the other's cell it lands on,
// its axes rotated by the axis and mirrored by the orientation, and an empty cell lands on an empty one.
bool EntityAvatarCPUGamePlayCreatorLocator_util_helper(VehicleBlockGrid* grid, VehicleBlockGrid* other,
                                                       int32_t orientation, int32_t axis, const Vec4& size,
                                                       const Vec4& otherSize)
{
    const Vec4& far = kGridMirrorFarSides[orientation];
    const float offset[3] = {(otherSize.x - 1.0f) * far.x, (otherSize.y - 1.0f) * far.y,
                             (otherSize.z - 1.0f) * far.z};
    const float* const sign = kGridMirrorSigns[orientation];
    for (int32_t x = 0; static_cast<float>(x) < size.x; ++x)
    {
        for (int32_t y = 0; static_cast<float>(y) < size.y; ++y)
        {
            for (int32_t z = 0; static_cast<float>(z) < size.z; ++z)
            {
                const float p[3] = {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)};
                const uint32_t cell = PackedGridPos_Make(Math_RoundToInt(p[0]), Math_RoundToInt(p[1]),
                                                         Math_RoundToInt(p[2]));
                const uint32_t landed =
                    PackedGridPos_Make(static_cast<int32_t>(sign[0] * p[axis] + offset[0]),
                                       static_cast<int32_t>(p[(axis + 1) % 3] * sign[1] + offset[1]),
                                       static_cast<int32_t>(p[(axis + 2) % 3] * sign[2] + offset[2]));
                const VehicleBlock* const mine = VehicleBlockGrid_GetCell(grid, &cell);
                const VehicleBlock* const theirs = VehicleBlockGrid_GetCell(other, &landed);
                if (mine ? !theirs || !Movie_SameAsset(&mine->asset, &theirs->asset) : theirs != nullptr)
                    return false;
            }
        }
    }
    return true;
}

// 0x8254C590
bool EntityAvatarCPUGamePlayCreatorLocator_util(Entity* vehicle, Entity* shape)
{
    VehicleBlockGrid* const grid = &shape->blockGrid;
    VehicleBlockGrid* const other = &vehicle->blockGrid;
    const Vec4 size = GridSizes(grid);
    const Vec4 otherSize = GridSizes(other);
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    if (other->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(other);
    if (grid->blockCount != other->blockCount)
        return false;
    for (int32_t orientation = 0; orientation < 8; ++orientation)
    {
        for (int32_t axis = 0; axis < 3; ++axis)
        {
            if (EntityAvatarCPUGamePlayCreatorLocator_util_helper(grid, other, orientation, axis, size, otherSize))
                return true;
        }
    }
    return false;
}
