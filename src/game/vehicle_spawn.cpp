#include "game/vehicle_spawn.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <new>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/sort.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "core/thread_context.h"
#include "core/vector_constants.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/info_point_display.h"
#include "game/level_shapes.h"
#include "game/live_challenges.h"
#include "game/net_message.h"
#include "game/net_vehicle_fields.h"
#include "game/ui.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_state.h"
#include "game/garage_block_sets.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/script_conditions.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_core.h"
#include "game/vehicle_physics.h"
#include "game/water_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "libraries/path_engine.h"
#include "physics/constraint_data.h"
#include "scripting/scripts.h"

// 0x8254B3C0. The blocks' grid extent, the origin included, plus one cell each way; w comes out 1.
void VehicleBlueprint_GetExtent(const VehicleBlueprint* blueprint, Vec4* out)
{
    uint32_t low = 0;
    uint32_t high = 0;
    for (int32_t i = 0; i < blueprint->blockCount; ++i)
    {
        const VehicleBlueprintBlock& block = blueprint->blocks[i];
        const uint32_t position = PackedGridPos_Make(static_cast<int8_t>(block.cell[0]),
                                                     static_cast<int8_t>(block.cell[1]),
                                                     static_cast<int8_t>(block.cell[2]));
        PackedGridPos_Max(&high, &high, &position);
        PackedGridPos_Min(&low, &low, &position);
    }
    const Vec4 size = PackedGridPos_GetDifferenceVector(&high, &low);
    *out = Vec4{size.x + 1.0f, size.y + 1.0f, size.z + 1.0f, size.w + 1.0f};
}

// 0x8254B820. A blueprint's own name is copied whole; a key goes through the vehicle text, printed as is when it has
// none there; "noname" without either.
void VehicleBlueprint_GetDisplayName(const VehicleBlueprint* blueprint, char16_t* out, int32_t capacity)
{
    constexpr size_t kNameBytes = 0x40;
    if (blueprint && blueprint->nameIsText)
    {
        std::memcpy(out, blueprint->name, kNameBytes);
        return;
    }
    if (!blueprint || !blueprint->name[0])
    {
        GameText_GetVehicle("noname", out, capacity);
        return;
    }
    if (!GameText_GetVehicle(blueprint->name, out, capacity))
        WString_Printf(out, capacity, u"%hs", blueprint->name);
}

// 0x8254B730. The ids up to 1000 are the player's own blueprints, loaded from storage.
bool VehicleBlueprint_GetNameOrCreateNew(const AssetId* blueprint, char16_t* out, int32_t capacity, Profile* player)
{
    constexpr uint8_t kAnyDatabase = 0xFF;
    constexpr AssetId kLastStorageId = 1000;
    bool found = false;
    if (blueprint && *blueprint)
    {
        const AssetKey key(*blueprint);
        found = FileManager_Contains(&key, kAnyDatabase);
    }
    if (!found)
    {
        GameText_GetIngame("loadvehicledisplay_createnew", out, capacity, 1);
        return false;
    }
    void* const asset = *blueprint && *blueprint <= kLastStorageId ? Storage_LoadAssetSync(blueprint, player, 0, 0, 0)
                                                                    : Asset_Get(blueprint, 0);
    VehicleBlueprint_GetDisplayName(static_cast<const VehicleBlueprint*>(asset), out, capacity);
    if (asset)
        Asset_Release(asset);
    return true;
}

// 0x8254B8C0. Without a blueprint the Xbox zeroes only the first four floats and the block count.
void VehicleBlueprint_GetStats(const VehicleBlueprint* blueprint, float* topSpeed, float* fuelCapacity, float* ammoCapacity,
                                        float* weight, float* averageBlockHealth, int32_t* blocks,
                                        int32_t* isConnected)
{
    if (!blueprint)
    {
        for (float* const value : {topSpeed, fuelCapacity, ammoCapacity, weight})
        {
            if (value)
                *value = 0.0f;
        }
        if (blocks)
            *blocks = 0;
        return;
    }
    if (topSpeed)
        *topSpeed = blueprint->topSpeed;
    if (fuelCapacity)
        *fuelCapacity = blueprint->fuelCapacity;
    if (ammoCapacity)
        *ammoCapacity = blueprint->ammoCapacity;
    if (weight)
        *weight = blueprint->weight;
    if (averageBlockHealth)
        *averageBlockHealth = blueprint->averageBlockHealth;
    if (blocks)
        *blocks = blueprint->blockCount;
    if (isConnected)
        *isConnected = blueprint->isConnected;
}

// 0x8254CAD0
VehicleSpawner::VehicleSpawner(GameWorld* world, const Vec4* position, const Vec4* rotation)
{
    constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    this->position = *position;
    this->rotation = rotation ? *rotation : kIdentity;
    this->world = world;
    isRaised = 0;
    hasRotation = rotation != nullptr;
    isCentred = 0;
    gameRef = 0;
    staysAfterGame = 0;
    player = nullptr;
    typeBits = 0;
    elementId = 0;
    driver = 0;
    secondRider = 0;
    passenger = 0;
    unk58 = 0;
}

// 0x824EAE10
VehicleSpawner::~VehicleSpawner() = default;

void VehicleSpawner::operator delete(void* block)
{
    Mem_Free(block);
}

Entity* VehicleSpawner::SpawnIntoWorld()
{
    return VehicleSpawner_Spawn(this);
}

// 0x8254CB50. Spawns the vehicle and places it by the position, raised or centred as the flags say.
Entity* VehicleSpawner_Spawn(VehicleSpawner* spawn)
{
    Entity* const vehicle = VehicleSpawner_CreateVehicle(spawn);
    if (!vehicle)
        return nullptr;
    Vehicle_AdjustSpawnPosition(vehicle, spawn->position, spawn->isRaised, spawn->isCentred);
    return vehicle;
}

// 0x8254CBB0. Spawns a vehicle from a copy of the vehicle_params asset set up from the spawner.
// The Xbox doesn't check that Object_Create made one before setting its canShowIndicators and ownerPlayer.
Entity* VehicleSpawner_CreateVehicle(const VehicleSpawner* spawn)
{
    AssetId id;
    NamedAssets_Find("vehicle_params", &id);
    auto* const params = static_cast<VehicleParams*>(Asset_AllocCopy(&id));
    if (!params)
        return nullptr;
    params->position[0] = spawn->position.x;
    params->position[1] = spawn->position.y;
    params->position[2] = spawn->position.z;
    AvatarParams_SetAnglesFromQuat(params, &spawn->rotation);
    params->anglesAndScale[3] = 1.0f;
    params->worldAddress = Caff_Address(spawn->world);
    params->gameRef = static_cast<uint32_t>(spawn->gameRef);
    params->staysAfterGame = spawn->staysAfterGame;
    if (spawn->typeBits)
        params->typeBits = static_cast<uint32_t>(spawn->typeBits);
    uint16_t linked = 0;
    if (spawn->elementId)
    {
        if (const LevelElement* const element = LevelElements_FindById(spawn->world->elementLists, spawn->elementId))
            linked = element->linkedElementId;
    }
    params->elementId = spawn->elementId;
    params->linkedElementId = linked;
    params->driver = spawn->driver;
    params->secondRider = spawn->secondRider;
    params->passenger = spawn->passenger;
    auto* const vehicle =
        reinterpret_cast<Entity*>(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr));
    Mem_Free(params);
    if (vehicle)
    {
        vehicle->canShowIndicators = 1;
        vehicle->ownerPlayer = spawn->player;
    }
    return vehicle;
}

Entity* SingleBlockSpawner::SpawnIntoWorld()
{
    return SingleBlockSpawner_Spawn(this);
}

// 0x8254CD78. Spawns the vehicle with a grid just big enough for the turned block, adds the block at its origin,
// then places the vehicle. The Xbox doesn't check that a vehicle was made.
Entity* SingleBlockSpawner_Spawn(SingleBlockSpawner* spawn)
{
    Entity* const vehicle = VehicleSpawner_CreateVehicle(spawn);
    if (!vehicle)
        return nullptr;
    const uint32_t origin = 0;
    uint32_t min = spawn->block->boxMin;
    uint32_t max = spawn->block->boxMax;
    if (spawn->turn)
    {
        const Vec4 rotation = kBlockTurns[spawn->turn];
        PackedGridPos_Rotate(&min, &rotation, &min);
        PackedGridPos_Rotate(&max, &rotation, &max);
        uint32_t low;
        uint32_t high;
        PackedGridPos_Min(&low, &min, &max);
        PackedGridPos_Max(&high, &min, &max);
        min = low;
        max = high;
    }
    const uint32_t size = PackedGridPos_Add(PackedGridPos_Sub(max, min), PackedGridPos_Make(1, 1, 1));
    VehicleBlockGrid_Resize(&vehicle->blockGrid, size);
    Vehicle_AddBlock(vehicle, spawn->block, origin, spawn->turn, nullptr);
    Vehicle_AdjustSpawnPosition(vehicle, spawn->position, spawn->isRaised, spawn->isCentred);
    return vehicle;
}

// 0x825D83D0. Takes each of the vehicle's buttonAssets' bits back off its blocks, then clears the flags.
void Vehicle_ClearButtonAssets(Entity* vehicle)
{
    constexpr AssetId kNone = 0; // dword_82108278
    for (uint32_t i = 0; i < 3; ++i)
    {
        if (!Movie_SameAsset(&vehicle->buttonAssets[i], &kNone))
            Vehicle_UnassignButtons(vehicle, &vehicle->buttonAssets[i], 0x1000u << i, vehicle->buttonEntries[i]);
    }
    vehicle->takenButtons = 0;
}

namespace
{
// Calls fn with the owner and block of each block entry flagged 4 with the same asset: the vehicle's own,
// then those of each attached entity.
template <typename Fn>
void ForEachAssetBlock(Entity* vehicle, const AssetId* asset, Fn fn)
{
    auto visit = [&](Entity* owner) {
        VehicleBlockEntry* const end = owner->blocksEnd;
        for (VehicleBlockEntry* entry = owner->blocks; entry < end; ++entry)
        {
            if ((entry->flags & 4) && Movie_SameAsset(asset, &entry->block->asset))
                fn(owner, entry->block);
        }
    };
    visit(vehicle);
    Entity** const end = vehicle->attachedEnd;
    for (Entity** it = vehicle->attached; it < end; ++it)
        visit(*it);
}
} // namespace

// 0x8223F950
bool Vehicle_GetButtonAsset(const Entity* vehicle, uint32_t button, AssetId* asset, uint32_t* entry)
{
    int32_t index;
    switch (button)
    {
    case 0x1000: index = 0; break;
    case 0x2000: index = 1; break;
    case 0x4000: index = 2; break;
    default: index = -1; break;
    }
    if (index < 0 || !(vehicle->takenButtons & button))
    {
        *asset = 0;
        return false;
    }
    *asset = vehicle->buttonAssets[index];
    *entry = vehicle->buttonEntries[index];
    return true;
}

// 0x825D8778
uint32_t Vehicle_GetButtonsOfAsset(const Entity* vehicle, const AssetId* asset, uint32_t entry)
{
    uint32_t flags = 0;
    for (uint32_t i = 0; i < 3; ++i)
    {
        const uint32_t flag = 0x1000u << i;
        if ((vehicle->takenButtons & flag) && entry == vehicle->buttonEntries[i] && Movie_SameAsset(asset, &vehicle->buttonAssets[i]))
            flags |= flag;
    }
    return flags;
}

// 0x825D8088. An entry past the block's count goes to its first.
void Vehicle_AssignButtons(Entity* vehicle, const AssetId* asset, uint32_t mask, uint32_t entry,
                                           int32_t replace)
{
    bool found = false;
    ForEachAssetBlock(vehicle, asset, [&](Entity*, VehicleBlock* block) {
        if (replace)
            block->buttonEntries[entry].buttons = mask;
        else if (entry < block->buttonEntryCount)
            block->buttonEntries[entry].buttons |= mask;
        else
            block->buttonEntries[0].buttons |= mask;
        found = true;
    });
    if (!found)
        return;
    vehicle->takenButtons |= mask;
    for (uint32_t i = 0; i < 3; ++i)
    {
        if (mask & (0x1000u << i))
        {
            vehicle->buttonEntries[i] = entry;
            vehicle->buttonAssets[i] = *asset;
        }
    }
    vehicle->lockedButtons |= mask;
}

// 0x825D8230
void Vehicle_UnassignButtons(Entity* vehicle, const AssetId* asset, uint32_t mask, uint32_t entry)
{
    ForEachAssetBlock(vehicle, asset, [&](Entity* owner, VehicleBlock* block) {
        uint32_t& bits = block->buttonEntries[entry].buttons;
        if (!(bits & mask))
            return;
        bits &= ~mask;
        vehicleBlock_StopFireEntry(block, owner, static_cast<int32_t>(entry));
    });
    for (uint32_t i = 0; i < 3; ++i)
    {
        const uint32_t flag = 0x1000u << i;
        if (Movie_SameAsset(&vehicle->buttonAssets[i], asset) && (mask & flag))
            vehicle->takenButtons &= ~flag;
    }
}

// 0x825D8480. An entry with no matching flag takes its own bits the vehicle hasn't flagged, then its fallback
// bits, then the first free flag.
void Vehicle_GiveBlockButtons(Entity* vehicle, VehicleBlock* block)
{
    if (!block->hasButton)
        return;
    const int32_t count = static_cast<int32_t>(block->buttonEntryCount);
    bool changed = false;
    for (int32_t i = 0; i < count; ++i)
    {
        const uint32_t entry = static_cast<uint32_t>(i);
        if (const uint32_t flags = Vehicle_GetButtonsOfAsset(vehicle, &block->asset, entry))
        {
            (entry < block->buttonEntryCount ? block->buttonEntries[entry] : block->buttonEntries[0]).buttons |= flags;
            continue;
        }
        const uint32_t taken = vehicle->takenButtons;
        uint32_t mask = ~taken & block->buttonEntries[entry].buttons;
        if (!mask)
            mask = block->buttonEntries[entry].defaultButtons & ~taken;
        if (!mask)
        {
            if (!(taken & 0x1000))
                mask = 0x1000;
            else if (!(taken & 0x2000))
                mask = 0x2000;
            else if (!(taken & 0x4000))
                mask = 0x4000;
            else
                continue;
        }
        Vehicle_AssignButtons(vehicle, &block->asset, mask, entry, 1);
        changed = true;
    }
    if (!changed)
        return;
    if (Entity* const driver = Vehicle_GetDriverSeatRider(vehicle))
        IngameView_UpdateFaceButtonMenu(driver);
}

