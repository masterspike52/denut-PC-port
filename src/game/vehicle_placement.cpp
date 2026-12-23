#include "game/vehicle_placement.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_spawn.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "libraries/xam.h"

VehicleBlueprint* g_keptSaveRecord = nullptr; // 0x82E1A9D8

namespace
{
constexpr float kFarDistance = 0x1.FFFFDCp+127f; // flt_82109980
constexpr uint32_t kQueryLayer = 16;
// Read-only and never written, so always 0 on the Xbox.
constexpr float kPlacedStartTolerance = 0.0f;  // 0x82E1A9C4
constexpr float kMovedStartTolerance = 0.0f;   // 0x82E1A9C8
constexpr float kMovedExtraPenetration = 0.0f; // 0x82E1A9CC

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The Xbox's hkTransform from hkRotation_setFromQuaternion and the position.
Matrix44 Transform(const Vec4& rotation, const Vec4& position)
{
    Matrix44 transform = Matrix44_RotationQuaternion(rotation);
    transform.r[3] = position;
    return transform;
}

// Vehicle_util_825EB4A8's context for Vehicle_util_callback_825EC2A0.
struct PlacementContext
{
    const VehicleBlock* block = nullptr; // 0x00, the block whose cells are visited
    VehicleBlockGrid* grid = nullptr;    // 0x04, the grid they're tested in
    Entity* vehicle = nullptr;           // 0x08, the other grid's vehicle
    GameWorld* world = nullptr;          // 0x0C, the world
    Profile* player = nullptr;           // 0x10, the player
    uint16_t flags = 0;                  // 0x14, the flags; bit 1 clears on a taken cell
    int32_t wantsFlags = 0;              // 0x18, set when the caller wants them back
};

// The collector the vehicle shape casts gather their hits with; vtable off_82160BE8. On the Xbox it's an
// hkpAllCdPointCollector keeping the points; only their count is used.
class CdPointCollector82160BE8 final : public HavokCdPointCollector
{
public:
    // 0x825EC828, the deleting destructor
    ~CdPointCollector82160BE8() override = default;
    void vf1(const HavokCdPoint* point) override;

    uint32_t hitCount = 0;      // 0x14, the hits kept
    Entity* skippedVehicle = nullptr;      // 0x1A0, a vehicle whose hits are skipped
    Entity* otherSkippedVehicle = nullptr; // 0x1A4, and another
    Entity* onlyVehicle = nullptr;         // 0x1A8, when set, the only one whose hits are kept
};

// The overlap collector World_TestShapeNoPenetration stops at the first pass with; vtable off_8214B994.
class CdBodyPairCollector8214B994 final : public HavokCdBodyPairCollector
{
public:
    void vf1(const HavokCdBody* body, const HavokCdBody* other) override;

    const HavokCdBody* bodyRoot = nullptr;  // 0x08, the root of the body tested
    uint32_t bodyShapeKey = 0;              // 0x0C, its shape key
    const HavokCdBody* otherRoot = nullptr; // 0x10, the root it overlapped
    uint32_t otherShapeKey = 0;             // 0x14, its shape key
    void* skippedBody = nullptr;            // 0x18, a body skipped
    Profile* player = nullptr;              // 0x1C, the player whose 8201-flagged vehicles are skipped
};

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}
} // namespace

// 0x825EC7A0
void CdPointCollector82160BE8::vf1(const HavokCdPoint* point)
{
    void* const body = HavokCollidable_Entity(Root(point->hitBody));
    if (!body)
        return;
    const Entity* const owner = static_cast<const Entity*>(HavokEntity_UserData(body));
    if (!owner)
        return;
    if (onlyVehicle ? owner == onlyVehicle : owner != skippedVehicle && owner != otherSkippedVehicle)
        ++hitCount; // hkpAllCdPointCollector::addCdPoint on the Xbox
}

