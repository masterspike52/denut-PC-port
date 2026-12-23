#include "game/vehicle_join.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/vector_constants.h"
#include "game/actor_body_physics.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/entity.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_placement.h"
#include "game/world_query.h"
#include "game/worlds.h"

const Vec4 kTurnUpAxes[24] = { // 0x82DA1EB0
    {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f},  {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 1.0f, 0.0f, 0.0f},  {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f},
    {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},
    {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
};

namespace
{
constexpr uint32_t kBlockLeavesCellFree = 0x40; // in a block's flags
constexpr uint32_t kPlaceFits = 1;
constexpr uint32_t kPlaceInSight = 2;
constexpr uint32_t kSightMask = 12;
constexpr float kPointReach = 0.9f;
constexpr float kDamageCover = 0.75f; // the square of how near a line another block covers the ones behind it
constexpr float kEditorLift = 1.7f;

const Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation

// A block within a damage area, 80 bytes on the Xbox.
struct DamagedBlock
{
    VehicleBlock* block; // 0x00
    float distanceSq;    // 0x04, its squared distance
    Vec4 offset;         // 0x10, where it is from the centre
    Vec4 cell;           // 0x20, its cell in the vehicle's space
    Vec4 direction;      // 0x30, the way to it
    int32_t isNewHit;    // 0x40, set unless an earlier area hit it
};

Vec4 Conjugate(const Vec4& q)
{
    return Vec4{-q.x, -q.y, -q.z, q.w};
}

// A query that skips the two vehicles.
WorldQuery* BeginQuery(GameWorld* world, Entity* a, Entity* b)
{
    WorldQuery* const query = Common_util_8223A330(world->queries);
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = a;
    *static_cast<Entity**>(InlineArray_Push(&query->ignored)) = b;
    return query;
}

void EndQuery(WorldQuery* query)
{
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
}

bool Near3(const Vec4& a, const Vec4& b, float tolerance)
{
    return std::fabs(a.x - b.x) <= tolerance && std::fabs(a.y - b.y) <= tolerance &&
           std::fabs(a.z - b.z) <= tolerance;
}

bool Near4(const Vec4& a, const Vec4& b, float tolerance)
{
    return Near3(a, b, tolerance) && std::fabs(a.w - b.w) <= tolerance;
}

bool IsIn(const InlineArray& blocks, const VehicleBlock* block)
{
    VehicleBlock** const end = InlineArray_End<VehicleBlock*>(blocks);
    return std::find(InlineArray_Begin<VehicleBlock*>(blocks), end, block) != end;
}

// Whether a nearer block stands between the centre and this one.
bool IsCovered(const DamagedBlock* first, const DamagedBlock* block, const Vec4& centre)
{
    for (const DamagedBlock* other = first; other < block; ++other)
    {
        const Vec4 to = BlockMath::Sub(other->cell, centre);
        const float along = BlockMath::Dot3(to, block->direction);
        const float lengthSq = BlockMath::Dot3(to, to);
        if ((along >= 0.0f || lengthSq <= kDamageCover) && lengthSq - along * along <= kDamageCover)
            return true;
    }
    return false;
}
} // namespace

// 0x823670E0
Vec4 Vehicle_util_823670E0(const uint32_t* packed, const Vec4& offset)
{
    return Vec4{static_cast<float>(PackedGridPos_X(*packed)) + offset.x,
                static_cast<float>(PackedGridPos_Y(*packed)) + offset.y,
                static_cast<float>(PackedGridPos_Z(*packed)) + offset.z, 0.0f};
}

// 0x82615F60
void Vehicle_shared_82615F60(const Entity* vehicle, const Vec4* local, Vec4* out)
{
    *out = BlockMath::Add(Quat_Rotate(vehicle->rotation, *local), vehicle->position);
}

// 0x82616210
void Vehicle_GetClass_callback_helper_82616210(const VehicleBlock* block, const VehicleBlockPoint* point,
                                               uint32_t* out)
{
    const Vec4& turn = kBlockTurns[block->turn];
    const Vec4 position = Vehicle_util_823670E0(&block->cell, Quat_Rotate(turn, point->localPosition));
    PackedGridPos_SetFromFloats(out, BlockMath::MulAdd(Quat_Rotate(turn, point->localFacing), kPointReach, position));
}

// 0x825EEF70
void Vehicle_GetClass_callback_helper_825EEF70(Entity* vehicle, const Entity* target, int32_t onlyFree,
                                               VehicleBlockPoint** point, VehicleBlock** block)
{
    *point = nullptr;
    *block = nullptr;
    float nearest = FLT_MAX;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        VehicleBlock* const candidate = entry->block;
        for (VehicleBlockPoint* at = candidate->points; at < candidate->pointsEnd; ++at)
        {
            uint32_t cell;
            Vehicle_GetClass_callback_helper_82616210(candidate, at, &cell);
            const VehicleBlock* const neighbour = VehicleBlockGrid_GetCell(&vehicle->blockGrid, &cell);
            if (onlyFree && neighbour && !(neighbour->flags & kBlockLeavesCellFree))
                continue;
            Vec4 position;
            Vehicle_shared_82615F60(vehicle, &at->position, &position);
            const Vec4 delta = BlockMath::Sub(position, target->position);
            const float distance = BlockMath::Dot3(delta, delta);
            if (distance < nearest)
            {
                nearest = distance;
                *point = at;
                *block = candidate;
            }
        }
    }
}