// 0x825D85A0. As the block leaves, unless a flag-4 block of the same asset stays (on it or an attached one), the
// vehicle drops its entries' bits; with no editor holding it, the freed 0x1000 to 0x4000 go to unflagged entries.
void Vehicle_TakeBlockButtons(Entity* vehicle, VehicleBlock* block)
{
    constexpr uint32_t kFlagged = 4;
    if (!block->hasButton)
        return;
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if ((entry->flags & kFlagged) && Movie_SameAsset(&block->asset, &entry->block->asset))
            return;
    }
    for (Entity* const* other = vehicle->attached; other < vehicle->attachedEnd; ++other)
    {
        for (const VehicleBlockEntry* entry = (*other)->blocks; entry < (*other)->blocksEnd; ++entry)
        {
            if ((entry->flags & kFlagged) && Movie_SameAsset(&block->asset, &entry->block->asset))
                return;
        }
    }
    for (uint32_t i = 0; i < block->buttonEntryCount; ++i)
    {
        uint32_t freed = block->buttonEntries[i].buttons;
        vehicle->takenButtons &= ~freed;
        if (vehicle->editorCount > 0 || vehicle->isPickedUp)
            continue;
        for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd && freed; ++entry)
        {
            if (!(entry->flags & kFlagged))
                continue;
            VehicleBlock* const other = entry->block;
            const int32_t entries = static_cast<int32_t>(other->buttonEntryCount);
            for (int32_t j = 0; j < entries; ++j)
            {
                const uint32_t index = static_cast<uint32_t>(j);
                if (Vehicle_GetButtonsOfAsset(vehicle, &other->asset, index))
                    continue;
                uint32_t mask = 0;
                for (const uint32_t flag : {0x1000u, 0x2000u, 0x4000u})
                {
                    if (freed & flag)
                    {
                        mask = flag;
                        break;
                    }
                }
                if (!mask)
                    continue;
                freed &= ~mask;
                Vehicle_AssignButtons(vehicle, &other->asset, mask, index, 1);
            }
        }
    }
    if (Entity* const driver = Vehicle_GetDriverSeatRider(vehicle))
        IngameView_UpdateFaceButtonMenu(driver);
}

// 0x8254E518. The grid position's signed parts packed 11:10:11 from the top, and the block's angles as a
// normalized rotation.
void VehicleBlueprintBlock_GetPlacement(const VehicleBlueprintBlock* block, uint32_t* position, Vec4* turn)
{
    *position = PackedGridPos_Make(static_cast<int8_t>(block->cell[0]), static_cast<int8_t>(block->cell[1]),
                                   static_cast<int8_t>(block->cell[2]));
    *turn = Quat_Normalize(Quat_FromEuler(block->angles));
}

// 0x822D6250. The sections follow the flag word, each there when its bit is set; sections 1 to 3 are sized by the
// count they start with.
const uint32_t* CellsAsset_GetSection(const uint32_t* data, int32_t section)
{
    const uint32_t flags = data[0];
    if (!((1u << section) & flags))
        return nullptr;
    const auto* found = reinterpret_cast<const uint8_t*>(data + 1);
    for (int32_t i = 1; i < section; ++i)
    {
        if (!((1u << i) & flags))
            continue;
        const auto count = *reinterpret_cast<const int32_t*>(found);
        int32_t size = 0;
        if (i == 1)
            size = 12 * count + 40;
        else if (i == 2)
            size = 40 * count + 8;
        else if (i == 3)
            size = 204 * count + 12;
        found += size;
    }
    return reinterpret_cast<const uint32_t*>(found);
}

// 0x8254DE18. Each block's cell bounds, from its asset's section 1, turned and moved to its place; the size takes
// in the origin. A block asset without the data keeps the bounds of the block before (uninitialised on the Xbox).
uint32_t VehicleBlueprintBlock_GetGridSize(const VehicleBlueprintBlock* blocks, int32_t count)
{
    constexpr uint32_t kOffsetBlockId = 0x88;    // the block asset's own id, set here
    constexpr uint32_t kOffsetBlockUnk8C = 0x8C; // cleared here
    constexpr uint32_t kOffsetCells = 0x12C;     // the id of the asset with the cell bounds
    constexpr int32_t kBoundsSection = 1;
    if (!count)
        return PackedGridPos_Make(1, 1, 1);
    uint32_t min = 0;
    uint32_t max = 0;
    uint32_t low = 0;
    uint32_t high = 0;
    for (int32_t i = 0; i < count; ++i)
    {
        const VehicleBlueprintBlock* const block = &blocks[i];
        const uint32_t position = PackedGridPos_Make(
            static_cast<int8_t>(block->cell[0]), static_cast<int8_t>(block->cell[1]),
            static_cast<int8_t>(block->cell[2]));
        auto* const asset = static_cast<uint8_t*>(Asset_Get(&block->asset, 0));
        if (!asset)
            continue;
        std::memset(asset + kOffsetBlockUnk8C, 0, sizeof(uint32_t));
        std::memcpy(asset + kOffsetBlockId, &block->asset, sizeof(AssetId));
        AssetId cells;
        std::memcpy(&cells, asset + kOffsetCells, sizeof(cells));
        if (cells)
        {
            void* const data = Asset_Get(reinterpret_cast<const AssetId*>(asset + kOffsetCells), 1);
            const auto* const bounds = reinterpret_cast<const int32_t*>(
                CellsAsset_GetSection(static_cast<const uint32_t*>(data), kBoundsSection));
            low = PackedGridPos_Make(bounds[1], bounds[2], bounds[3]);
            high = PackedGridPos_Make(bounds[4], bounds[5], bounds[6]);
            Asset_Release(data);
        }
        const Vec4 turn = Quat_Normalize(Quat_FromEuler(block->angles));
        PackedGridPos_Rotate(&low, &turn, &low);
        PackedGridPos_Rotate(&high, &turn, &high);
        low = PackedGridPos_Add(low, position);
        high = PackedGridPos_Add(high, position);
        PackedGridPos_Min(&min, &min, &low);
        PackedGridPos_Min(&min, &min, &high);
        PackedGridPos_Max(&max, &max, &low);
        PackedGridPos_Max(&max, &max, &high);
        Asset_Release(asset);
    }
    return PackedGridPos_Add(PackedGridPos_Sub(max, min), PackedGridPos_Make(1, 1, 1));
}

// 0x8254B988
Entity* Vehicle_GetDriverSeatRider(const Entity* vehicle)
{
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->kind == 2)
            return part->block ? part->block->firstRider : nullptr;
    }
    return nullptr;
}

// 0x825F6D48. Lets the vehicle's physics go: its action, its breakable constraint, its blocks' parts (RemovePhysics),
// then its body, resetting probe first, and its collision shape.
void Vehicle_ReleasePhysics(Entity* vehicle, GameWorld* world)
{
    auto* const owner = reinterpret_cast<GameWorld*>(vehicle->world);
    if (vehicle->specospyAction)
    {
        WorldPhysics_RemoveAction(&owner->physics, vehicle->specospyAction);
        HavokReferencedObject_RemoveReference(vehicle->specospyAction);
        vehicle->specospyAction = nullptr;
    }
    Vehicle_DestroyBreakableConstraint(vehicle, world);
    Vehicle_ReleasePhysicsParts(vehicle, world);
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        reinterpret_cast<VehicleBlockClass*>(entry->block)->RemovePhysics(vehicle);
    if (void* const body = vehicle->rigidBody)
    {
        Entity_RemoveFromPhysics(vehicle);
        if (vehicle->probe)
            vehicle->probe->Reset();
        hkReferencedObject_removeReference(body);
        vehicle->rigidBody = nullptr;
    }
    Vehicle_ReleaseCollisionShape(vehicle);
}

// 0x825F8108. Takes the breakable constraint out of the world's hkpWorld, then drops its three parts.
void Vehicle_DestroyBreakableConstraint(Entity* vehicle, GameWorld* world)
{
    if (!vehicle->rigidBody || !vehicle->breakableConstraint)
        return;
    if (HavokConstraint_Owner(vehicle->breakableConstraint))
    {
        int32_t result;
        hkpWorld_RemoveConstraint(&result, world->physics.havokWorld, vehicle->breakableConstraint);
    }
    HavokReferencedObject_RemoveReference(vehicle->breakableConstraint);
    vehicle->breakableConstraint = nullptr;
    HavokReferencedObject_RemoveReference(vehicle->breakableData);
    vehicle->breakableData = nullptr;
    HavokReferencedObject_RemoveReference(vehicle->constraintData);
    vehicle->constraintData = nullptr;
}

// 0x825DA450
void Vehicle_ReleaseCollisionShape(Entity* vehicle)
{
    if (vehicle->moppTreeShape)
    {
        HavokReferencedObject_RemoveReference(vehicle->moppTreeShape);
        HavokReferencedObject_RemoveReference(vehicle->moppCode);
        vehicle->moppTreeShape = nullptr;
        vehicle->moppCode = nullptr;
    }
    if (vehicle->listShape)
    {
        HavokReferencedObject_RemoveReference(vehicle->listShape);
        vehicle->listShape = nullptr;
    }
    vehicle->shape = nullptr;
}

// 0x8229EDF8. Takes the entity's body, action and powered chain out of its world's physics.
void Entity_RemoveFromPhysics(Entity* entity)
{
    constexpr uint8_t kCharacterMotion = 9; // hkpMotion::MOTION_CHARACTER
    auto* const world = reinterpret_cast<GameWorld*>(entity->world);
    CollisionInfo_DetachFromBody(&entity->collisionInfo, entity->rigidBody, world);
    Entity_RemovePartsFromPhysics(entity);
    if (HavokReferencedObject* const action = entity->actuator)
    {
        WorldPhysics_RemoveAction(&world->physics, action);
        HavokReferencedObject_RemoveReference(action);
        entity->actuator = nullptr;
    }
    Entity_StopProbe(entity);
    void* const body = entity->rigidBody;
    if (body && HavokEntity_MotionType(body) != kCharacterMotion && HavokEntity_World(body))
        WorldPhysics_RemoveBody(&world->physics, world, body, 1);
    if (EntityRagdoll* const chain = entity->ragdoll)
    {
        void* const physics = world->physics.havokWorld;
        hkpPoweredChainMapper_RemoveConstraintsFromWorld(physics, chain->poweredChain);
        for (int32_t i = static_cast<int32_t>(chain->ragdoll->entryCount) - 1; i >= 0; --i)
        {
            int32_t result;
            hkpWorld_RemoveEntity(&result, physics, chain->bodies[i].rigidBody);
        }
    }
}

// 0x822ACE30. Takes the entity's second action (probeAction) out of its world and lets it go.
void Entity_StopProbe(Entity* entity)
{
    HavokReferencedObject* const action = entity->probeAction;
    if (!action)
        return;
    WorldPhysics_RemoveAction(&reinterpret_cast<GameWorld*>(entity->world)->physics, action);
    HavokReferencedObject_RemoveReference(entity->probeAction);
    entity->probeAction = nullptr;
}

namespace
{
constexpr uint32_t kPropertyBreakablePart = 0x2001; // the body property that ties an MovingPart to its navigation
}

// 0x8234A040. Takes the part's agent out of its navigation's obstacle set if it's in it.
void MovingPart_LeaveObstacleSet(MovingPart* entry)
{
    Navigation* const owner = entry->navigation ? entry->navigation->navigation : nullptr;
    if (!owner || !owner->holder || !owner->holder->agent)
        return;
    PathEngineObstacleSet* const set = owner->holder->obstacleSet;
    PathEngineAgent* const agent = owner->holder->agent;
    if (set && PathEngineObstacleSet_HasAgent(set, agent))
        PathEngineObstacleSet_RemoveAgent(set, agent);
}

// 0x8234A118. Adds the part's agent to its navigation's obstacle set unless it's in it already.
void MovingPart_JoinObstacleSet(MovingPart* entry)
{
    Navigation* const owner = entry->navigation ? entry->navigation->navigation : nullptr;
    if (!owner || !owner->holder || !owner->holder->agent)
        return;
    PathEngineObstacleSet* const set = owner->holder->obstacleSet;
    PathEngineAgent* const agent = owner->holder->agent;
    if (set && !PathEngineObstacleSet_HasAgent(set, agent))
        PathEngineObstacleSet_AddAgent(set, agent);
}

// 0x823495D0. The entry leaves the world: its two actions go, probe's object is deleted, its body's collision info
// lets go, and a body with property 0x2001 runs 0x8234A118.
void MovingPart_OnBodyRemoved(MovingPart* entry, GameWorld* world)
{
    if (entry->actuator)
    {
        WorldPhysics_RemoveAction(&world->physics, entry->actuator);
        HavokReferencedObject_RemoveReference(entry->actuator);
        entry->actuator = nullptr;
    }
    if (entry->probe.probeAction)
    {
        WorldPhysics_RemoveAction(&entry->entity->world->physics, entry->probe.probeAction);
        HavokReferencedObject_RemoveReference(entry->probe.probeAction);
        entry->probe.probeAction = nullptr;
    }
    if (entry->probe.probe)
    {
        delete entry->probe.probe;
        entry->probe.probe = nullptr;
    }
    CollisionInfo_DetachFromBody(&entry->collisionInfo, entry->body, world);
    if (HavokEntity_HasProperty(entry->body, kPropertyBreakablePart))
        MovingPart_JoinObstacleSet(entry);
    entry->worldState = 0;
}

// 0x82351780. Takes all of the physics system out of the block's hkpWorld: constraints, actions, bodies, then its
// phantoms in one batch when none is null.
void WorldPhysics_RemovePhysicsSystem(HavokReferencedObject* system,
                                                            WorldPhysics* block, GameWorld* world)
{
    void* const physics = block->havokWorld;
    int32_t count = 0;
    void** const constraints = HavokPhysicsSystem_Constraints(system, &count);
    for (int32_t i = 0; i < count; ++i)
    {
        if (constraints[i])
        {
            int32_t result;
            hkpWorld_RemoveConstraint(&result, physics, constraints[i]);
        }
    }
    void** const actions = HavokPhysicsSystem_Actions(system, &count);
    for (int32_t i = 0; i < count; ++i)
    {
        if (actions[i])
            hkpWorld_RemoveAction(physics, actions[i]);
    }
    void** const bodies = HavokPhysicsSystem_Bodies(system, &count);
    for (int32_t i = 0; i < count; ++i)
    {
        if (bodies[i])
            WorldPhysics_RemoveBody(block, world, bodies[i], 1);
    }
    void** const phantoms = HavokPhysicsSystem_Phantoms(system, &count);
    bool allSet = true;
    for (int32_t i = 0; i < count && allSet; ++i)
        allSet = phantoms[i] != nullptr;
    if (allSet)
    {
        hkpWorld_RemovePhantomBatch(physics, phantoms, count);
        return;
    }
    for (int32_t i = 0; i < count; ++i)
    {
        if (phantoms[i])
            hkpWorld_RemovePhantom(physics, phantoms[i]);
    }
}