// 0x8254EBF0. Bodies with property 8203 are skipped, and with 8201 those of the player's vehicles.
void CdBodyPairCollector8214B994::vf1(const HavokCdBody* body, const HavokCdBody* other)
{
    constexpr uint32_t kIgnored = 8203;
    constexpr uint32_t kVehicle = 8201;
    void* const entity = HavokCollidable_Entity(Root(other));
    if (!entity || entity == skippedBody || HavokEntity_HasProperty(entity, kIgnored))
        return;
    if (player && HavokEntity_HasProperty(entity, kVehicle))
    {
        const Entity* const owner = static_cast<const Entity*>(HavokEntity_UserData(entity));
        if (owner && owner->ownerPlayer == player)
            return;
    }
    bodyRoot = Root(body);
    bodyShapeKey = HavokCdBody_ShapeKey(body);
    otherRoot = Root(other);
    otherShapeKey = HavokCdBody_ShapeKey(other);
    endsEarly = 1;
}

// 0x825EE018
void Vehicle_GridPosToWorld(Entity* vehicle, const uint32_t* packed, Vec4* out)
{
    Vec4 local;
    VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, packed, &local);
    *out = Add(Quat_Rotate(vehicle->rotation, Vec4{local.x, local.y, local.z, 0.0f}), vehicle->position);
}

// 0x825EE2D0
VehicleBlock* Vehicle_GetSingleBlock(Entity* vehicle)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    return grid->blockCount == 1 ? vehicle->blocks->block : nullptr;
}

// 0x825EB660
void VehicleBlockGrid_GetCentroidGridPos(VehicleBlockGrid* grid, uint32_t* out)
{
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    PackedGridPos_SetFromFloats(out, grid->centre);
}

// 0x82367CC0. Compared exactly, x, y and z with x again.
int32_t entityMindPlayer_shared_82367CC0(const Vec4& v)
{
    const auto on = [&v](float x, float y, float z) { return v.x == x && v.y == y && v.z == z; };
    if (on(1.0f, 0.0f, 0.0f) || on(-1.0f, 0.0f, 0.0f))
        return 0;
    if (on(0.0f, 1.0f, 0.0f) || on(0.0f, -1.0f, 0.0f))
        return 1;
    if (on(0.0f, 0.0f, 1.0f) || on(0.0f, 0.0f, -1.0f))
        return 2;
    return -1;
}

// 0x8260E6A0
int32_t entityStateJumpAtVehicle_util(const VehicleBlock* block, BlockCellVisitor visitor, void* context)
{
    return vehicleBlock_util_8260E780(block, block->cell, visitor, context, kBlockTurns[block->turn]);
}

// 0x825E7C00
void entityMindPlayer_util_825E7C00(Entity* vehicle, Entity* other, const uint32_t* position, const Vec4* rotation,
                                    Vec4* outPosition, Vec4* outRotation)
{
    const Vec4 turn = vehicle->rotation;
    Vehicle_GridPosToWorld(vehicle, position, outPosition);
    constexpr uint32_t kOrigin = 0; // flt_820062F8, read as a packed position
    Vec4 origin;
    VehicleBlockGrid_GridPosToCentroidSpace(&other->blockGrid, &kOrigin, &origin);
    const Vec4 inner = Quat_Rotate(*rotation, Vec4{origin.x, origin.y, origin.z, 0.0f});
    const Vec4 offset = Quat_Rotate(turn, inner);
    *outRotation = Quat_Multiply(turn, *rotation);
    *outPosition = Sub(*outPosition, offset);
}

// 0x825E7E00
void entityMindPlayer_util_825E7E00(Entity* vehicle)
{
    for (uint32_t i = 0; i < 2; ++i)
    {
        if (Profile* const player = Session_GetLocalPlayerInSlot(i, false))
            vehicle->editorSlots[Player_SlotFromController(player)].cannotPlace = 0;
    }
    for (const Entity_1498* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        for (uint8_t& flags : it->block->editorFlags)
            flags &= 0x1F;
    }
}

// 0x825E7E90. Only for a local vehicle; noSplitCount follows editorCount leaving and reaching 0.
void Vehicle_util_825E7E90(Entity* vehicle, int32_t add)
{
    const bool local = vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0;
    if (!local)
        return;
    if (add)
    {
        if (++vehicle->editorCount != 1)
            return;
        ++vehicle->noSplitCount;
    }
    else
    {
        if (--vehicle->editorCount)
            return;
        --vehicle->noSplitCount;
    }
}