// 0x8260FEC8
VehicleBlock* Vehicle_shared_8260FEC8(const Entity* vehicle, const Vec4* position)
{
    VehicleBlock* found = nullptr;
    float nearest = FLT_MAX;
    for (const Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        const Vec4 delta = BlockMath::Sub(entry->block->transform.r[3], *position);
        const float distance = BlockMath::Dot3(delta, delta);
        if (distance < nearest)
        {
            nearest = distance;
            found = entry->block;
        }
    }
    return found;
}

// 0x825E81F0
int32_t Vehicle_GetClass_callback_helper_825E81F0(Entity* vehicle, Entity* carried, Profile* player,
                                                  uint32_t* position, Vec4* rotation)
{
    carried->editorSlots[Player_SlotFromController(player)].cannotPlace = 0;
    for (Entity_1498* entry = carried->blocks; entry < carried->blocksEnd; ++entry)
    {
        VehicleBlock* const block = entry->block;
        for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
        {
            if (point->joinedBlock || !point->isMatched)
                continue;
            for (Entity_1498* own = vehicle->blocks; own < vehicle->blocksEnd; ++own)
            {
                VehicleBlock* const ownBlock = own->block;
                if (ownBlock != point->matchedBlock)
                    continue;
                const VehicleBlockPoint* const ownPoint = &ownBlock->points[point->matchedPoint];
                if (ownPoint->joinedBlock)
                    continue;
                const int32_t flags = Vehicle_util_helper_825E8388(vehicle, carried, ownBlock, block, point, ownPoint,
                                                                   position, rotation, player, vehicle->world);
                if (flags & kPlaceFits)
                    return flags;
            }
        }
    }
    return 0;
}

// 0x825E8388
int32_t Vehicle_util_helper_825E8388(Entity* vehicle, Entity* other, VehicleBlock* block,
                                     VehicleBlock* otherBlock, const VehicleBlockPoint* otherPoint,
                                     const VehicleBlockPoint* point, uint32_t* outPosition, Vec4* outRotation,
                                     Profile* player, GameWorld* world)
{
    const Vec4& turn = kBlockTurns[block->turn];
    const Vec4& otherTurn = kBlockTurns[otherBlock->turn];
    const Vec4 meet = Vehicle_util_823670E0(&block->cell, Quat_Rotate(turn, point->localPosition));

    uint32_t position;
    PackedGridPos_SetFromFloats(&position, BlockMath::Sub(meet, Quat_Rotate(otherTurn, otherPoint->localPosition)));
    const Vec4 rotation = Quat_Multiply(Conjugate(otherTurn), kBlockTurns[otherPoint->matchedTurn]);
    uint32_t turned;
    vehicleBlock_util_82367368(&turned, &rotation, &otherBlock->cell);
    position = PackedGridPos_Sub(position, turned);

    uint32_t flags = kPlaceFits | kPlaceInSight;
    Vehicle_util_825ECBF8(vehicle, other, &position, &rotation, player, 0, 1, &flags, 0);
    Vehicle_util_helper_825E8808(vehicle, other, block, otherBlock, &position, &rotation, world, &flags);
    if (outPosition)
        *outPosition = position;
    if (outRotation)
        *outRotation = rotation;
    return static_cast<int32_t>(flags);
}

// 0x825E8808
void Vehicle_util_helper_825E8808(Entity* vehicle, Entity* other, VehicleBlock* block,
                                  VehicleBlock* otherBlock, const uint32_t* position, const Vec4* rotation,
                                  GameWorld* world, uint32_t* flags)
{
    uint16_t left = static_cast<uint16_t>(*flags);
    if ((left & kPlaceFits) && (left & kPlaceInSight))
    {
        Vec4 to = block->transform.r[3];
        Vec4 from;
        Vehicle_shared_825E8A68(vehicle, otherBlock, position, rotation, &from);
        WorldQuery* const query = BeginQuery(world, vehicle, other);
        if (Common_util_82241C30(query, &from, &to, kSightMask, 1, 1) == 1)
            left &= ~kPlaceInSight;
        if (left & kPlaceInSight)
            Vehicle_util_helper_825E8950(query, vehicle, other, position, rotation, &left);
        EndQuery(query);
    }
    *flags = left;
}