// 0x822AD8D0. Each movingParts entry leaves the world; each physics system fully in it goes at once, else its parts in
// it one by one, and is let go; each bodyParts part's body leaves and is let go, and its asset released.
void Entity_RemovePartsFromPhysics(Entity* entity)
{
    GameWorld* const world = entity->world;
    for (MovingPart* entry = entity->movingParts; entry < entity->movingPartsEnd; ++entry)
        MovingPart_OnBodyRemoved(entry, world);
    for (HavokReferencedObject** it = entity->physicsSystems; it < entity->physicsSystemsEnd; ++it)
    {
        HavokReferencedObject* const system = *it;
        int32_t bodyCount = 0;
        void** const bodies = HavokPhysicsSystem_Bodies(system, &bodyCount);
        int32_t constraintCount = 0;
        void** const constraints = HavokPhysicsSystem_Constraints(system, &constraintCount);
        bool partial = false;
        for (int32_t i = 0; i < bodyCount && !partial; ++i)
            partial = !HavokEntity_World(bodies[i]);
        for (int32_t i = 0; i < constraintCount && !partial; ++i)
        {
            void* const owner = HavokConstraint_Owner(constraints[i]);
            partial = !owner || !HavokConstraintOwner_World(owner);
        }
        if (!partial)
        {
            WorldPhysics_RemovePhysicsSystem(system, &world->physics, world);
        }
        else
        {
            for (int32_t i = 0; i < bodyCount; ++i)
            {
                if (HavokEntity_World(bodies[i]))
                    WorldPhysics_RemoveBody(&world->physics, world, bodies[i], 1);
            }
            for (int32_t i = 0; i < constraintCount; ++i)
            {
                void* const owner = HavokConstraint_Owner(constraints[i]);
                if (owner && HavokConstraintOwner_World(owner))
                {
                    int32_t result;
                    hkpWorld_RemoveConstraint(&result, t_threadContext.world, constraints[i]);
                }
            }
        }
        HavokReferencedObject_RemoveReference(system);
    }
    for (EntityBodyPart* part = entity->bodyParts; part < entity->bodyPartsEnd; ++part)
    {
        if (part->body)
        {
            if (HavokEntity_World(part->body))
                WorldPhysics_RemoveBody(&world->physics, world, part->body, 1);
            hkReferencedObject_removeReference(part->body);
            part->body = nullptr;
        }
        if (part->asset)
        {
            Asset_Release(part->asset);
            part->asset = nullptr;
        }
    }
}

namespace
{
uint32_t WithFlag(uint32_t flags, uint32_t flag, bool set)
{
    return set ? flags | flag : flags & ~flag;
}

constexpr int32_t kConstraintMemoryClass = 44;

// The constraint data a vehicle's breakable constraint wraps; vtable 0x8200474C, 0xD0 bytes on the Xbox.
// Its atoms: local transforms (type 2) at 0x10, an angular motor (type 18) at 0xA0, an angular limit (type 14) at 0xB4.
class VehicleConstraintData final : public physics::AngularDriveData
{
public:
    VehicleConstraintData();
    ~VehicleConstraintData() override;
    static void operator delete(void* p, std::size_t size);
    physics::AngularDrive Drive() const override; // port-only: the atoms' values, for the native joint
    void GetRuntimeInfo(int32_t unk, int32_t* out) override;
    void IsBuildJacobianCallbackRequired(bool* out) override;
    void GetConstraintInfo(void* info) override;

    uint8_t unk0C[4];
    uint16_t transformsType; // 0x10, the atom type, 2
    uint8_t unk12[0xE];
    Vec4 bodyAxes[3];       // 0x20, the body's side: rotation rows
    Vec4 bodyPivot;         // 0x50, and the pivot, from the vehicle's driveSummary.wheelCenter
    Vec4 otherAxes[3];      // 0x60, the other side's rows, set by Vehicle_AimBreakableConstraint
    Vec4 otherPivot;        // 0x90
    uint16_t motorType;     // 0xA0, the atom type, 18
    uint8_t motorIsEnabled; // 0xA2, set while the motor runs
    uint8_t motorAxis;      // 0xA3
    uint16_t initialisedOffset;         // 0xA4
    uint16_t previousTargetAngleOffset;         // 0xA6
    uint16_t angLimitSolverResultOffset;         // 0xA8
    uint8_t unkAA[2];
    float targetAngle;            // 0xAC, the motor's target angle
    HavokReferencedObject* motor; // 0xB0, the motor
    uint16_t limitType;     // 0xB4, the atom type, 14
    uint8_t limitIsEnabled; // 0xB6
    uint8_t limitAxis;      // 0xB7
    float minAngle;         // 0xB8, the lowest angle
    float maxAngle;         // 0xBC, the highest
    float limitTauFactor;   // 0xC0
    uint8_t unkC4[0xC];
};

// 0x823454A0
VehicleConstraintData::VehicleConstraintData()
{
    referenceCount = 1;
    transformsType = 2;
    bodyAxes[0] = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
    bodyAxes[1] = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    bodyAxes[2] = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    bodyPivot = Vec4{};
    otherAxes[0] = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
    otherAxes[1] = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    otherAxes[2] = Vec4{0.0f, 0.0f, 1.0f, 0.0f};
    otherPivot = Vec4{};
    motorType = 18;
    motorIsEnabled = 0;
    initialisedOffset = 16;
    previousTargetAngleOffset = 20;
    angLimitSolverResultOffset = 16;
    targetAngle = 0.0f;
    constexpr int32_t kMotorSize = 28;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kMotorSize, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kMotorSize;
    motor = hkpSpringDamperConstraintMotor_ctor(memory, 10000.0f, 500.0f, FLT_MAX);
    motorAxis = 2;
    limitType = 14;
    limitIsEnabled = 1;
    limitAxis = 2;
    minAngle = -1.0471976f;
    maxAngle = 1.0471976f;
    limitTauFactor = 1.0f;
}

// 0x823453E0
VehicleConstraintData::~VehicleConstraintData()
{
    if (motor)
    {
        HavokReferencedObject_RemoveReference(motor);
        motor = nullptr;
    }
}

// The deleting form of 0x823453E0 frees the chunk by its memSizeAndFlags, the size it was made with.
void VehicleConstraintData::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kConstraintMemoryClass);
}

physics::AngularDrive VehicleConstraintData::Drive() const
{
    return physics::AngularDrive{Matrix44{{bodyAxes[0], bodyAxes[1], bodyAxes[2], bodyPivot}},
                                 Matrix44{{otherAxes[0], otherAxes[1], otherAxes[2], otherPivot}},
                                 motorIsEnabled != 0,
                                 targetAngle,
                                 static_cast<const physics::ConstraintMotor*>(motor),
                                 physics::AxisLimit{limitIsEnabled != 0, minAngle, maxAngle, limitTauFactor}};
}

// 0x82345610
void VehicleConstraintData::GetRuntimeInfo(int32_t, int32_t* out)
{
    out[1] = 2;
    out[0] = 0x18;
}

// 0x82351580
void VehicleConstraintData::IsBuildJacobianCallbackRequired(bool* out)
{
    *out = false;
}

// 0x82345628. The atoms are 0xB4 bytes on the Xbox.
void VehicleConstraintData::GetConstraintInfo(void* info)
{
    hkpConstraintData_GetConstraintInfoFromAtoms(&transformsType, 0xB4, info);
}

// The first entry from this one on with isDriver set, or null.
const VehicleRiderPad* FirstSetEntry(const VehicleRiderPad* entry)
{
    while (entry && !entry->isDriver)
        entry = entry->next;
    return entry;
}

// Without evenIfSuspended, its rider's body must have neither flag and no time left; then Entity_IsGroupReleased decides.
bool EntryUsable(const VehicleRiderPad* entry, bool evenIfSuspended)
{
    if (!evenIfSuspended)
    {
        const ActorBody* const ac8 = entry->rider->body;
        if (ac8->noInputThisStep || ac8->noInputCount || ac8->noInputTime > 0.0f)
            return false;
    }
    return Entity_IsGroupReleased(entry->rider);
}

constexpr int32_t kShapeMemoryClass = 39;

// The list shape over a vehicle's blocks (vtable 0x82002B94, 0x80 bytes on the Xbox), with a value for each child.
class VehicleListShape final : public HavokListShape
{
public:
    VehicleListShape(HavokReferencedObject* const* shapes, const uint32_t* values, int32_t count);
    ~VehicleListShape() override;
    static void operator delete(void* p, std::size_t size);

    uint32_t* childValues = nullptr;      // 0x70, the values, an hkArray
    int32_t childValueCount = 0;          // 0x74, how many
    int32_t capacityAndFlags = INT32_MIN; // 0x78, the capacity and flags; the sign bit means no storage of its own
};

// 0x82350B20
VehicleListShape::VehicleListShape(HavokReferencedObject* const* shapes, const uint32_t* values, int32_t count)
    : HavokListShape(shapes, count)
{
    HavokRegisterVtable(this, &g_listShapeClass);
    for (int32_t i = 0; i < count; ++i)
    {
        if (childValueCount == (capacityAndFlags & 0x3FFFFFFF))
            hkArrayUtil__reserveMore(&childValues, sizeof(uint32_t));
        childValues[childValueCount++] = values[i];
    }
}

// 0x82350C60
VehicleListShape::~VehicleListShape()
{
    if (capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, childValues, 4 * capacityAndFlags, 23);
}

// 0x82350C00 is the deleting form, which frees the chunk by its memSizeAndFlags.
// 0x82350CD0 is its thunk from the shape container.
void VehicleListShape::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kShapeMemoryClass);
}
} // namespace