// 0x825EC2A0
int32_t Vehicle_util_callback_825EC2A0(const uint32_t* cell, void* context)
{
    auto* const placement = static_cast<PlacementContext*>(context);
    const VehicleBlock* const block = VehicleBlockGrid_GetCell(placement->grid, cell);
    if (!block || (block->flags & 0x40))
        return 1;
    placement->flags &= ~1;
    return 0;
}

// 0x825EB4A8. The flags come in as 3 without them.
bool Vehicle_util_825EB4A8(VehicleBlockGrid* grid, VehicleBlockGrid* other, const uint32_t* position,
                           const Vec4* rotation, GameWorld* world, Profile* player, uint32_t* flags)
{
    PlacementContext context;
    context.grid = grid;
    context.vehicle = other->vehicle;
    context.world = world;
    context.player = player;
    context.flags = flags ? static_cast<uint16_t>(*flags) : 3;
    context.wantsFlags = flags != nullptr;
    const Entity* const vehicle = other->vehicle;
    bool result = true;
    for (const Entity_1498* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
    {
        const VehicleBlock* const block = it->block;
        uint32_t cell;
        vehicleBlock_util_82367368(&cell, rotation, &block->cell);
        cell = PackedGridPos_Add(cell, *position);
        context.block = block;
        const Vec4 turn = Quat_Multiply(*rotation, kBlockTurns[block->turn]);
        if (!vehicleBlock_util_8260E780(block, cell, Vehicle_util_callback_825EC2A0, &context, turn))
        {
            result = false;
            break;
        }
    }
    if (flags)
        *flags = context.flags;
    return result;
}

// 0x825EC8C8. Without a physics world it gives false.
bool entityMindPlayer_util_825EC8C8(Entity* vehicle, Entity* other, const Vec4* to, const Vec4* from,
                                    const Vec4* rotation, int32_t only)
{
    WorldPhysics* const block = &vehicle->world->physics;
    void* const physics = block->havokWorld;
    if (!physics)
        return false;
    CdPointCollector82160BE8 collector;
    collector.earlyOutDistance = kFarDistance;
    collector.skippedVehicle = vehicle;
    collector.otherSkippedVehicle = other;
    collector.onlyVehicle = only ? vehicle : nullptr;
    const Matrix44 transform = Transform(*rotation, *from);
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, HavokEntity_Shape(other->rigidBody), &transform, 0);
    HavokLinearCastInput input;
    input.endPosition = *to;
    input.maxExtraPenetration = kMovedExtraPenetration;
    input.startTolerance = kMovedStartTolerance;
    hkpGroupFilter_SetLayer16Collisions(block, only ? 0x80 : 0x10A6);
    HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);
    hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, only ? &collector : nullptr);
    return collector.hitCount != 0;
}

// 0x825ECA40. A cast of no length, so only the start collector's hits count; false without a body or world.
bool Vehicle_util_helper_825ECA40(Entity* vehicle, Entity* other, const Vec4* position, const Vec4* rotation,
                                  uint32_t* flags)
{
    constexpr float kTolerance = 0x1p-23f; // 1.1920929e-7
    WorldPhysics* const block = &vehicle->world->physics;
    void* const physics = block->havokWorld;
    if (!physics)
        return false;
    CdPointCollector82160BE8 start;
    start.earlyOutDistance = kFarDistance;
    start.skippedVehicle = vehicle;
    start.otherSkippedVehicle = other;
    CdPointCollector82160BE8 collector;
    collector.earlyOutDistance = kFarDistance;
    collector.skippedVehicle = vehicle;
    collector.otherSkippedVehicle = other;
    const Matrix44 transform = Transform(*rotation, *position);
    if (!other->rigidBody)
        return false;
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, HavokEntity_Shape(other->rigidBody), &transform, 0);
    HavokLinearCastInput input;
    input.endPosition = *position;
    input.maxExtraPenetration = kTolerance;
    input.startTolerance = kPlacedStartTolerance;
    hkpGroupFilter_SetLayer16Collisions(block, 0x10A6);
    HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);
    hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, &start);
    if (start.hitCount && flags)
        *flags &= 0xFFFD;
    return start.hitCount != 0;
}