// 0x825E8950. Every join of the other vehicle's blocks has to be in sight.
void Vehicle_util_helper_825E8950(WorldQuery* query, Entity* vehicle, Entity* other, const uint32_t* position,
                                  const Vec4* rotation, uint16_t* flags)
{
    for (Entity_1498* entry = other->blocks; entry < other->blocksEnd; ++entry)
        entry->block->isChecked = 0;
    for (Entity_1498* entry = other->blocks; entry < other->blocksEnd; ++entry)
    {
        VehicleBlock* const block = entry->block;
        for (const VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
        {
            const VehicleBlock* const joined = point->joinedBlock;
            if (!joined || joined->isChecked)
                continue;
            Vec4 from;
            Vec4 to;
            Vehicle_shared_825E8A68(vehicle, block, position, rotation, &from);
            Vehicle_shared_825E8A68(vehicle, joined, position, rotation, &to);
            if (Common_util_82241C30(query, &from, &to, kSightMask, 1, 1) == 1)
                *flags &= ~kPlaceInSight;
        }
        block->isChecked = 1;
    }
}

// 0x825E8A68
void Vehicle_shared_825E8A68(Entity* vehicle, const VehicleBlock* block, const uint32_t* position,
                             const Vec4* rotation, Vec4* out)
{
    uint32_t cell;
    vehicleBlock_util_82367368(&cell, rotation, &block->cell);
    cell = PackedGridPos_Add(cell, *position);
    Vec4 local;
    VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, &cell, &local);
    *out = BlockMath::TransformPoint(local, vehicle->transform);
}

// 0x825E86C0
void Vehicle_util_825E86C0(Entity* vehicle, Vec4* position, Vec4* rotation)
{
    Vehicle_util_helper_82367570(rotation, vehicle->pickedUpRotation);

    Vec4 level = vehicle->position;
    level.y -= Vehicle_util_8254B478(vehicle, &kIdentity);
    Vec4 held = BlockMath::Add(vehicle->editorCuePosition, BlockMath::Sub(vehicle->position, level));
    if (!vehicle->noEditBlockCount)
        held.y = vehicle->liftHeight + held.y + kEditorLift;
    held = BlockMath::Add(held, vehicle->heldOffset);
    *position = held;

    const Vec4 opposite{0.0f, 0.0f, 0.0f, -1.0f};
    if (!Near4(vehicle->heldRotationOverride, kIdentity, BlockMath::kShort) && !Near4(vehicle->heldRotationOverride, opposite, BlockMath::kShort))
        *rotation = vehicle->heldRotationOverride;
    vehicle->heldPosition = *position;
    vehicle->heldRotation = *rotation;
    vehicle->isHeldPlaceNew = 1;
}

// 0x82367570
void Vehicle_util_helper_82367570(Vec4* out, const Vec4& rotation)
{
    const int32_t index = entityStateDriveVehicle_util_82367D30(rotation);
    Vec4 axis = kBlockTurnZAxes[index];
    constexpr Vec4 kUnitY = {0.0f, 1.0f, 0.0f, 0.0f}; // v72
    Vec4 reference{0.0f, 0.0f, 1.0f, 0.0f};           // v71
    if (axis.x == 0.0f && std::fabs(axis.y) == 1.0f && axis.z == 0.0f)
    {
        axis = kBlockTurnYAxes[index];
        reference = kUnitY;
    }

    Vec4 flat = Quat_Rotate(rotation, reference);
    flat.y = 0.0f;
    flat = Vec3_Normalize(flat);
    const float half = Vector3_AngleBetween(flat, axis) * 0.5f;
    Vec4 yaw{0.0f, std::sin(half), 0.0f, std::cos(half)};
    if (!Near3(Quat_Rotate(yaw, axis), flat, 0.01f))
        yaw = Conjugate(yaw);
    *out = Quat_Multiply(yaw, kBlockTurns[FnTable82004F20_util_82367C40(axis, kUnitY)]);
}