// 0x825F7F20. Holds the body to the world's fixed body (+0x24) through a breakable constraint once it has two or more
// blocks, then puts it in the world when Vehicle_CanAddBreakableConstraint allows; with wheelsAligned its motor turns on.
void Vehicle_CreateBreakableConstraint(Entity* vehicle, GameWorld* world)
{
    void* const body = vehicle->rigidBody;
    void* const physics = world->physics.havokWorld;
    if (!body || !physics || !(vehicle->vehicleState & 0x80))
        return;
    const uint8_t blocks = vehicle->wheelCount;
    if (blocks < 2 || vehicle->vehicleParts.carCount > 1 || (!vehicle->driveSummary.wheelsAligned && blocks <= 2))
        return;

    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(VehicleConstraintData), kConstraintMemoryClass);
    auto* const data = new (memory) VehicleConstraintData;
    data->memSizeAndFlags = sizeof(VehicleConstraintData);
    vehicle->constraintData = data;
    data->bodyPivot = vehicle->driveSummary.wheelCenter;

    constexpr int32_t kWrapperSize = 0x2C;
    void* const breakable = hkThreadMemory_allocateChunk(t_havokThreadMemory, kWrapperSize, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(breakable)->memSizeAndFlags = kWrapperSize;
    vehicle->breakableData = hkpBreakableConstraintData_ctor(breakable, data);
    HavokBreakableData_SetLimit(vehicle->breakableData, 1000000.0f, 0, 1);

    void* const instance = hkThreadMemory_allocateChunk(t_havokThreadMemory, kWrapperSize, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(instance)->memSizeAndFlags = kWrapperSize;
    HavokReferencedObject* const constraint =
        hkpConstraintInstance_ctor(instance, body, HavokWorld_FixedBody(physics), vehicle->breakableData, 1);
    vehicle->breakableConstraint = constraint;
    HavokConstraint_SetUserData(constraint, data->userData);
    vehicle->bodyUpAxis = HavokRigidBody_AxisY(body);
    Vehicle_AimBreakableConstraint(vehicle, body);
    if (Vehicle_CanAddBreakableConstraint(vehicle))
        hkpWorld_AddConstraint(t_threadContext.world, constraint);

    if (vehicle->driveSummary.wheelsAligned)
    {
        vehicle->vehicleState |= 0x200;
        HavokMotor_SetForceLimits(data->motor, -1000000.0f, 1000000.0f);
        data->motorIsEnabled = 1;
        if (float* const results = HavokConstraint_Results(constraint))
        {
            results[0] = 0.0f;
            results[1] = 0.0f;
        }
        data->targetAngle = 0.0f;
    }
}

// 0x825F82A8. Sets the constraint's other side from the body's z axis (+0x100): with vehicleState bit 0x200, square to
// the world axis nearest its y (+0xF0), the motor aimed by the steering, else to bodyUpAxis with tighter angle limits.
void Vehicle_AimBreakableConstraint(Entity* vehicle, void* body)
{
    auto* const data = static_cast<VehicleConstraintData*>(vehicle->constraintData);
    const Vec4 forward = HavokRigidBody_AxisZ(body);
    Vec4 side;
    Vec4 up;
    if (vehicle->vehicleState & 0x200)
    {
        const Vec4 axis = Vec3_FindNearestWorldAxis(HavokRigidBody_AxisY(body));
        side = Vec3_Normalize(Vec3_Cross(forward, axis));
        up = Vec3_Normalize(Vec3_Cross(side, forward));
        bool ridden = vehicle->disabledCount > 0;
        for (Entity** rider = vehicle->attached; rider < vehicle->attachedEnd && !ridden; ++rider)
            ridden = (*rider)->disabledCount > 0;
        const VehicleDriverPad* const steering = ridden ? nullptr : Vehicle_GetDriverPad(vehicle, true);
        float target = 0.0f;
        if (steering)
        {
            float values[2] = {0.0f, 0.0f};
            const float angle = Vehicle_GetSteeringAngleForSpeed(vehicle);
            Vehicle_GetStickInput(vehicle, steering, values);
            target = values[0] * angle;
        }
        data->targetAngle = target;
    }
    else
    {
        data->minAngle = -0.34906584f;
        data->maxAngle = 0.34906584f;
        data->limitTauFactor = 0.0099999998f;
        up = vehicle->bodyUpAxis;
        side = Vec3_Normalize(Vec3_Cross(forward, up));
    }
    data->otherAxes[0] = side;
    data->otherAxes[1] = up;
    data->otherAxes[2] = forward;
}

// 0x825F84C8. Keeps the body's y axis (+0xF0) in bodyUpAxis, then whether the breakable constraint may be in the world:
// that axis near upright, none of the blocking flags and states, and local or hasNetTransform clear.
bool Vehicle_CanAddBreakableConstraint(Entity* vehicle)
{
    const Vec4 up = HavokRigidBody_AxisY(vehicle->rigidBody);
    vehicle->bodyUpAxis = up;
    // The Xbox dots it with v40, taken as v72 (the y axis) like v40 | v72 elsewhere.
    if (!(up.y > 0.9f))
        return false;
    if ((vehicle->vehicleState & 0x40) || vehicle->isHeldByActuator || vehicle->isPickedUp || vehicle->editorCount > 0 ||
        vehicle->hasGyroscopePower || (vehicle->vehicleState & 0x400) || vehicle->isHeld)
        return false;
    const bool local = vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0;
    return local || !vehicle->hasNetTransform;
}

// 0x825F8220. In: when out of the world and Vehicle_CanAddBreakableConstraint allows, re-aimed and added. Out: removed while the
// world's physics.stepFinished is set.
void Vehicle_SetBreakableConstraintInWorld(Entity* vehicle, bool inWorld)
{
    HavokReferencedObject* const constraint = vehicle->breakableConstraint;
    if (!constraint)
        return;
    auto* const owner = reinterpret_cast<GameWorld*>(vehicle->world);
    const bool added = HavokConstraint_Owner(constraint) != nullptr;
    if (inWorld)
    {
        if (!added && Vehicle_CanAddBreakableConstraint(vehicle))
        {
            Vehicle_AimBreakableConstraint(vehicle, vehicle->rigidBody);
            hkpWorld_AddConstraint(owner->physics.havokWorld, constraint);
        }
    }
    else if (added && owner->physics.stepFinished)
    {
        int32_t result;
        hkpWorld_RemoveConstraint(&result, owner->physics.havokWorld, constraint);
    }
}

// 0x825F7970. Its breakable constraint's step: it goes in the world and out, mends once upright again, and while whole
// its other side follows the body, bodyUpAxis closing on the body's own up.
void Vehicle_StepBreakableConstraint(Entity* vehicle, float dt)
{
    constexpr uint32_t kVehicleInFlight = 0x400;
    constexpr uint32_t kStabiliserInWorld = 0x100000;
    const float upright = Math_PolynomialCos(20.0f); // in radians, as the Xbox has it
    const bool remote = !vehicle_core::IsLocal(vehicle) && vehicle->hasNetTransform;
    const bool held = (vehicle->vehicleState & kVehicleInFlight) || vehicle->isPickedUp || vehicle->editorCount > 0 || remote;
    if (held && (vehicle->vehicleState & kStabiliserInWorld))
    {
        vehicle->vehicleState &= ~kStabiliserInWorld;
        Vehicle_ApplyPhysicsRunFlags(vehicle);
        return;
    }
    if (!held && !vehicle->isHeldByActuator && !(vehicle->vehicleState & kStabiliserInWorld))
    {
        vehicle->vehicleState |= kStabiliserInWorld;
        Vehicle_ApplyPhysicsRunFlags(vehicle);
    }

    auto* const world = reinterpret_cast<GameWorld*>(vehicle->world);
    HavokReferencedObject* const constraint = vehicle->breakableConstraint;
    if (vehicle->hasGyroscopePower)
    {
        if (constraint && HavokConstraint_Owner(constraint) && world->physics.stepFinished)
        {
            int32_t result;
            hkpWorld_RemoveConstraint(&result, world->physics.havokWorld, constraint);
        }
        return;
    }
    auto* const data = static_cast<VehicleConstraintData*>(vehicle->constraintData);
    if (!data || !HavokConstraint_Owner(constraint))
    {
        if (constraint && !HavokConstraint_Owner(constraint) && Vehicle_CanAddBreakableConstraint(vehicle))
        {
            Vehicle_AimBreakableConstraint(vehicle, vehicle->rigidBody);
            hkpWorld_AddConstraint(world->physics.havokWorld, constraint);
        }
        return;
    }

    void* const body = vehicle->rigidBody;
    const Vec4 forward = HavokRigidBody_AxisZ(body);
    const Vec4 bodyUp = HavokRigidBody_AxisY(body);
    if (HavokBreakableConstraint_RuntimeByte(constraint, vehicle->breakableData))
    {
        // The Xbox dots it with v40, taken as v72 (the y axis) like v40 | v72 elsewhere.
        if (!(bodyUp.y > upright))
            return;
        HavokBreakableConstraint_SetRuntimeByte(constraint, vehicle->breakableData, 0);
        const Vec4 side = Vec3_Normalize(Vec3_Cross(forward, Vec4{0.0f, 1.0f, 0.0f, 0.0f}));
        data->otherAxes[0] = side;
        data->otherAxes[1] = Vec3_Normalize(Vec3_Cross(side, forward));
        data->otherAxes[2] = forward;
        data->targetAngle = 0.0f;
        return;
    }

    data->otherPivot = HavokRigidBody_Transform(body).r[3];
    Vec4 side;
    if (vehicle->vehicleState & 0x200)
    {
        side = Vec3_Normalize(Vec3_Cross(forward, Vec3_FindNearestWorldAxis(bodyUp)));
        const bool frozen =
            vehicle->disabledCount > 0 || std::any_of(vehicle->attached, vehicle->attachedEnd,
                                                [](const Entity* attached) { return attached->disabledCount > 0; });
        float target = 0.0f;
        if (const VehicleDriverPad* const steering = frozen ? nullptr : Vehicle_GetDriverPad(vehicle, true))
        {
            float values[2] = {0.0f, 0.0f};
            const float angle = Vehicle_GetSteeringAngleForSpeed(vehicle);
            Vehicle_GetStickInput(vehicle, steering, values);
            target = values[0] * angle;
        }
        data->targetAngle = target;
        const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
        HavokMotor_SetStiffnessAndDamping(data->motor, mass * 100.0f, mass * 50.0f);
    }
    else
    {
        data->minAngle = -0.34906584f;
        data->maxAngle = 0.34906584f;
        data->limitTauFactor = 0.0099999998f;
        const float t = dt * 3.0f;
        const Vec4& kept = vehicle->bodyUpAxis;
        const Vec4 up = Vec3_Normalize(Vec4{(bodyUp.x - kept.x) * t + kept.x, (bodyUp.y - kept.y) * t + kept.y,
                                            (bodyUp.z - kept.z) * t + kept.z, (bodyUp.w - kept.w) * t + kept.w});
        vehicle->bodyUpAxis = up;
        side = Vec3_Normalize(Vec3_Cross(forward, up));
    }
    data->otherAxes[0] = side;
    data->otherAxes[1] = Vec3_Normalize(Vec3_Cross(side, forward));
    data->otherAxes[2] = forward;
}

// 0x825F85C0. The one of the six world axes nearest the given one; the later wins a tie.
Vec4 Vec3_FindNearestWorldAxis(const Vec4& axis)
{
    static const Vec4 kAxes[6] = {{0.0f, 1.0f, 0.0f, 0.0f},  {0.0f, -1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f},
                                  {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},  {0.0f, 0.0f, -1.0f, 0.0f}};
    float best = 0.0f;                                                      // v45 | v77, taken as 0
    Vec4 found{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v40 | v72, taken as v72
    for (const Vec4& candidate : kAxes)
    {
        const float dot = candidate.x * axis.x + candidate.y * axis.y + candidate.z * axis.z;
        if (dot >= best)
        {
            best = dot;
            found = candidate;
        }
    }
    return found;
}

// 0x822427E8. The average of its parts' speeds, else its body's speed in miles an hour, else 0.
float Vehicle_GetSpeedMph(const Entity* vehicle)
{
    const EntityAvatarVehicleState* const parts = &vehicle->vehicleParts;
    if (parts->carCount)
    {
        float total = 0.0f;
        for (uint32_t i = 0; i < parts->carCount; ++i)
            total += parts->cars[i]->CalcMPH();
        return total / static_cast<float>(parts->carCount);
    }
    if (!vehicle->rigidBody)
        return 0.0f;
    const Vec4 velocity = HavokRigidBody_LinearVelocity(vehicle->rigidBody);
    return std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z) * 2.2369974f;
}

// 0x825DC2F0. The steering angle for its speed: 1 degree up to steeringSpeeds[0], then up to 30 across the later ones.
float Vehicle_GetSteeringAngleForSpeed(const Entity* vehicle)
{
    static constexpr float kAngles[5] = {0.017453292f, 0.52359879f, 0.52359879f, 0.52359879f, 0.52359879f};
    const float speed = Vehicle_GetSpeedMph(vehicle);
    if (!(speed > vehicle->steeringSpeeds[0]))
        return kAngles[0];
    for (int32_t i = 1; i < 5; ++i)
    {
        if (speed < vehicle->steeringSpeeds[i])
            return Math_Remap(speed, vehicle->steeringSpeeds[i - 1], vehicle->steeringSpeeds[i], kAngles[i - 1], kAngles[i]);
    }
    return kAngles[4];
}

// 0x825DC418. The left stick of the entry's latest sample, turned round while the vehicle's isStickReversed is set.
void Vehicle_GetStickInput(const Entity* vehicle, const VehicleDriverPad* entry, float* out)
{
    const VehicleDriverPadSample& item = entry->samples[entry->latestIndex];
    out[0] = item.leftStick[0];
    out[1] = item.leftStick[1];
    if (vehicle->isStickReversed)
    {
        out[0] = -out[0];
        out[1] = -out[1];
    }
}

// 0x822012A8. Whether the world's group for the entity (as EntityGroupPauses_SendToGroups picks it) is clear and has no
// time left.
bool Entity_IsGroupReleased(const Entity* entity)
{
    const uint8_t kind = entity->entityKind;
    int32_t group = 0;
    if (kind == 2 || Entity_IsLocalHumanPlayer(entity))
        group = 1;
    else if (kind == 4)
        group = 2;
    else if (kind == 5)
        group = 3;
    const auto* const world = reinterpret_cast<const GameWorld*>(entity->world);
    return !world->holds.holdCounts[group] && world->holds.releaseTimers[group] <= 0.0f;
}

// 0x8227D588. The entity's pad, while its group is clear and its body takes input; else null.
WorldPad* Entity_GetUsablePad(const Entity* entity)
{
    if (!Entity_IsGroupReleased(entity))
        return nullptr;
    const ActorBody* const body = entity->body;
    if (body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f)
        return nullptr;
    return entity->pad;
}

// 0x82201350. The pad of the vehicle's first set riderPads entry, else of its riders' (attached), when usable.
VehicleDriverPad* Vehicle_GetDriverPad(const Entity* vehicle, bool evenIfSuspended)
{
    if (const VehicleRiderPad* const entry = FirstSetEntry(vehicle->riderPads); entry && EntryUsable(entry, evenIfSuspended))
        return entry->pad;
    for (Entity* const* rider = vehicle->attached; rider < vehicle->attachedEnd; ++rider)
    {
        if (const VehicleRiderPad* const entry = FirstSetEntry((*rider)->riderPads); entry && EntryUsable(entry, evenIfSuspended))
            return entry->pad;
    }
    return nullptr;
}

// 0x825F8690. Builds the collision shape, then, when its list has children, the body: mass from the block grid,
// its velocity, place and rotation; then the world gets it.
void Vehicle_BuildPhysicsBody(Entity* vehicle, GameWorld* world)
{
    constexpr uint8_t kMotionFixed = 7;
    vehicle->massParts.elementCount = 0;
    Vehicle_BuildCollisionShape(vehicle);
    auto* const list = static_cast<HavokListShape*>(vehicle->listShape);
    if (!list || !HavokListShape_ChildCount(list))
        return;
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->centreIsStale)
        VehicleBlockGrid_UpdateWeightedCentroid(grid);
    const float mass = grid->mass;
    HavokReferencedObject* const body = Vehicle_CreateRigidBody(vehicle, mass);
    vehicle->mass = mass;
    vehicle->rigidBody = body;
    HavokEntity_SetFrictionAndRestitution(body, vehicle->friction, vehicle->restitution);
    hkpWorldObject_AddProperty(body, 0x2009, 1);
    hkpWorldObject_AddProperty(body, 0x201D, 1);
    if (HavokEntity_MotionType(body) != kMotionFixed)
        HavokRigidBody_SetVelocities(body, vehicle->velocity, Vec4{}); // v45 | v77, taken as 0
    const Vec4 position = vehicle->position;
    const Vec4 rotation = vehicle->rotation;
    hkpRigidBody_setPositionAndRotation(body, &position, &rotation);
    WorldPhysics_AddBody(&world->physics, body, 0);
    vehicle->vehicleFlags |= 0x1000;
}

// 0x825DA220. Has every block add its shapes, then holds them in a list shape and, past five, a MOPP tree over it.
void Vehicle_BuildCollisionShape(Entity* vehicle)
{
    // The shapes are 4 bytes each on the Xbox.
    InlineArray_Init(&vehicle->newShapes, sizeof(HavokReferencedObject*), 1024, 0);
    InlineArray_Init(&vehicle->newShapeBlocks, sizeof(uint32_t), 1024, 0);
    InlineArray_Init(&vehicle->newShapeFlags, sizeof(int32_t), 1024, 0);
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        reinterpret_cast<VehicleBlockClass*>(entry->block)->AddShapes(vehicle);

    const uint32_t count = vehicle->newShapes.count;
    const LevelScript* const script = Level_CurrentScript();
    const bool isReplaying = script && script->isReplay;
    if (count)
    {
        // 0x80 bytes on the Xbox.
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(VehicleListShape), kShapeMemoryClass);
        auto* const list = new (memory)
            VehicleListShape(InlineArray_Begin<HavokReferencedObject*>(vehicle->newShapes),
                          InlineArray_Begin<uint32_t>(vehicle->newShapeBlocks), static_cast<int32_t>(count > 0x400 ? 0x400 : count));
        list->memSizeAndFlags = sizeof(VehicleListShape);
        vehicle->listShape = list;
        const int32_t* const flags = InlineArray_Begin<int32_t>(vehicle->newShapeFlags);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t filter = flags[i] ? (isReplaying ? 29 : 7) : 30;
            hkpListShape_setCollisionFilterInfo(list, static_cast<int32_t>(i), filter);
            HavokReferencedObject_RemoveReference(HavokListShape_ChildShape(list, static_cast<int32_t>(i)));
        }
        hkpListShape_recalcAabbExtents(list);
    }
    if (count > 5)
    {
        HavokMoppCompilerInput input;
        hkpMoppCompilerInput_ctor(&input);
        input.unk20 = 1;
        auto* const list = static_cast<HavokListShape*>(vehicle->listShape);
        vehicle->moppCode = hkpMoppUtility_buildCode(list ? HavokListShape_Container(list) : nullptr, &input, nullptr);
        constexpr int32_t kTreeSize = 0x40;
        void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kTreeSize, kShapeMemoryClass);
        static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kTreeSize;
        vehicle->moppTreeShape = hkpMoppBvTreeShape_ctor(memory, list, vehicle->moppCode);
    }
    else
    {
        vehicle->moppTreeShape = nullptr;
    }
    InlineArray_Free(&vehicle->newShapes);
    InlineArray_Free(&vehicle->newShapeBlocks);
    InlineArray_Free(&vehicle->newShapeFlags);
    vehicle->shape = vehicle->listShape;
}

// 0x825F87D0. The body over the tree shape (else the list) with the summed mass elements and the mass given; with
// noEditBlockCount blocks it's fixed, else its motion follows how even the inertia is.
HavokReferencedObject* Vehicle_CreateRigidBody(Entity* vehicle, float mass)
{
    VehicleMassParts* const parts = &vehicle->massParts;
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    float ratio = 0.0f; // unset on the Xbox when there's no mass
    VehicleMassParts_CombineProperties(parts, &parts->massProperties, &ratio);
    const LevelScript* const script = Level_CurrentScript();
    info.collisionFilterInfo = script && script->isReplay ? 29 : 7;
    info.shape = vehicle->moppTreeShape ? vehicle->moppTreeShape : vehicle->listShape;
    info.inertiaTensor[0] = parts->massProperties.inertiaTensor[0];
    info.inertiaTensor[1] = parts->massProperties.inertiaTensor[1];
    info.inertiaTensor[2] = parts->massProperties.inertiaTensor[2];
    info.centerOfMass = parts->massProperties.centerOfMass;
    info.mass = mass;
    info.contactCallbackDelay = 5;
    info.contactShapeKeyCount = 2;
    if (vehicle->noEditBlockCount)
    {
        info.motionType = 7;
        info.quality = 1;
    }
    else
    {
        if (ratio >= 0.002f)
        {
            info.motionType = 4;
        }
        else
        {
            info.motionType = 8;
            info.materialAndLimits[5] = 4.0f;
        }
        info.quality = 5;
    }
    constexpr int32_t kBodySize = 512;
    constexpr int32_t kBodyMemoryClass = 45;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBodySize;
    HavokReferencedObject* const body = hkpRigidBody_ctorWithCinfo(memory, &info);
    HavokEntity_SetUserData(body, vehicle);
    return body;
}