// 0x825ECBF8
bool Vehicle_util_825ECBF8(Entity* vehicle, Entity* other, const uint32_t* position, const Vec4* rotation,
                           Profile* player, int32_t touch, int32_t cells, uint32_t* flags, int32_t extra)
{
    constexpr uint32_t kMaxBlocks = 250;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    const uint32_t count = grid->blockCount;
    if (other->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&other->blockGrid);
    if (other->blockGrid.blockCount + count + extra > kMaxBlocks)
        return false;
    GameWorld* const world = vehicle->world;
    Vec4 placedPosition;
    Vec4 placedRotation;
    entityMindPlayer_util_825E7C00(vehicle, other, position, rotation, &placedPosition, &placedRotation);
    if (cells && !Vehicle_util_825EB4A8(grid, &other->blockGrid, position, rotation, world, player, flags))
        return false;
    bool result = !Vehicle_util_helper_825ECA40(vehicle, other, &placedPosition, &placedRotation, flags);
    if (touch && result)
        result = Vehicle_util_825EEA98(vehicle, other, position, rotation, nullptr) != 0;
    return result;
}

// 0x825EEA98. Points within 0.4 of each other meet when their facings point against each other.
int32_t Vehicle_util_825EEA98(Entity* vehicle, Entity* other, const uint32_t* position, const Vec4* rotation,
                              Array** touched)
{
    constexpr float kReachSquared = 0.16f;
    const auto clear = [](Entity* entity) {
        if (!entity)
            return;
        for (const Entity_1498* it = entity->blocks; it < entity->blocksEnd; ++it)
        {
            for (VehicleBlockPoint* point = it->block->points; point < it->block->pointsEnd; ++point)
                point->meetsOther = 0;
        }
    };
    clear(vehicle);
    clear(other);
    if (vehicle->blocks == vehicle->blocksEnd)
        return 1;
    const Vec4 origin = vehicle->position;
    const Vec4 turn = vehicle->rotation;
    Vec4 placedPosition;
    Vec4 placedRotation;
    entityMindPlayer_util_825E7C00(vehicle, other, position, rotation, &placedPosition, &placedRotation);
    int32_t result = 0;
    for (const Entity_1498* it = other->blocks; it < other->blocksEnd; ++it)
    {
        for (VehicleBlockPoint* point = it->block->points; point < it->block->pointsEnd; ++point)
        {
            const Vec4 placed = Add(Quat_Rotate(placedRotation, point->position), placedPosition);
            for (const Entity_1498* own = vehicle->blocks; own < vehicle->blocksEnd; ++own)
            {
                VehicleBlock* const block = own->block;
                for (VehicleBlockPoint* at = block->points; at < block->pointsEnd; ++at)
                {
                    const Vec4 delta = Sub(Add(Quat_Rotate(turn, at->position), origin), placed);
                    if (!(Dot3(delta, delta) <= kReachSquared))
                        continue;
                    const Vec4 facing = Quat_Rotate(placedRotation, point->facing);
                    if (Dot3(facing, Quat_Rotate(turn, at->facing)) < 0.0f)
                    {
                        point->meetsOther = 1;
                        at->meetsOther = 1;
                        if (touched)
                            *static_cast<VehicleBlock**>(Array_Push(touched)) = block;
                        result = 1;
                    }
                }
            }
        }
    }
    return result;
}

// 0x825F90B8. 36 bytes a block after the 124-byte header.
void Vehicle_BuildSaveRecord(Entity* vehicle, VehicleBlueprint** out)
{
    const uint32_t size = 36 * vehicle->blockCount + 124;
    VehicleBlueprint* blueprint;
    if (out)
    {
        blueprint = static_cast<VehicleBlueprint*>(Mem_AllocZeroed(size));
        *out = blueprint;
    }
    else
    {
        if (g_keptSaveRecord)
        {
            Mem_Free(g_keptSaveRecord);
            g_keptSaveRecord = nullptr;
        }
        blueprint = static_cast<VehicleBlueprint*>(Mem_AllocZeroed(size));
        g_keptSaveRecord = blueprint;
    }
    UsesStr_player(vehicle, blueprint);
}