// 0x8224D340
float Vehicle_util_8224D340(Entity* vehicle, Entity* other, const uint32_t* offset, int32_t rotation)
{
    const Vec4& up = kTurnUpAxes[entityStateDriveVehicle_util_82367D30(vehicle->rotation)];
    uint32_t last;
    VehicleBlockGrid_GetSizePacked(&other->blockGrid, &last);
    last = PackedGridPos_Sub(last, PackedGridPos_Make(1, 1, 1));
    uint32_t turned;
    vehicleBlock_util_82367368(&turned, &kBlockTurns[rotation], &last);
    const uint32_t opposite = PackedGridPos_Add(*offset, turned);

    int32_t axis = 2;
    int32_t a = PackedGridPos_Z(*offset);
    int32_t b = PackedGridPos_Z(opposite);
    float sign = up.z;
    if (up.x != 0.0f)
    {
        axis = 0;
        a = PackedGridPos_X(*offset);
        b = PackedGridPos_X(opposite);
        sign = up.x;
    }
    else if (up.y != 0.0f)
    {
        axis = 1;
        a = PackedGridPos_Y(*offset);
        b = PackedGridPos_Y(opposite);
        sign = up.y;
    }

    const int32_t size = VehicleBlockGrid_GetSize(&vehicle->blockGrid, axis) - 1;
    const int32_t below = sign > 0.0f ? std::min(size, 0) - std::min(a, b) : std::max(a, b) - std::max(size, 0);
    return below > 0 ? static_cast<float>(below) : 0.0f;
}

// 0x8223F138
int32_t Vehicle_GetClass_callback_helper_8223F138(Entity* vehicle, const Vec4* centre, float radius, int32_t row,
                                                  float scale, InlineArray* hit)
{
    if (Array_Count(vehicle->chargedShields) || g_isOnline)
        return 0;

    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    const Vec4 local = BlockMath::TransformPoint(*centre, vehicle->inverseTransform);
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    uint32_t cell;
    PackedGridPos_SetFromFloats(&cell, BlockMath::Add(local, grid->centre));
    const int32_t reach = static_cast<int32_t>(std::nearbyint((radius + 0.5f) - 0.49999999));
    const uint32_t low = PackedGridPos_Sub(cell, PackedGridPos_Make(reach, reach, reach));
    const uint32_t high = PackedGridPos_Add(cell, PackedGridPos_Make(reach + 1, reach + 1, reach + 1));

    InlineArray found;
    InlineArray done;
    InlineArray_Init(&found, sizeof(DamagedBlock), 0, 0);
    InlineArray_Init(&done, sizeof(VehicleBlock*), 0, 0);
    for (int32_t x = PackedGridPos_X(low); x < PackedGridPos_X(high); ++x)
    {
        for (int32_t y = PackedGridPos_Y(low); y < PackedGridPos_Y(high); ++y)
        {
            for (int32_t z = PackedGridPos_Z(low); z < PackedGridPos_Z(high); ++z)
            {
                cell = PackedGridPos_Make(x, y, z);
                VehicleBlock* const block = VehicleBlockGrid_GetCell(grid, &cell);
                if (!block)
                    continue;
                Vec4 position;
                VehicleBlockGrid_GridPosToCentroidSpace(grid, &cell, &position);
                const Vec4 delta = BlockMath::Sub(position, local);
                const float distance = BlockMath::Dot3(delta, delta);
                if (!(distance < radius * radius))
                    continue;
                auto* const entry = static_cast<DamagedBlock*>(InlineArray_Push(&found));
                entry->block = block;
                entry->distanceSq = distance;
                entry->offset = delta;
                entry->cell = position;
                entry->direction = Vec3_Normalize(delta);
                entry->isNewHit = !IsIn(*hit, block);
            }
        }
    }

    if (found.count)
        std::qsort(found.data, found.count, found.elementSize, Compare_FloatAt4Ascending);
    const DamagedBlock* const first = InlineArray_Begin<DamagedBlock>(found);
    for (const DamagedBlock* entry = first; entry < InlineArray_End<DamagedBlock>(found); ++entry)
    {
        if (!entry->isNewHit || IsIn(done, entry->block) || IsCovered(first, entry, local))
            continue;
        const float damage =
            Vehicle_util_82385140(&vehicle->world->collisionEffects, row, entry->block->damageColumn, 0.0f, scale);
        Vehicle_shared_825DA988(vehicle, entry->block, damage, nullptr, false, nullptr);
        *static_cast<VehicleBlock**>(InlineArray_Push(&done)) = entry->block;
    }

    const size_t bytes = static_cast<size_t>(done.elementSize) * done.count;
    if (bytes > static_cast<size_t>(hit->storageEnd - hit->end))
        InlineArray_Grow(hit, hit->count + done.count);
    if (bytes)
        std::memcpy(hit->end, done.data, bytes);
    hit->count = static_cast<uint16_t>(hit->count + done.count);
    hit->end += bytes;
    InlineArray_Free(&done);
    InlineArray_Free(&found);

    vehicle->hitByWeldarsBreath = vehicle->hitByWeldarsBreath || vehicle->weldarsBreathRow == row;
    return 1;
}

// 0x825DAC40
int Compare_FloatAt4Ascending(const void* a, const void* b)
{
    const float x = static_cast<const DamagedBlock*>(a)->distanceSq;
    const float y = static_cast<const DamagedBlock*>(b)->distanceSq;
    if (x < y)
        return -1;
    return x > y ? 1 : 0;
}