// 0x825F8930. Adds the mass elements up into out: volume, mass, centre of mass and each one's inertia moved there.
// ratio is the smallest of its diagonal over the largest; false with no mass.
bool VehicleMassParts_CombineProperties(const VehicleMassParts* parts, HavokMassProperties* out, float* ratio)
{
    Vec4 center{};
    float mass = 0.0f;
    float volume = 0.0f;
    for (int32_t i = 0; i < parts->elementCount; ++i)
    {
        const HavokMassElement& element = parts->elements[i];
        Vec4 position;
        hkVector4_setTransformedPos(&position, &element.transform, &element.properties.centerOfMass);
        const float part = element.properties.mass;
        mass += part;
        volume += element.properties.volume;
        center = Vec4{center.x + position.x * part, center.y + position.y * part, center.z + position.z * part,
                      center.w + position.w * part};
    }
    if (!(mass > 0.0f))
        return false;

    out->mass = mass;
    out->volume = volume;
    const float scale = 1.0f / mass;
    out->centerOfMass = Vec4{center.x * scale, center.y * scale, center.z * scale, center.w * scale};
    out->inertiaTensor[0] = Vec4{};
    out->inertiaTensor[1] = Vec4{};
    out->inertiaTensor[2] = Vec4{};
    for (int32_t i = 0; i < parts->elementCount; ++i)
    {
        const HavokMassElement& element = parts->elements[i];
        Vec4 inertia[3] = {element.properties.inertiaTensor[0], element.properties.inertiaTensor[1],
                           element.properties.inertiaTensor[2]};
        hkMatrix3_changeBasis(inertia, &element.transform);
        Vec4 position;
        hkVector4_setTransformedPos(&position, &element.transform, &element.properties.centerOfMass);
        const Vec4& com = out->centerOfMass;
        const float x = position.x - com.x;
        const float y = position.y - com.y;
        const float z = position.z - com.z;
        const float part = element.properties.mass;
        inertia[0].y = inertia[1].x = inertia[0].y - x * y * part;
        inertia[2].x = inertia[0].z = inertia[2].x - x * z * part;
        inertia[1].z = inertia[2].y = inertia[1].z - z * y * part;
        inertia[2].z += (x * x + y * y) * part;
        inertia[0].x += (y * y + z * z) * part;
        inertia[1].y += (x * x + z * z) * part;
        hkMatrix3_add(out->inertiaTensor, inertia);
    }

    const float a = std::fabs(out->inertiaTensor[0].x);
    const float b = std::fabs(out->inertiaTensor[1].y);
    const float c = std::fabs(out->inertiaTensor[2].z);
    float high = a - b >= 0.0f ? a : b;
    float low = a - b >= 0.0f ? b : a;
    high = high - c >= 0.0f ? high : c;
    low = low - c >= 0.0f ? c : low;
    *ratio = low / high;
    return true;
}

// 0x8225FD98
void HavokRigidBody_SetVelocities(void* body, const Vec4& linear, const Vec4& angular)
{
    const Vec4 linearCopy = linear;
    hkpRigidBody_setLinearVelocity(body, &linearCopy);
    const Vec4 angularCopy = angular;
    hkpRigidBody_setAngularVelocity(body, &angularCopy);
}

// 0x825F7620. Takes the entry out of the listeners of probeAction's probe; false when it isn't there.
bool Vehicle_RemoveProbeListener(Entity* vehicle, void* entry)
{
    if (!vehicle || !vehicle->probeAction)
        return false;
    RigidBodyProbe* const list = static_cast<HavokActionRigidBodyPhysics*>(vehicle->probeAction)->probe;
    if (!list)
        return false;
    for (int32_t i = 0; i < list->listenerCount; ++i)
    {
        if (list->listeners[i] != entry)
            continue;
        --list->listenerCount;
        for (int32_t j = i; j < list->listenerCount; ++j)
            list->listeners[j] = list->listeners[j + 1];
        return true;
    }
    return false;
}

namespace
{
// Inlined: an action still queued for removal just leaves the queue; otherwise it goes into the hkpWorld.
void AddAction(WorldPhysics* block, void* action)
{
    for (void** queued = InlineArray_Begin<void*>(block->actionsToRemove); queued < InlineArray_End<void*>(block->actionsToRemove);
         ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToRemove, queued);
            return;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, action);
}
} // namespace

// 0x8229F1C8. Gives the entity an Actuator on its body and puts it in the world, unless the body is outside one or
// of motion type 7.
void Entity_MakeActuator(Entity* vehicle)
{
    constexpr int32_t kActuatorMemoryClass = 41;
    constexpr uint8_t kMotionFixed = 7;
    auto* const world = reinterpret_cast<GameWorld*>(vehicle->world);
    void* const body = vehicle->rigidBody;
    if (!world || !body || !HavokEntity_World(body) || HavokEntity_MotionType(body) == kMotionFixed)
        return;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(Actuator), kActuatorMemoryClass);
    auto* const actuator = new (memory) Actuator(body);
    actuator->memSizeAndFlags = sizeof(Actuator);
    vehicle->actuator = actuator;
    AddAction(&world->physics, actuator);
}

// 0x825F6E48. Applies vehicleState's bits: 0x20000 to every car's isEnabled, 0x40000 to probeAction's isRunning,
// 0x80000 to the actuator, and 0x100000 to whether the breakable constraint is in the world.
void Vehicle_ApplyPhysicsRunFlags(Entity* vehicle)
{
    const uint32_t flags = vehicle->vehicleState;
    EntityAvatarVehicleState* const parts = &vehicle->vehicleParts;
    for (uint32_t i = 0; i < parts->carCount; ++i)
        parts->cars[i]->isEnabled = (flags >> 17) & 1;
    if (auto* const action = static_cast<HavokActionRigidBodyPhysics*>(vehicle->probeAction))
    {
        action->isRunning = (flags >> 18) & 1;
        action->name = action->isRunning ? "RigidBodyPhysics (ACTIVE)" : "RigidBodyPhysics (inactive)";
    }
    if (auto* const actuator = static_cast<Actuator*>(vehicle->actuator))
    {
        if (flags & 0x80000)
        {
            actuator->Activate();
            actuator->neverHolds = 1;
        }
        else
        {
            actuator->isActive = 0;
            actuator->cancelsGravityWhenOff = 0;
            actuator->neverHolds = 0;
            actuator->name = "Actuator (disabled)";
        }
    }
    Vehicle_SetBreakableConstraintInWorld(vehicle, (flags >> 20) & 1);
}

// 0x825DC580
void VehicleImpulseListener::AdjustForces(void* body, const Matrix44*, RigidBodyProbe* probe, float deltaTime)
{
    if (!isEnabled || !isOffGround)
        return;
    void* const motion = HavokEntity_Motion(body);
    Matrix44 inertia{};
    HavokMotion_GetInertiaLocal(motion, &inertia);
    Vec4 local;
    hkVector4_setMulMatrix3(&local, &inertia, &angularPush);
    const Matrix44 transform = HavokRigidBody_Transform(body);
    Vec4 angular;
    hkVector4_setRotatedDir(&angular, &transform, &local);
    angular = Vec4{angular.x * deltaTime, angular.y * deltaTime, angular.z * deltaTime, angular.w * deltaTime};
    RigidBodyProbe_AddAngularImpulse(probe, -5, &angular);

    const float mass = hkpRigidBody_getMass(motion);
    const Vec4 force{linearPush.x * mass, linearPush.y * mass, linearPush.z * mass, linearPush.w * mass};
    Vec4 linear;
    hkVector4_setRotatedDir(&linear, &transform, &force);
    linear.y = 0.0f;
    RigidBodyProbe_AddLinearImpulse(probe, 3, -5, &linear);
}

// 0x825F75C0. Adds the listener to probeAction's probe while it has fewer than 16; false when it doesn't.
bool Vehicle_AddProbeListener(Entity* vehicle, RigidBodyProbeListener* listener)
{
    if (!vehicle || !vehicle->probeAction)
        return false;
    RigidBodyProbe* const probe = static_cast<HavokActionRigidBodyPhysics*>(vehicle->probeAction)->probe;
    if (!probe || probe->listenerCount >= 16)
        return false;
    probe->listeners[probe->listenerCount++] = listener;
    return true;
}

// 0x825DC1D0. Starts the controllers, gives the vehicle its probeListener, then takes four of
// vehicleFixedParams' floats and clears airPitchStrength to airPushStrength.
void Vehicle_StartControllers(Entity* vehicle)
{
    for (VehicleController* const object : vehicle->controllers)
    {
        if (object)
            object->Start();
    }
    if (!vehicle->probeListener)
    {
        void* const memory = Mem_Alloc(sizeof(VehicleImpulseListener));
        vehicle->probeListener = memory ? new (memory) VehicleImpulseListener : nullptr;
    }
    if (vehicle->probeListener)
        Vehicle_AddProbeListener(vehicle, static_cast<VehicleImpulseListener*>(vehicle->probeListener));
    const auto* const owner = reinterpret_cast<const GameWorld*>(vehicle->world);
    const auto* const params = static_cast<const float*>(owner->level->vehicleParams.fixedParams);
    vehicle->baseAirPitchStrength = params[16];
    vehicle->baseAirRollStrength = params[15];
    vehicle->baseAirYawSpeed = params[17];
    vehicle->baseAirPushStrength = params[18];
    vehicle->airPitchStrength = 0.0f;
    vehicle->airRollStrength = 0.0f;
    vehicle->airYawSpeed = 0.0f;
    vehicle->airPushStrength = 0.0f;
}

// 0x825DC3A0
void Vehicle_SetControllersOff(Entity* vehicle, int32_t off)
{
    for (VehicleController* const object : vehicle->controllers)
    {
        if (object)
            object->SetEnabled(off == 0);
    }
    if (vehicle->probeListener)
        static_cast<VehicleImpulseListener*>(vehicle->probeListener)->isEnabled = off == 0;
    vehicle->areControllersOff = off;
}

// 0x825F7858. Links the probe's entries, flags (0x2000) the blocks of those with unmatched faces, gives the body its
// avatar probe (with makesProbe) and RigidBodyPhysics action, then sets the probe's scale from probeVolumeShare.
void Vehicle_StartBodyProbe(Entity* vehicle, VehicleBodyProbe* probe)
{
    probe->LinkFaces(); // the Xbox passes 1, which it doesn't read
    RigidBodyProbeEntry* const begin = InlineArray_Begin<RigidBodyProbeEntry>(probe->shapeEntries);
    RigidBodyProbeEntry* const end = InlineArray_End<RigidBodyProbeEntry>(probe->shapeEntries);
    if (begin && end)
    {
        for (const RigidBodyProbeEntry* entry = begin; entry < end; ++entry)
        {
            if (entry->id <= -1 || entry->openFaceCount <= 0)
                continue;
            for (VehicleBlockEntry* block = vehicle->blocks; block < vehicle->blocksEnd; ++block)
            {
                if (block->block->id == entry->id)
                {
                    block->block->flags |= 0x2000;
                    break;
                }
            }
            // The Xbox writes through null when no block matches.
        }
    }
    if (void* const body = vehicle->rigidBody)
    {
        if (vehicle->makesProbe)
            Entity_MakeProbe(vehicle, body, vehicle->sinks != 0, vehicle->probeDragLevel);
        Entity_StartProbe(vehicle, body);
    }
    Entity_SetProbeVolumeShare(vehicle, vehicle->probeVolumeShare);
}

// 0x825F6FC0. With a body, puts its parts into the world and makes the probe its blocks fill (EnterWorld). Sets
// averageBlockHealth, and maxHealth and health to the lesser of blockHealthTotal and blockGlobals[5] times the average.
void Vehicle_BuildPhysicsParts(Entity* vehicle, GameWorld* world)
{
    void* const body = vehicle->rigidBody;
    void* const physics = world->physics.havokWorld;
    EntityAvatarVehicleState* const parts = &vehicle->vehicleParts;
    if (body)
    {
        vehicle->blockHealthTotal = 0.0f;
        const int32_t count = Vehicle_BuildPhysicsFromBlocks(world, &world->level->vehicleParams, vehicle);
        parts->carCount = static_cast<uint32_t>(count);
        for (int32_t i = count - 1; i >= 0; --i)
        {
            VehicleCar* const part = parts->cars[i];
            vehicle->vehicleState |= 0x80;
            hkpWorld_AddPhantom(physics, part->wheelCollide->phantom);
            AddAction(&world->physics, part);
        }
        if (VehicleSpringArray* const last = parts->springs)
        {
            last->entity = body;
            hkReferencedObject_addReference(body);
            AddAction(&world->physics, last);
            WorldPhysics_AddPhantom(&world->physics, last->phantom, 0);
        }

        auto* const probe = new VehicleBodyProbe(static_cast<uint32_t>(vehicle->probeEntryCapacity),
                                              static_cast<uint32_t>(vehicle->probeFaceCapacity),
                                              static_cast<uint32_t>(vehicle->probeListCapacity));
        vehicle->probe = probe;
        vehicle->blockWeight = 0.0f;
        for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
            reinterpret_cast<VehicleBlockClass*>(entry->block)->EnterWorld(vehicle, world);
        Vehicle_StartBodyProbe(vehicle, probe);
        Vehicle_StartControllers(vehicle);
        if (!vehicle->actuator)
            Entity_MakeActuator(vehicle);
        if (auto* const actuator = static_cast<Actuator*>(vehicle->actuator))
            actuator->entity = body;
    }

    if (vehicle->editorCount <= 0 && !vehicle->isPickedUp)
        vehicle->vehicleState = (vehicle->vehicleState & ~0x1E0000u) | 0x160000;
    Vehicle_ApplyPhysicsRunFlags(vehicle);
    vehicle->averageBlockHealth = 0.0f;
    vehicle->isGridBoxStale = 1;
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    if (vehicle->blockGrid.blockCount)
    {
        if (vehicle->blockGrid.sizesAreStale)
            VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
        vehicle->averageBlockHealth =
            vehicle->blockHealthTotal / static_cast<float>(vehicle->blockGrid.blockCount);
    }
    const auto* const owner = reinterpret_cast<const GameWorld*>(vehicle->world);
    const float cap = owner->level->vehicleParams.blockGlobals[5] * vehicle->averageBlockHealth;
    const float health = cap - vehicle->blockHealthTotal >= 0.0f ? vehicle->blockHealthTotal : cap;
    vehicle->maxHealth = health;
    vehicle->health = health;
}