// 0x825F8BD8. Without a display name it's "-- name --" from the first signed in gamertag, or "player".
void UsesStr_player(Entity* vehicle, VehicleBlueprint* out)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    out->blockCount = static_cast<uint16_t>(grid->blockCount);
    const VehicleDriveSummary& summary = vehicle->driveSummary;
    out->topSpeed = summary.topSpeed - summary.wingTopSpeed >= 0.0f ? summary.topSpeed : summary.wingTopSpeed;
    out->fuelCapacity = vehicle->fuelCapacity;
    out->ammoCapacity = vehicle->ammoCapacity;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    out->weight = grid->mass;
    out->averageBlockHealth = vehicle->averageBlockHealth;
    out->isConnected = vehicle->blockGroups.count == 1;
    constexpr uint32_t kAssetFlags[3] = {0x1000, 0x2000, 0x4000};
    for (int32_t i = 0; i < 3; ++i)
    {
        if (vehicle->takenButtons & kAssetFlags[i])
        {
            out->buttonAssets[i] = vehicle->buttonAssets[i];
            out->buttonEntries[i] = vehicle->buttonEntries[i];
        }
        else
        {
            out->buttonAssets[i] = 0;
        }
    }
    if (vehicle->displayName[0])
    {
        std::memcpy(out->name, vehicle->displayName, sizeof(out->name));
        out->nameIsText = 1;
    }
    else
    {
        char name[64];
        if (j_XamUserGetName(0, name, sizeof(name)))
            String_CopyTruncated(name, sizeof(name), "player");
        String_Printf(out->name, sizeof(out->name), "-- %s --", name);
        out->nameIsText = 0;
    }
    out->hasDriverSeat = 0;
    out->blockBits = 0;
    VehicleBlueprintBlock* entry = out->blocks;
    for (const Entity_1498* it = vehicle->blocks; it < vehicle->blocksEnd; ++it, ++entry)
    {
        const VehicleBlock* const block = it->block;
        out->blockBits |= block->blockBits;
        if (block->isDriverSeat)
            out->hasDriverSeat = 1;
        const Vec4 cell = Common_util_82366DC0(&block->cell);
        float angles[3];
        QuaternionToAngles(kBlockTurns[block->turn], angles);
        entry->cell[0] = static_cast<uint8_t>(static_cast<int32_t>(cell.x));
        entry->cell[1] = static_cast<uint8_t>(static_cast<int32_t>(cell.y));
        entry->cell[2] = static_cast<uint8_t>(static_cast<int32_t>(cell.z));
        entry->looseId = 0;
        entry->colour = block->colour;
        entry->hasColour = block->drawFlags >> 7;
        entry->setting = static_cast<uint8_t>(block->setting);
        entry->kindPlusOne = static_cast<uint8_t>(block->kind + 1);
        entry->firstButtonBits = block->buttonEntries[0].buttons;
        entry->secondButtonBits = block->buttonEntries[1].buttons;
        entry->asset = block->assetId;
        entry->angles[0] = angles[0];
        entry->angles[1] = angles[1];
        entry->angles[2] = angles[2];
    }
}

// 0x8254BED8. Needs blocks and a part of kind 2 whose block is turned.
Entity* entityMindPlayer_util_8254BED8(GameWorld* world, Entity* vehicle)
{
    constexpr int32_t kSeat = 2;
    if (!vehicle)
        return nullptr;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    Entity_C40* part = nullptr;
    for (const Entity_1220* it = vehicle->parts; it < vehicle->partsEnd; ++it)
    {
        if (it->kind == kSeat)
        {
            part = it->block;
            break;
        }
    }
    if (grid->blockCount && part && part->turn)
        return entityMindPlayer_util_helper_8254C278(world, vehicle, part);
    return nullptr;
}

// 0x8254C278. Takes the vehicle out and spawns its blueprint in its place, with all its blocks.
Entity* entityMindPlayer_util_helper_8254C278(GameWorld* world, Entity* vehicle, Entity_C40* part)
{
    const Vec4 position = vehicle->position;
    const Vec4 rotation = Quat_Multiply(vehicle->rotation, kBlockTurns[part->turn]);
    VehicleBlueprint* blueprint = nullptr;
    Vehicle_BuildSaveRecord(vehicle, &blueprint);
    Common_util_82384340(vehicle, 0);
    BlueprintSpawner spawn(world, &position, &rotation);
    spawn.makesLooseBlocks = 1;
    spawn.modelBlocks = nullptr;
    spawn.blueprint = blueprint;
    spawn.gameRef = static_cast<int32_t>(vehicle->gameRef);
    spawn.staysAfterGame = !vehicle->leavingGameRef && vehicle->gameRef;
    spawn.player = vehicle->ownerPlayer;
    Entity* const result = Common_util_8254CEF0(&spawn);
    Mem_Free(blueprint);
    return result;
}