// 0x825F7290. Sets vehicleState's bits 0x20000 to 0x100000 from its physics and has the blocks with flag 2 leave the
// world, then takes its parts out of it and lets them go along with probe, probeAction and the two listeners.
void Vehicle_ReleasePhysicsParts(Entity* vehicle, GameWorld* world)
{
    void* const physics = world->physics.havokWorld;
    EntityAvatarVehicleState* const parts = &vehicle->vehicleParts;
    bool marked = false;
    for (uint32_t i = 0; i < parts->carCount && !marked; ++i)
        marked = parts->cars[i]->isEnabled != 0;
    vehicle->vehicleState = WithFlag(vehicle->vehicleState, 0x20000, marked);
    const auto* const action = static_cast<const HavokActionRigidBodyPhysics*>(vehicle->probeAction);
    vehicle->vehicleState = WithFlag(vehicle->vehicleState, 0x40000, action && action->isRunning);
    const auto* const actuator = static_cast<const Actuator*>(vehicle->actuator);
    vehicle->vehicleState = WithFlag(vehicle->vehicleState, 0x80000, actuator && actuator->isActive);
    vehicle->vehicleState =
        WithFlag(vehicle->vehicleState, 0x100000, vehicle->breakableConstraint && HavokConstraint_Owner(vehicle->breakableConstraint));
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (entry->flags & 2)
            reinterpret_cast<VehicleBlockClass*>(entry->block)->LeaveWorld(vehicle, world);
    }

    for (int32_t i = static_cast<int32_t>(parts->carCount) - 1; i >= 0; --i)
    {
        VehicleCar* const part = parts->cars[i];
        if (!part)
            continue;
        if (void* const phantom = part->wheelCollide->phantom)
            hkpWorld_RemovePhantom(physics, phantom);
        if (HavokAction_World(part))
            WorldPhysics_RemoveAction(&world->physics, part);
        HavokReferencedObject_RemoveReference(part);
        parts->cars[i] = nullptr;
    }
    if (VehicleSpringArray* const last = parts->springs)
    {
        if (HavokAction_World(last))
        {
            WorldPhysics_RemoveAction(&world->physics, last);
            WorldPhysics_RemovePhantom(&world->physics, last->phantom, 1);
            if (last->entity)
                HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(last->entity));
            last->springs.size = 0;
            last->entity = nullptr;
        }
        HavokReferencedObject_RemoveReference(last);
        parts->springs = nullptr;
    }
    Entity_StopProbe(vehicle);
    if (vehicle->probe)
    {
        delete vehicle->probe;
        vehicle->probe = nullptr;
    }
    for (VehicleController* const object : vehicle->controllers)
    {
        if (object)
            object->Stop();
    }
    // probeAction is already gone here, so Vehicle_RemoveProbeListener finds nothing.
    if (vehicle->probeListener)
    {
        Vehicle_RemoveProbeListener(vehicle, vehicle->probeListener);
        Mem_Free(vehicle->probeListener);
        vehicle->probeListener = nullptr;
    }
    if (vehicle->buoyancyListener)
    {
        Vehicle_RemoveProbeListener(vehicle, vehicle->buoyancyListener);
        Mem_Free(vehicle->buoyancyListener);
        vehicle->buoyancyListener = nullptr;
    }
    parts->carCount = 0;
}

// 0x825F6710
int32_t Vehicle_CountPlaces(const Entity* vehicle, int32_t kind, int32_t free, int32_t placeKind)
{
    constexpr int32_t kAnyKind = 1;
    struct Place
    {
        const void* used;
        int32_t kind;
        const Entity* rider;
        int32_t claim;
    };
    uint32_t count = 0;
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (kind != kAnyKind && part->kind != kind)
            continue;
        const VehicleSeat* const seat = part->block;
        if (!seat->firstPoint || (free && seat->firstRider))
            continue;
        const Place places[3] = {{seat->firstPoint, seat->firstKind, seat->firstRider, seat->firstClaims},
                                 {seat->secondPoint, seat->secondKind, seat->secondRider, seat->secondClaims},
                                 {seat->thirdPoint, seat->thirdKind, seat->thirdRider, seat->thirdClaims}};
        for (const Place& place : places)
        {
            if (place.used && (!free || (!place.rider && !place.claim)) && (!placeKind || place.kind == placeKind))
                ++count;
        }
    }
    if (free)
    {
        for (const VehicleRider* rider = InlineArray_Begin<VehicleRider>(vehicle->riders);
             rider < InlineArray_End<VehicleRider>(vehicle->riders); ++rider)
        {
            if (kind == kAnyKind || rider->blockKind == kind)
                --count;
        }
    }
    return static_cast<int32_t>(count) < 0 ? 0 : static_cast<int32_t>(count);
}

// 0x8223EBF0. Who sits in the vehicle's parts of the kind (1 for any), and in those of the attached entities.
int32_t Vehicle_CountRiders(const Entity* vehicle, int32_t kind)
{
    constexpr int32_t kAnyKind = 1;
    const auto occupants = [](const VehicleSeat* seat) {
        return (seat->firstRider ? 1 : 0) + (seat->secondRider ? 1 : 0) + (seat->thirdRider ? 1 : 0);
    };
    int32_t count = 0;
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (kind == kAnyKind || part->kind == kind)
            count += occupants(part->block);
    }
    for (Entity* const* other = vehicle->attached; other < vehicle->attachedEnd; ++other)
    {
        for (const VehiclePart* part = (*other)->parts; part < (*other)->partsEnd; ++part)
        {
            if (kind == kAnyKind || part->kind == kind)
                count += occupants(part->block);
        }
    }
    return count;
}

namespace
{
// A part of the vehicle with its first place empty, of the kind; a rider of kind 4 falls back on the last of kind 16.
VehicleSeat* FreeSeatFor(const Entity* vehicle, int32_t kind)
{
    VehicleSeat* fallback = nullptr;
    for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->block->firstRider)
            continue;
        if (part->kind == kind)
            return part->block;
        if (kind == 4 && part->kind == 16)
            fallback = part->block;
    }
    return fallback;
}
} // namespace

// 0x825F6848. The vehicle's riders move to the split vehicle when their seat went with it, or when only it has a
// free seat for them.
void Vehicle_MoveRidersToSplit(Entity* vehicle, Entity* split)
{
    for (uint32_t i = 0;
         InlineArray_Begin<VehicleRider>(vehicle->riders) + i < InlineArray_End<VehicleRider>(vehicle->riders); ++i)
    {
        VehicleRider* const rider = InlineArray_Begin<VehicleRider>(vehicle->riders) + i;
        const bool seatWent = rider->seat && rider->seat->vehicle == split;
        if (!seatWent && (FreeSeatFor(vehicle, rider->blockKind) || !FreeSeatFor(split, rider->blockKind)))
            continue;
        *static_cast<VehicleRider*>(InlineArray_Push(&split->riders)) = *rider;
        InlineArray_Remove(&vehicle->riders, rider);
        --i;
    }
}

Entity* BlueprintSpawner::SpawnIntoWorld()
{
    return BlueprintSpawner_Spawn(this);
}

// 0x82510098. qsort order for {index, value} pairs, the greatest value first.
int Sort_CompareFloatAt4Descending(const void* a, const void* b)
{
    float left;
    float right;
    std::memcpy(&left, static_cast<const uint8_t*>(a) + 4, sizeof(left));
    std::memcpy(&right, static_cast<const uint8_t*>(b) + 4, sizeof(right));
    if (left > right)
        return -1;
    return left < right ? 1 : 0;
}

namespace
{
// The level game's block limits (its blockLimits asset); only what the decompiled code uses.
struct BlockLimits
{
    uint8_t unk00[4];
    int32_t firstEntryOffset; // 0x04, the offset to the first BlockLimitEntry
    uint8_t unk08[0x40];
    int32_t limitsWeight;     // 0x48, set when minWeight and maxWeight apply
    float minWeight;          // 0x4C, the least value
    float maxWeight;          // 0x50, the most value; the blueprint's value less it is what's to be removed
    int32_t limitsBlockCount; // 0x54, set when minBlockCount and maxBlockCount apply
    int32_t minBlockCount;    // 0x58, the fewest blocks
    int32_t maxBlockCount;    // 0x5C, the most blocks kept
};

// A category's block limits, chained by offset; a zero isUsed ends the chain.
struct BlockLimitEntry
{
    int32_t isUsed;     // 0x00
    int32_t nextOffset; // 0x04, the offset to the next
    int32_t category;   // 0x08, the category
    int32_t minCount;   // 0x0C, the fewest, which 0x8250FD28 caps the category at
    int32_t maxCount;   // 0x10, the most
};

constexpr uint32_t kBlockAssetCategory = 0x98;
constexpr uint32_t kBlockAssetValue = 0x190;
constexpr int32_t kBlockCategories = 45;
constexpr int32_t kNoLimit = 0x7FFFFFFF;

// The block asset's value, 0 when it doesn't load.
float BlockValue(const VehicleBlueprintBlock* block)
{
    float value = 0.0f;
    if (void* const asset = Asset_Get(&block->asset, 1))
    {
        std::memcpy(&value, static_cast<const uint8_t*>(asset) + kBlockAssetValue, sizeof(value));
        Asset_Release(asset);
    }
    return value;
}

const BlockLimitEntry* NextLimit(const BlockLimitEntry* entry)
{
    const auto* const next = reinterpret_cast<const BlockLimitEntry*>(reinterpret_cast<const uint8_t*>(entry) +
                                                                       entry->nextOffset);
    return next->isUsed ? next : nullptr;
}
} // namespace

// 0x8250FB90. The Xbox passes the address of the level's world.
bool VehicleBlueprint_BreaksBlockLimits(WorldLevel* level, const VehicleBlueprint* blueprint, int32_t* under)
{
    *under = 0;
    const auto* const limits = static_cast<const BlockLimits*>(level->blockLimits);
    const int32_t count = blueprint->blockCount;
    if (!limits || !count)
        return false;
    auto breaks = [under](bool below, bool above) {
        if (below)
            *under = 1;
        return below || above;
    };
    if (limits->limitsWeight && breaks(blueprint->weight < limits->minWeight, blueprint->weight > limits->maxWeight))
        return true;
    if (limits->limitsBlockCount && breaks(count < limits->minBlockCount, count > limits->maxBlockCount))
        return true;

    int32_t categoryCounts[kBlockCategories] = {};
    for (int32_t i = 0; i < count; ++i)
    {
        const VehicleBlueprintBlock* const block = &blueprint->blocks[i];
        int32_t category;
        if (block->kindPlusOne)
        {
            category = block->kindPlusOne - 1;
        }
        else
        {
            void* const asset = Asset_Get(&block->asset, 1);
            if (!asset)
                continue;
            std::memcpy(&category, static_cast<const uint8_t*>(asset) + kBlockAssetCategory, sizeof(category));
            Asset_Release(asset);
        }
        if (category > -1)
            ++categoryCounts[category];
    }
    const auto* entry =
        reinterpret_cast<const BlockLimitEntry*>(reinterpret_cast<const uint8_t*>(limits) + limits->firstEntryOffset);
    for (entry = entry->isUsed ? entry : nullptr; entry; entry = NextLimit(entry))
    {
        const int32_t had = categoryCounts[entry->category];
        if (breaks(had < entry->minCount, had > entry->maxCount))
            return true;
    }
    return false;
}

// 0x8250FD28. Past a category's limit, past the most blocks kept, and then the most valuable first until enough
// value comes off. Nothing in split screen or without the limits; the Xbox passes the address of the level's world.
void VehicleBlueprint_MarkBlocksOverLimits(WorldLevel* level, const VehicleBlueprint* blueprint, int32_t* removed)
{
    const int32_t count = blueprint->blockCount;
    std::memset(removed, 0, count * sizeof(int32_t));
    if (!count || g_isOnline)
        return;
    const auto* const limits = static_cast<const BlockLimits*>(level->blockLimits);
    if (!limits)
        return;
    const VehicleBlueprintBlock* const blocks = blueprint->blocks;
    int32_t removedCount = 0;
    float removedValue = 0.0f;
    float cap = 0.0f;
    float values[0x3F0 / sizeof(float)]; // the Xbox's stack array
    std::memset(values, 0, count * sizeof(float));
    if (limits->limitsWeight)
    {
        cap = limits->maxWeight;
        if (!(cap <= 0.0f))
        {
            for (int32_t i = 0; i < count; ++i)
                values[i] = BlockValue(&blocks[i]);
        }
    }

    int32_t categoryLimits[kBlockCategories];
    for (int32_t& limit : categoryLimits)
        limit = kNoLimit;
    bool anyLimit = false;
    const auto* entry = reinterpret_cast<const BlockLimitEntry*>(reinterpret_cast<const uint8_t*>(limits) +
                                                                 limits->firstEntryOffset);
    for (entry = entry->isUsed ? entry : nullptr; entry; entry = NextLimit(entry))
    {
        anyLimit = true;
        categoryLimits[entry->category] = entry->minCount;
    }
    if (anyLimit)
    {
        int32_t categoryCounts[kBlockCategories] = {};
        for (int32_t i = 0; i < count; ++i)
        {
            const VehicleBlueprintBlock* const block = &blocks[i];
            int32_t category;
            if (block->kindPlusOne)
            {
                category = block->kindPlusOne - 1;
            }
            else
            {
                void* const asset = Asset_Get(&block->asset, 1);
                if (!asset)
                    continue;
                std::memcpy(&category, static_cast<const uint8_t*>(asset) + kBlockAssetCategory, sizeof(category));
                Asset_Release(asset);
            }
            if (category <= -1)
                continue;
            const int32_t limit = categoryLimits[category];
            if (++categoryCounts[category] > limit && limit != kNoLimit)
            {
                ++removedCount;
                removedValue += values[i];
                removed[i] = 1;
            }
        }
    }

    // The Xbox reads an uninitialised word for the most blocks when limitsBlockCount is clear, then doesn't use it.
    if (limits->limitsBlockCount)
    {
        const int32_t excess = count - limits->maxBlockCount;
        for (int32_t i = 0; i < count && removedCount < excess; ++i)
        {
            if (removed[i])
                continue;
            ++removedCount;
            removedValue += values[i];
            removed[i] = 1;
        }
    }

    if (cap <= 0.0f)
        return;
    const float target = blueprint->weight - cap;
    if (target <= removedValue)
        return;
    struct Pair
    {
        int32_t index;
        float value;
    };
    Pair pairs[0x7F0 / sizeof(Pair)]; // the Xbox's stack array
    for (int32_t i = 0; i < count; ++i)
        pairs[i] = Pair{i, BlockValue(&blocks[i])};
    Sort_Elements(pairs, count, sizeof(Pair), Sort_CompareFloatAt4Descending);
    for (int32_t i = 0; i < count && !(removedValue >= target); ++i)
    {
        if (removed[pairs[i].index])
            continue;
        removed[pairs[i].index] = 1;
        removedValue += pairs[i].value;
    }
}