// 0x8254F9E8. The Xbox also hands hkpWorld::getPenetrations the world's collision input (+0x6C).
bool World_TestShapeNoPenetration(void* physics, const void* shape, void* skip, Profile* player, const Vec4& position,
                                  const Vec4& rotation)
{
    constexpr uint32_t kFilterInfo = 7;
    CdBodyPairCollector8214B994 collector;
    collector.skippedBody = skip;
    collector.player = player;
    const Matrix44 transform = Transform(rotation, position);
    HavokCollidable collidable;
    hkpCollidable_Ctor(&collidable, shape, &transform);
    HavokCollidable_SetFilterInfo(&collidable, kFilterInfo);
    hkpWorld__getPenetrations(physics, &collidable, &collector);
    return !collector.endsEarly;
}

// 0x8254ED80
int32_t Common_util_8254ED80(GameWorld* world, const AssetId* blueprint, Entity* ignore, Entity* vehicle,
                             float yaw, int32_t search, Entity* avatar, Vec4* outPosition, Vec4 position,
                             Vec4* outRotation)
{
    constexpr float kMaxStep = 3.0f;       // flt_8210219C
    constexpr float kSideReach = 10.0f;    // flt_821089C0
    constexpr float kUpReach = 5.0f;       // flt_82104B08
    constexpr float kPi = 3.1415927f;      // flt_82109804
    constexpr float kHalfPi = 1.5707964f;  // flt_82109808
    constexpr float kShapeRadius = 0.05f;  // flt_82D7669C
    constexpr int32_t kBoxShapeSize = 48;
    constexpr int32_t kBoxShapeMemoryClass = 39;

    // Without the blueprint's data the Xbox's size is an unset register, taken as zero.
    Vec4 size{};
    if (blueprint)
    {
        void* const data = *blueprint && *blueprint <= 1000
                               ? Storage_LoadAssetSync(blueprint, avatar->player, 0, 0, 0)
                               : Asset_Get(blueprint, 1);
        if (data)
        {
            Group8254B3C0(static_cast<const VehicleBlueprint*>(data), &size);
            Asset_Release(data);
        }
    }
    else
    {
        uint32_t packed;
        VehicleBlockGrid_GetSizePacked(&vehicle->blockGrid, &packed);
        size = Common_util_82366DC0(&packed);
    }
    const float angles[3] = {0.0f, yaw, 0.0f};
    *outRotation = Quat_Normalize(Quat_FromEuler(angles));

    if (search)
    {
        if (std::sqrt(size.x * size.x + size.y * size.y + size.z * size.z) == 0.0f)
        {
            *outPosition = position;
            return 1;
        }
        const Vec4 half{size.x * 0.5f, size.y * 0.5f, size.z * 0.5f, size.w * 0.5f};
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBoxShapeSize, kBoxShapeMemoryClass);
        static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBoxShapeSize;
        HavokReferencedObject* const shape = hkpBoxShape_ctor_2(memory, &half, kShapeRadius);
        void* const physics = world->physics.havokWorld;
        Vec4 start = position;
        start.y = position.y + half.y + 1.0f;

        void* skip = nullptr;
        Profile* player = nullptr;
        Vec4 eye = position;
        if (avatar)
        {
            EntityAC8* const mind = avatar->body;
            skip = mind->physicsKind ? avatar->rigidBody : mind->capsule->characterBody->rigidBody;
            player = avatar->player;
            const EntityAC8_6F8* const body = mind->capsule;
            if (body->flags & 1)
            {
                eye = HavokEntity_Position(body->characterBody->rigidBody);
            }
            else
            {
                Matrix44 m;
                Rope_util_8234AB60(&m, body->characterBody->rigidBody);
                const Vec4 p = HavokShape_LowPoint(body->shape);
                eye = Vec4{m.r[0].x * p.x + m.r[1].x * p.y + m.r[2].x * p.z + m.r[3].x,
                           m.r[0].y * p.x + m.r[1].y * p.y + m.r[2].y * p.z + m.r[3].y,
                           m.r[0].z * p.x + m.r[1].z * p.y + m.r[2].z * p.z + m.r[3].z,
                           m.r[0].w * p.x + m.r[1].w * p.y + m.r[2].w * p.z + m.r[3].w};
            }
        }

        int32_t found = 0;
        if (World_TestShapeNoPenetration(physics, shape, skip, player, start, *outRotation))
        {
            found = 1;
            *outPosition = start;
        }
        else
        {
            const float depth = std::min(half.z, kMaxStep);
            const float width = std::min(half.x, kMaxStep);
            const auto tries = [](float reach, float step) { return std::max(static_cast<int32_t>(reach / step), 1); };
            // The Xbox's first argument to the direction is an unset register, taken as zero.
            const auto along = [&](float angle, float step) {
                const Vec4 direction = Common_util_82208AE8(Vec4{}, angle, step);
                Common_util_helper_8254F840(world, physics, shape, skip, player, tries(kSideReach, step), &found,
                                            outPosition, ignore, vehicle, eye, start, *outRotation, direction);
            };
            along(yaw, depth);
            along(yaw + kHalfPi, width);
            along(yaw - kHalfPi, width);
            along(yaw + kPi, depth);
            if (!found)
            {
                // The Xbox scales an unset register for the vertical step; taken as zero, these find nothing new.
                const float rise = std::min(half.y, kMaxStep);
                const Vec4 up{};
                const Vec4 step{up.x * rise, up.y * rise, up.z * rise, up.w * rise};
                Common_util_helper_8254F840(world, physics, shape, skip, player, tries(kUpReach, rise), &found,
                                            outPosition, ignore, vehicle, eye, start, *outRotation, step);
                if (!found)
                {
                    const Vec4 down{up.x * -rise, up.y * -rise, up.z * -rise, up.w * -rise};
                    Common_util_helper_8254F840(world, physics, shape, skip, player, tries(kUpReach, rise), &found,
                                                outPosition, ignore, vehicle, eye, start, *outRotation, down);
                }
            }
        }
        if (found)
            outPosition->y -= half.y;
        hkReferencedObject_removeReference(shape);
        if (found)
            return 1;
    }

    int32_t flag = 0;
    if (EntityAvatarContactDetector_util(&world->levelShapes, &position, &size, outPosition, outRotation, &flag))
        return flag ? 3 : 2;
    return 0;
}