// 0x8254CEF0. Spawns the vehicle, then makes and adds each blueprint block the level's game keeps; blocks in
// modelBlocks only get a model. Places the vehicle and gives it the blueprint's buttonAssets.
Entity* BlueprintSpawner_Spawn(BlueprintSpawner* spawn)
{
    constexpr AssetId kNone = 0; // dword_82108278
    const VehicleBlueprint* const blueprint = spawn->blueprint;
    if (!blueprint)
        return nullptr;
    const int32_t count = blueprint->blockCount;
    WorldLevel* const level = spawn->world->level;
    Entity* const vehicle = VehicleSpawner_CreateVehicle(spawn);
    if (!vehicle)
        return nullptr;
    VehicleBlueprint_GetDisplayName(blueprint, vehicle->displayName, 64);
    VehicleBlockGrid_Resize(&vehicle->blockGrid, VehicleBlueprintBlock_GetGridSize(blueprint->blocks, count));
    int32_t removed[0x110]; // 0x440 bytes on the Xbox's stack
    VehicleBlueprint_MarkBlocksOverLimits(level, blueprint, removed);
    for (int32_t i = 0; i < count; ++i)
    {
        const VehicleBlueprintBlock* const block = &blueprint->blocks[i];
        if (removed[i])
            continue;
        uint32_t position;
        Vec4 turn;
        VehicleBlueprintBlock_GetPlacement(block, &position, &turn);
        const int32_t rotation = BlockTurn_FindNearest(turn);
        bool model = false;
        if (Array* const models = spawn->modelBlocks)
        {
            for (auto** it = reinterpret_cast<const VehicleBlueprintBlock**>(models->begin);
                 it < reinterpret_cast<const VehicleBlueprintBlock**>(models->end); ++it)
            {
                if (*it != block)
                    continue;
                Array_RemoveElement(models, it);
                model = true;
                GameWorld* const world = spawn->world;
                auto* const entry = static_cast<VehicleMissingBlock*>(InlineArray_Push(&vehicle->missingBlocks));
                if (!entry)
                    break;
                auto* const data = static_cast<const uint8_t*>(Asset_Get(&block->asset, 1));
                if (!data)
                    break;
                entry->turn = rotation;
                entry->asset = block->asset;
                entry->cell = position;
                entry->model = ModelInstance_Create(reinterpret_cast<const AssetId*>(data + 0x124), 1, nullptr, world);
                entry->isFilled = 0;
                Asset_Release(const_cast<uint8_t*>(data));
                break;
            }
        }
        if (model || (!spawn->makesLooseBlocks && block->looseId))
            continue;
        VehicleBlock* const object =
            VehicleBlock_CreateFromAsset(&block->asset, block->hasColour ? &block->colour : nullptr, spawn->world, 0, 0);
        if (!object)
            continue;
        const uint32_t entries = object->buttonEntryCount;
        object->setting = block->setting;
        object->looseId = block->looseId;
        if (!Vehicle_AddBlock(vehicle, object, position, rotation, nullptr))
        {
            vehicleBlock_UnregisterAndFree(object);
            continue;
        }
        object->buttonEntries[0].buttons |= block->firstButtonBits;
        if (entries > 1)
        {
            if (object->buttonEntryCount > 1)
                object->buttonEntries[1].buttons |= block->secondButtonBits;
            else
                object->buttonEntries[0].buttons |= block->secondButtonBits;
        }
    }

    Vehicle_AdjustSpawnPosition(vehicle, spawn->position, spawn->isRaised, spawn->isCentred);
    Vehicle_ClearButtonAssets(vehicle);
    vehicle->takenButtons = 0;
    for (uint32_t i = 0; i < 3; ++i)
    {
        vehicle->buttonEntries[i] = 0;
        vehicle->buttonAssets[i] = 0;
    }
    for (uint32_t i = 0; i < 3; ++i)
    {
        if (!Movie_SameAsset(&blueprint->buttonAssets[i], &kNone))
            Vehicle_AssignButtons(vehicle, &blueprint->buttonAssets[i], 0x1000u << i, blueprint->buttonEntries[i], 0);
    }
    GameWorld* const world = spawn->world;
    if (world->levelNumber == 1 || g_demoFlag[0])
    {
        vehicle->vehicleFlags |= 0x410;
        ++vehicle->noSplitCount;
        vehicle->hasUnlimitedFuel = 1;
        vehicle->hasUnlimitedAmmo = 1;
    }
    else
    {
        vehicle->repairTimeLeft = *world->level->vehicleParams.blockGlobals;
        vehicle->vehicleFlags |= 0x10;
    }
    if (blueprint->flags & 2)
        vehicle->vehicleFlags |= 0x2000;
    return vehicle;
}

// 0x8254D2C8. Holds the blueprint asset while the spawner lives.
BlueprintAssetSpawner::BlueprintAssetSpawner(GameWorld* world, const AssetId* blueprint, const Vec4* position,
                             const Vec4* rotation)
    : BlueprintSpawner(world, position, rotation)
{
    this->blueprint = static_cast<const VehicleBlueprint*>(Asset_Get(blueprint, 1));
    modelBlocks = nullptr;
    makesLooseBlocks = 1;
    blueprintId = *blueprint;
}

// 0x8254D340 is the deleting form: the destructor and Mem_Free.
// 0x8254D3D8
BlueprintAssetSpawner::~BlueprintAssetSpawner()
{
    if (blueprint)
        Asset_Release(const_cast<VehicleBlueprint*>(blueprint));
}

Entity* BlueprintAssetSpawner::SpawnIntoWorld()
{
    return BlueprintAssetSpawner_Spawn(this);
}

// 0x8254D398
Entity* BlueprintAssetSpawner_Spawn(BlueprintAssetSpawner* spawn)
{
    Entity* const vehicle = BlueprintSpawner_Spawn(spawn);
    if (vehicle)
        vehicle->spawnBlueprintId = spawn->blueprintId;
    return vehicle;
}

// 0x8254D570. The riders' objects go to driver, secondRider and passenger as 32-bit addresses, as Object_Create's
// params keep them.
CutsceneVehicleSpawner::CutsceneVehicleSpawner(GameWorld* world, const AssetId* blueprint, const AssetId* rider,
                             const AssetId* rider2, const AssetId* rider3, Cutscene* cutscene, int32_t index,
                             float suspensionShare, const Vec4* actorOffset, int32_t isKeyframed, const Vec4* position, const Vec4* rotation)
    : BlueprintAssetSpawner(world, blueprint, position, rotation)
{
    static constexpr AssetId kNone = 0;                       // dword_82108278
    static constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0
    this->actorOffset = *actorOffset;
    this->suspensionShare = suspensionShare;
    this->isKeyframed = isKeyframed;
    this->cutscene = cutscene;
    actorIndex = index;
    if (rider && !Movie_SameAsset(rider, &kNone))
        driver = static_cast<int32_t>(
            Caff_Address(World_SpawnObjectFromAssetUnscaled(world, position, kNoAngles, rider, &kNone, &kNone, 0, 0, 0)));
    if (rider2 && !Movie_SameAsset(rider2, &kNone))
        secondRider = static_cast<int32_t>(
            Caff_Address(World_SpawnObjectFromAssetUnscaled(world, position, kNoAngles, rider2, nullptr, nullptr, 0, 0, 0)));
    if (rider3 && !Movie_SameAsset(rider3, &kNone))
        passenger = static_cast<int32_t>(
            Caff_Address(World_SpawnObjectFromAssetUnscaled(world, position, kNoAngles, rider3, nullptr, nullptr, 0, 0, 0)));
    makesLooseBlocks = 0;
    isRaised = 1;
}

// 0x8254CA78 is the deleting form: it resets the vtable, runs BlueprintAssetSpawner's destructor and frees.
CutsceneVehicleSpawner::~CutsceneVehicleSpawner() = default;

Entity* CutsceneVehicleSpawner::SpawnIntoWorld()
{
    return CutsceneVehicleSpawner_Spawn(this);
}

Entity* SplitVehicleSpawner::SpawnIntoWorld()
{
    return SplitVehicleSpawner_Spawn(this);
}

// 0x8254CCE8. A grid sized to the blocks, each added at its own cell and turn; those that can't go are let go.
// The Xbox doesn't check that a vehicle was made.
Entity* SplitVehicleSpawner_Spawn(SplitVehicleSpawner* spawn)
{
    Entity* const vehicle = VehicleSpawner_CreateVehicle(spawn);
    if (!vehicle)
        return nullptr;
    VehicleBlockGrid_Resize(&vehicle->blockGrid, VehicleBlocks_GetPackedSize(spawn->blocks));
    const Array* const blocks = spawn->blocks;
    for (const uint8_t* it = blocks->begin; it < blocks->end; it += blocks->elementSize)
    {
        VehicleBlock* const block = *reinterpret_cast<VehicleBlock* const*>(it);
        if (!Vehicle_AddBlock(vehicle, block, block->cell, static_cast<int32_t>(block->turn), nullptr))
            vehicleBlock_UnregisterAndFree(block);
    }
    Vehicle_AdjustSpawnPosition(vehicle, spawn->position, spawn->isRaised, spawn->isCentred);
    return vehicle;
}

Entity* NetVehicleSpawner::SpawnIntoWorld()
{
    return NetVehicleSpawner_Spawn(this);
}

// 0x8254D498. Like VehicleSpawner_CreateVehicle with fewer of the spawner's fields, and the net object passed on.
// The Xbox doesn't check that Object_Create made one.
Entity* NetVehicleSpawner_Spawn(NetVehicleSpawner* spawn)
{
    MultiplayerObject* const net = spawn->netObject;
    AssetId id;
    NamedAssets_Find("vehicle_params", &id);
    auto* const params = static_cast<VehicleParams*>(Asset_AllocCopy(&id));
    if (!params)
        return nullptr;
    params->position[0] = spawn->position.x;
    params->position[1] = spawn->position.y;
    params->position[2] = spawn->position.z;
    AvatarParams_SetAnglesFromQuat(params, &spawn->rotation);
    params->anglesAndScale[3] = 1.0f;
    params->worldAddress = Caff_Address(spawn->world);
    params->gameRef = static_cast<uint32_t>(spawn->gameRef);
    params->staysAfterGame = spawn->staysAfterGame;
    auto* const vehicle =
        reinterpret_cast<Entity*>(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, net));
    Mem_Free(params);
    if (!vehicle)
        return nullptr;
    vehicle->ownerPlayer = spawn->player;
    Vehicle_AdjustSpawnPosition(vehicle, spawn->position, spawn->isRaised, spawn->isCentred);
    vehicle->spawnBlueprintId = spawn->blueprintId;
    return vehicle;
}

// 0x8254D6E8
Entity* CutsceneVehicleSpawner_Spawn(CutsceneVehicleSpawner* spawn)
{
    Entity* const vehicle = BlueprintSpawner_Spawn(spawn);
    if (!vehicle)
        return nullptr;
    vehicle->spawnBlueprintId = spawn->blueprintId;
    --vehicle->collidesCount;
    vehicle->cutscene = spawn->cutscene;
    vehicle->cutsceneActorIndex = spawn->actorIndex;
    vehicle->actorOffset = spawn->actorOffset;
    vehicle->suspensionShare = std::clamp(spawn->suspensionShare, 0.0f, 1.0f);
    vehicle->isKeyframed = spawn->isKeyframed;
    vehicle->isPlacedAtActor = 0;
    vehicle->spawnHeight = Vehicle_GetReachBelowOrigin(vehicle, nullptr);
    Entity_RemoveFromVisibleList(vehicle);
    return vehicle;
}

// 0x8254DC28
Entity* Cutscene_SpawnActorVehicle(Cutscene* cutscene, GameWorld* world, int32_t index, Vec4* position,
                                     Vec4* rotation, uint32_t* blueprint, uint32_t* rider, uint32_t* rider2,
                                     uint32_t* rider3, const Vec4* actorOffset, int32_t isKeyframed, float suspensionShare, int32_t* spawned)
{
    if (!*blueprint || *blueprint >> 24)
    {
        *spawned = 0;
        return nullptr;
    }
    *spawned = 1;
    CutsceneVehicleSpawner spawn(world, blueprint, rider, rider2, rider3, cutscene, index, suspensionShare, actorOffset, isKeyframed, position, rotation);
    return spawn.SpawnIntoWorld();
}

// 0x824FAD28. The Xbox doesn't check that a vehicle was made before reading its missingBlocksFrames.
Entity* Vehicle_SpawnPlayerBlueprint(GameWorld* world, Profile* player, const AssetId* blueprint,
                                    const Vec4* position, const Vec4* rotation, int32_t driver, int32_t secondRider,
                                    int32_t passenger, int32_t gameRef, bool staysAfterGame, int32_t typeBits, uint16_t elementId)
{
    constexpr AssetId kLastStorageId = 1000;
    void* const asset = *blueprint && *blueprint <= kLastStorageId ? Storage_LoadAssetSync(blueprint, player, 0, 0, 0)
                                                                    : Asset_Get(blueprint, 1);
    const auto* const data = static_cast<const VehicleBlueprint*>(asset);
    if (!data)
        return nullptr;
    Array* models = Array_Create(sizeof(const VehicleBlueprintBlock*), 16); // 4-byte entries on the Xbox
    for (int32_t i = 0; i < data->blockCount; ++i)
    {
        const VehicleBlueprintBlock* const block = &data->blocks[i];
        if (!GarageBlocks_TakeOrGiveBack(&block->asset, player, 0, 0))
            *static_cast<const VehicleBlueprintBlock**>(Array_Push(&models)) = block;
    }
    BlueprintSpawner spawn(world, position, rotation);
    spawn.blueprint = data;
    spawn.modelBlocks = models;
    spawn.makesLooseBlocks = 1;
    spawn.isRaised = 1;
    spawn.driver = driver;
    spawn.secondRider = secondRider;
    spawn.passenger = passenger;
    spawn.gameRef = gameRef;
    spawn.staysAfterGame = staysAfterGame;
    spawn.player = player;
    spawn.typeBits = typeBits;
    spawn.elementId = elementId;
    Entity* const vehicle = BlueprintSpawner_Spawn(&spawn);
    if (vehicle->missingBlocksFrames == -1)
        vehicle->missingBlocksFrames = 2;
    Asset_Release(asset);
    Mem_Free(models);
    return vehicle;
}

Entity* PlayerBlueprintSpawner::SpawnIntoWorld()
{
    return PlayerBlueprintSpawner_Spawn(this);
}

// 0x8254D428
Entity* PlayerBlueprintSpawner_Spawn(PlayerBlueprintSpawner* spawn)
{
    Entity* const vehicle =
        Vehicle_SpawnPlayerBlueprint(spawn->world, spawn->player, &spawn->blueprintId, &spawn->position, &spawn->rotation,
                                    spawn->driver, spawn->secondRider, spawn->passenger, spawn->gameRef, spawn->staysAfterGame != 0,
                                    spawn->typeBits, spawn->elementId);
    if (vehicle)
        vehicle->spawnBlueprintId = spawn->blueprintId;
    return vehicle;
}

// 0x8254BDB0. Walks unlockable_golfcarts' 0x90-byte entries until one's flag is missing or not set.
void Unlockables_GetBestGolfCart(AssetId* out)
{
    constexpr uint32_t kGolfCartEntrySize = 0x90;
    constexpr uint32_t kAchievementBestGolfCart = 12;
    AssetId id;
    NamedAssets_Find("unlockable_golfcarts", &id);
    auto* const carts = static_cast<const uint8_t*>(Asset_Get(&id, 1));
    *out = 0;
    if (!carts)
        return;
    void* const asset = const_cast<uint8_t*>(carts);
    int32_t last = 0;
    const uint8_t* entry = carts;
    for (int32_t i = 0; i < static_cast<int32_t>(Asset_GetSize(asset) / kGolfCartEntrySize); ++i)
    {
        const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                             g_gameStateDefinition.flagNames + 1,
                                                             reinterpret_cast<const char*>(entry + 4));
        const uint32_t flag = index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
        if (!flag)
            break;
        if (!(g_session.players[0]->flags->data[flag >> 3] & (1 << (flag & 7))))
            break;
        last = i;
        std::memcpy(out, entry, sizeof(*out));
        entry += kGolfCartEntrySize;
    }
    if (g_session.hasFirstPlayer && static_cast<uint32_t>(last) == Asset_GetSize(asset) / kGolfCartEntrySize - 1)
        Player_AwardAchievement(g_session.players[0], kAchievementBestGolfCart);
    Asset_Release(asset);
}

// 0x8254FAC0. The Xbox doesn't check that Object_Create made one.
VehicleBlock* VehicleBlock_CreateFromAsset(const AssetId* id, const uint32_t* colour, GameWorld* world,
                                                   uint32_t typeBits, uint8_t isRemote)
{
    if (!id || !*id)
        return nullptr;
    ObjCreateParams* const params = Asset_AllocCopy(id);
    if (!params)
        return nullptr;
    params->worldAddress = Caff_Address(world);
    if (typeBits)
        params->typeBits = typeBits;
    params->isRemote = isRemote;
    auto* const block = reinterpret_cast<VehicleBlock*>(
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr));
    if (block)
    {
        if (colour)
        {
            block->colour = *colour;
            block->drawFlags = static_cast<uint8_t>((block->drawFlags & 0x7F) | (block->assetColour != *colour ? 0x80 : 0));
        }
        else
        {
            block->drawFlags &= 0x7F;
            block->colour = block->assetColour;
        }
        Color_UnpackArgb(block->colour, block->unpackedColour);
    }
    Mem_Free(params);
    return block;
}

namespace
{
// The effect stops at its next update.
void EndEffect(Effect*& effect)
{
    effect->isActive = 0;
    effect->isFinished = 1;
    effect = nullptr;
}

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}
} // namespace

// 0x825D9EB0
void Vehicle_RestoreFullHealth(Entity* vehicle)
{
    vehicle->mendDelay = 0.0f;
    Vehicle_SetHealth(vehicle, vehicle->maxHealth);
    if (vehicle->wreckTimeLeft > 0.0f)
    {
        vehicle->wreckTimeLeft = 0.0f;
        --vehicle->disabledCount;
        for (Effect*& effect : vehicle->wreckEffects)
        {
            if (effect)
                EndEffect(effect);
        }
    }
    if (vehicle->repairTimeLeft > 0.0f)
    {
        vehicle->repairTimeLeft = 0.0f;
        vehicle->vehicleFlags &= ~0x10u;
        if (vehicle->repairEffect)
            EndEffect(vehicle->repairEffect);
    }
}

// 0x825F32A8
void Vehicle_ClearNetWreckState(Entity* vehicle)
{
    MultiplayerObject* const net = vehicle->netObject;
    if (!net)
        return;
    auto* const linked = reinterpret_cast<Entity*>(net->linkedObject);
    net->mustWreck = 0;
    net->isOutOrWrecked = 0;
    if (net->wasWrecked)
    {
        --linked->disabledCount;
        net->wasWrecked = 0;
    }
    if (NetObj_IsLocal(net))
        NetField_SetBool(&VehicleFields(net)->damagedEffect, false);
    linked->vehicleFlags &= ~0x100u;
    if (linked->damageEffect)
    {
        EffectManager_RemoveEffect(reinterpret_cast<GameWorld*>(linked->world)->effectManager, linked->damageEffect);
        linked->damageEffect = nullptr;
    }
}

// 0x825D9F80. At 0 from above, with a full health set, the vehicle is wrecked: stage 1 at no share, its blocks stopped
// and two or three smoke effects on random blocks; locally wreckTimeLeft times them. Otherwise its stage is updated.
void Vehicle_SetHealth(Entity* vehicle, float health)
{
    constexpr int32_t kWreckedStage = 1;
    constexpr int32_t kSmokeTimeIndex = 11; // the level's vehicleParams.blockGlobals at 0x2C
    constexpr float kNoDuration = -1.0f;    // flt_820FF2E8
    const bool wrecked = health == 0.0f && vehicle->health != 0.0f && vehicle->maxHealth != 0.0f;
    vehicle->health = health;
    if (!wrecked)
    {
        Vehicle_UpdateDamageStage(vehicle);
        return;
    }
    scripting::Wrecked(vehicle);
    vehicle->healthShare = 0.0f;
    vehicle->damageStage = kWreckedStage;
    Vehicle_RecordDamageStage(vehicle);
    Vehicle_RecordWreckState(vehicle, true);
    const bool local = vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0;
    if (local)
    {
        ++vehicle->disabledCount;
        vehicle->wreckTimeLeft = vehicle->world->level->vehicleParams.blockGlobals[kSmokeTimeIndex];
    }
    Vehicle_StopAllBlocks(vehicle);

    GameWorld* const world = vehicle->world;
    EffectManager* const manager = world->effectManager;
    if (!manager)
        return;
    AssetId smoke;
    NamedAssets_Find("fxDisabledVehicleSmoke", &smoke);
    EffectSpawnBlock block;
    std::memset(&block, 0, sizeof(block));
    // The Xbox's axis is v40 | v72; v40 isn't set, so it's taken as v72, the y axis.
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    block.axis = up;
    block.placementFlags[0] = 1;
    block.placementFlags[3] = 0;
    block.boneBuffers = 0;
    block.marker = kEffectSpawnMarker;
    block.boneIndex = 0xFFFFFFFFu;
    block.placedAxis = up;
    const auto count = static_cast<uint32_t>(static_cast<int32_t>(RandomUnit() * 2.0f + 2.0f));
    for (uint32_t i = 0; i < count; ++i)
    {
        Effect*& slot = vehicle->wreckEffects[i];
        if (slot)
            continue;
        const auto index =
            static_cast<int32_t>(RandomUnit() * static_cast<float>(static_cast<int32_t>(vehicle->blockCount)));
        // The Xbox puts the w axis through the block's matrix at 0x50, which leaves its last row.
        const Vec4& position = vehicle->blocks[index].block->localTransform.r[3];
        block.position = position;
        block.placedPosition = position;
        slot = Effect_Spawn(manager, &smoke, &block, false, 0, nullptr, world->clock.time, kNoDuration, nullptr,
                            nullptr);
    }
}

// 0x825D9C68. A local vehicle with a charged energy shield hands the damage to the shield's block; else the damage,
// scaled online, comes off its health, unless cannotWreck is set and that would wreck it. Remotely it only comes off.
void Vehicle_ApplyDamage(Entity* vehicle, float damage, const CollisionContact* source, bool cannotWreck)
{
    constexpr uint32_t kOffFlag = 0x10;
    constexpr float kHeavyDamage = 0.8f;
    constexpr int32_t kHitTimeIndex = 6;    // vehicleBlockGlobals' 0x18
    constexpr int32_t kRecoverTimeIndex = 14; // and its 0x38
    if (damage <= 0.0f || (vehicle->vehicleFlags & kOffFlag))
        return;
    damage = scripting::Damaged(vehicle, damage);
    if (damage <= 0.0f)
        return;
    const bool local = vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0;
    if (!local)
    {
        const float health = std::max(vehicle->health - damage, 0.0f);
        if (damage > kHeavyDamage)
        {
            vehicle->flashTime = 1.0f;
            Vehicle_RecordDamageFlash(vehicle);
        }
        Vehicle_SetHealth(vehicle, health);
        return;
    }
    if (Array_Count(vehicle->chargedShields))
    {
        WorldMessageVehicleDamaged message;
        WorldMessage_Init(&message, kObjMsgBanjoVehicleDamaged);
        message.damage = damage;
        message.vehicle = vehicle;
        message.damageFlags = source ? source->flags : 0;
        (*reinterpret_cast<WorldActorObject**>(vehicle->chargedShields->begin))->HandleMessage(&message);
        return;
    }
    if (g_isOnline)
    {
        const CurrentLiveChallenge* const game = Multiplayer_Get();
        damage *= game ? game->vehicleDamageScale * g_liveGameTypes.vehicleDamageScale : g_liveGameTypes.vehicleDamageScale;
    }
    const float health = std::max(vehicle->health - damage, 0.0f);
    if (cannotWreck && health == 0.0f)
        return;
    if (damage > kHeavyDamage)
    {
        vehicle->flashTime = 1.0f;
        Vehicle_RecordDamageFlash(vehicle);
    }
    const bool alive = vehicle->healthShare != 0.0f;
    Vehicle_SetHealth(vehicle, health);
    const float* const globals = vehicle->world->level->vehicleParams.blockGlobals;
    vehicle->mendDelay = globals[kHitTimeIndex];
    if (alive && vehicle->netObject)
        VehicleNetObj_CreditDamage(vehicle->netObject, source);
    if (Vehicle_GetDriver(vehicle))
    {
        Profile* const rider = vehicle->ownerPlayer;
        if (rider && rider->isLocal)
            Vehicle_FadeHealthBadges(vehicle, static_cast<int32_t>(Player_SlotFromController(rider)), true, 0.5f);
    }
    vehicle->recoverDelay = globals[kRecoverTimeIndex];
}

// 0x82200AA0. The entity of the first set entry of the vehicle's list, else of its riders' lists in turn.
Entity* Vehicle_GetDriver(const Entity* vehicle)
{
    if (const VehicleRiderPad* const entry = FirstSetEntry(vehicle->riderPads))
        return entry->rider;
    for (Entity* const* rider = vehicle->attached; rider < vehicle->attachedEnd; ++rider)
    {
        if (const VehicleRiderPad* const entry = FirstSetEntry((*rider)->riderPads))
            return entry->rider;
    }
    return nullptr;
}

// 0x82529BA8. Records the vehicle's flashTime with event 27 while the current script records.
void Vehicle_RecordDamageFlash(Entity* vehicle)
{
    constexpr int32_t kEvent = 27;
    struct Event
    {
        uint32_t id;
        float value;
    };
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, vehicle, 0))
    {
        Event event{entry->id, vehicle->flashTime};
        script->recorder->RecordEvent(script, kEvent, &event);
    }
}

// 0x825DB4D8. Fades the vehicle's badges for the viewport, or for both below 0, in or out over the seconds.
void Vehicle_FadeHealthBadges(Entity* vehicle, int32_t viewport, bool show, float seconds)
{
    ObjectHealthBadges* const badges = vehicle->world->level->display->healthBadges;
    const float target = show ? 1.0f : 0.0f;
    const auto fade = [&](int32_t view) {
        for (auto* badge = InlineArray_Begin<ObjectHealthBadge>(badges->badges);
             badge < InlineArray_End<ObjectHealthBadge>(badges->badges); ++badge)
        {
            if (reinterpret_cast<Entity*>(badge->object) == vehicle && badge->viewport == view)
            {
                badge->targetFade = target;
                badge->fadeSpeed = 1.0f / seconds;
            }
        }
    };
    if (viewport > -1)
    {
        fade(viewport);
        return;
    }
    for (int32_t view = 0; view < 2; ++view)
        fade(view);
}

// 0x825F26E8. On the vehicle's machine, credits who did the damage: as it's wrecked the killer, else whoever hit it
// in the last 5 seconds, else its rider, is sent a VehicleKillMessage and named in the rider's dialog.
void VehicleNetObj_CreditDamage(MultiplayerObject* net, const CollisionContact* source)
{
    constexpr uint32_t kNoKillerFlag = 1;
    constexpr uint64_t kCreditMilliseconds = 5000;
    if (!net->creditsKiller || !NetObj_IsLocal(net) || Multiplayer_IsCoopGame())
        return;
    auto* const vehicle = reinterpret_cast<Entity*>(net->linkedObject);
    Profile* killer = nullptr;
    if (source && !(source->flags & kNoKillerFlag) && source->otherEntity)
    {
        WorldMessageControllingPlayer query;
        WorldMessage_Init(&query, kObjMsgAvatarMultiPlayerGetControllingPlayerID);
        query.wasAnswered = 0;
        query.player = nullptr;
        static_cast<WorldActorObject*>(source->otherEntity)->HandleMessage(&query);
        if (query.wasAnswered)
            killer = query.player;
    }
    if (vehicle->healthShare != 0.0f)
    {
        if (killer && killer != vehicle->ownerPlayer)
        {
            net->lastDamageTime = SystemClock_GetInstance()->GetMilliseconds();
            net->lastAttacker = killer;
        }
        return;
    }
    Profile* const rider = vehicle->ownerPlayer;
    if (!killer || killer == rider)
    {
        const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
        killer = net->lastDamageTime > 0 && now - net->lastDamageTime < kCreditMilliseconds && net->lastAttacker != rider ? net->lastAttacker
                                                                                                    : rider;
    }
    if (!killer)
        return;
    const auto killerValue = static_cast<int32_t>(Session_LookupPlayerValue(killer));
    const auto riderValue = static_cast<int32_t>(Session_LookupPlayerValue(rider));
    if (const MultiplayerObject* const player = NetPlayer_FindBySlot(killerValue))
    {
        auto* const message = new VehicleKillMessage;
        message->killerPlayer = killerValue;
        message->victimPlayer = riderValue;
        NetMessage_SetResendInterval(message, -1);
        MultiplayerSession* const party = g_slaveParty;
        MultiplayerSession_SendMessage(party, message,
                             NetMachine_GetPeer(MultiplayerSession_FindMachineByKey(party, player->fields->owner->key)));
    }
    const bool suicide = killer == rider;
    uint32_t colour = 0;
    while (colour < 8 && g_playerColours[colour] != killer->playerColour)
        ++colour;
    if (colour == 8)
        colour = 0;
    const std::string text = "<font color=[" + g_playerColourNames[colour] + "]>" + killer->userName + "</font>";
    const std::u16string name(text.begin(), text.end());
    uint32_t dialog = 0;
    if (!suicide)
    {
        dialog = Multiplayer_IsTeamGame() && killer->team == rider->team
                     ? LivePartyParams_Get("banjobrawl_destroyedbyfriendlyfire")
                     : LivePartyParams_Get("banjobrawl_destroyedby");
    }
    if (vehicle->world && dialog)
        Dialog_QueueAsset(vehicle->world->level->dialogQueue, &dialog, 0, rider, "", 1, nullptr, 0,
                             name.empty() ? nullptr : name.c_str(), 0, 0, 0, 0);
}

// 0x825DB098. Its share of health in healthShare, and the first damage stage it still has the share of in damageStage.
void Vehicle_UpdateDamageStage(Entity* vehicle)
{
    constexpr int32_t kStages = 3;
    if (vehicle->maxHealth <= 0.0f)
        return;
    const float share = vehicle->health / vehicle->maxHealth;
    vehicle->healthShare = share;
    const VehicleDamageStage* const stages = vehicle->world->level->vehicleParams.damageStages;
    int32_t stage = 0;
    while (stage < kStages && share < stages[stage].healthPercent * 0.01f)
        ++stage;
    vehicle->damageStage = stage;
    Vehicle_RecordDamageStage(vehicle);
}

// 0x825D8B80
void Vehicle_StopAllBlocks(Entity* vehicle)
{
    for (VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        if (!(entry->flags & 4))
            continue;
        VehicleBlock* const block = entry->block;
        const auto count = static_cast<int32_t>(block->buttonEntryCount);
        for (int32_t i = 0; i < count; ++i)
            vehicleBlock_StopFireEntry(block, vehicle, i);
    }
}

// 0x822717D8. Records the vehicle's stage with event 26 when its script handle last saw another.
void Vehicle_RecordDamageStage(Entity* vehicle)
{
    constexpr int32_t kEvent = 26;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const auto stage = static_cast<int32_t>(vehicle->damageStage);
    ScriptHandle* const entry = ScriptHandles_Find(&script->handles, vehicle, 0);
    if (!entry)
        return;
    if (entry->word3.gateParams != stage)
    {
        const uint32_t event[2] = {entry->id, vehicle->damageStage};
        script->recorder->RecordEvent(script, kEvent, event);
    }
    entry->word3.gateParams = stage;
}

// 0x825296F0. Records event 119 for the vehicle, with whether isOn is clear; the script is its level's, or the
// current one without a world.
void Vehicle_RecordWreckState(Entity* vehicle, bool isOn)
{
    constexpr int32_t kEvent = 119;
    LevelScript* const script =
        vehicle->world ? &vehicle->world->level->script : Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, vehicle, 0);
    if (!entry)
        return;
    struct
    {
        uint32_t id;
        uint8_t off;
        uint8_t pad[3];
    } event{entry->id, !isOn, {}};
    script->recorder->RecordEvent(script, kEvent, &event);
}