// 0x8254F840
int32_t Common_util_helper_8254F840(GameWorld* world, void* physics, const void* shape, void* skip,
                                    Profile* player, int32_t count, int32_t* found, Vec4* outPosition, Entity* ignore,
                                    Entity* vehicle, const Vec4& eye, const Vec4& start, const Vec4& rotation,
                                    const Vec4& step)
{
    Vec4 position = start;
    for (;;)
    {
        if (count <= 0)
            return 0;
        position = Vec4{position.x + step.x, position.y + step.y, position.z + step.z, position.w + step.w};
        --count;
        if (World_TestShapeNoPenetration(physics, shape, skip, player, position, rotation))
            break;
    }
    Vec4 from = eye;
    Vec4 to = position;
    void* const ignoreBody = ignore ? ignore->rigidBody : nullptr;
    void* const vehicleBody = vehicle ? vehicle->rigidBody : nullptr;
    WorldQuery* const entry = Common_util_8223A330(world->queries);
    *static_cast<void**>(InlineArray_Push(&entry->ignored)) = skip;
    *static_cast<void**>(InlineArray_Push(&entry->ignored)) = ignoreBody;
    *static_cast<void**>(InlineArray_Push(&entry->ignored)) = vehicleBody;
    const int32_t hit = Common_util_82241C30(entry, &from, &to, 4, 0, 0);
    entry->ignored.count = 0;
    entry->ignored.end = entry->ignored.data;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    if (hit == 1)
        return 0;
    const auto distanceSq = [&start](const Vec4& p) {
        const float dx = start.x - p.x;
        const float dy = start.y - p.y;
        const float dz = start.z - p.z;
        return dx * dx + dy * dy + dz * dz;
    };
    if (!*found || distanceSq(position) < distanceSq(*outPosition))
    {
        *outPosition = position;
        *found = 1;
    }
    return 1;
}
