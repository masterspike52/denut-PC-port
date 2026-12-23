#include "game/actor_body_ride.h"

#include "core/array.h"
#include "core/memory.h"
#include "game/actor_body.h"
#include "game/challenges.h"
#include "game/collision_info.h"
#include "game/entity.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kEntityType = 2;
constexpr int32_t kVehicleType = 267;
constexpr int32_t kVehicleBlockType = 268;
constexpr uint32_t kEntityRidden = 2;        // Entity::stateFlags
constexpr uint32_t kVehicleRidden = 0x10;    // Entity::vehicleFlags
constexpr float kRideMassScale = 0.01f;      // 0x82D8FA3C
constexpr float kRiddenIntoMassScale = 1.0f; // 0x82D8FA40
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f};

bool IsKindOf(int32_t type, int32_t kind)
{
    for (; type; type = ObjectType_Parent(type))
    {
        if (type == kind)
            return true;
    }
    return false;
}

// What the entity hands a vehicle it spawns.
void PassOn(const Entity* entity, VehicleSpawner* spawn)
{
    spawn->gameRef = static_cast<int32_t>(entity->gameRef);
    spawn->staysAfterGame = !entity->leavingGameRef && entity->gameRef;
    spawn->typeBits = static_cast<int32_t>(entity->typeBits);
}

// The first player's indicator for the object in the level's own set, or null.
const HudIndicatorEntry* FindIndicator(const HudIndicatorSet* set, const Object* object)
{
    const Array* const entries = set->entries[Player_SlotFromController(g_session.players[0])];
    if (!entries)
        return nullptr;
    const auto* const end = reinterpret_cast<const HudIndicatorEntry*>(entries->end);
    for (auto* entry = reinterpret_cast<const HudIndicatorEntry*>(entries->begin); entry < end; ++entry)
    {
        if (entry->object == object)
            return entry;
    }
    return nullptr;
}

// Puts what the indicator shows away while its rider has it, and back.
void PutIndicator(HudIndicatorSet* set, Object* object, bool ridden)
{
    Profile* const player = g_session.players[0];
    HudIndicatorEntry* const entry = Vehicle_util_821DB010(set, player, object, nullptr);
    if (!entry)
        return;
    entry->isHidden = ridden;
    const int32_t shown = !ridden;
    if (entry->hologram && entry->hologram->wantsShown != shown)
    {
        entry->hologram->wantsShown = shown;
        Common_util_82529638(entry->hologram);
    }
    if (entry->icon)
        Common_util_821DB0D8(player, entry->icon, shown);
}

void SpawnBlueprint(EntityAC8* body, const Vec4& position)
{
    Entity* const entity = body->entity;
    BlueprintAssetSpawner spawn(entity->world, &body->rideAsset, &position, &kIdentityRotation);
    PassOn(entity, &spawn);
    Entity* const vehicle = Common_util_8254CEF0(&spawn);
    body->rideVehicle = vehicle;
    body->rideObject = reinterpret_cast<Object*>(vehicle);
    if (!vehicle)
        return;
    vehicle->spawnBlueprintId = spawn.blueprintId;
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    if (vehicle->blockGrid.blockCount == 1)
    {
        const uint32_t cell = 0;
        body->rideObject = VehicleBlockGrid_GetCell(&vehicle->blockGrid, &cell);
    }
}

// Makes the entity the asset describes, or a vehicle of the one block it does.
void SpawnAsset(EntityAC8* body, const Vec4& position)
{
    Entity* const entity = body->entity;
    GameWorld* const world = entity->world;
    ObjCreateParams* const params = Asset_AllocCopy(&body->rideAsset);
    const int32_t type = ObjectTypes_Find(ObjCreateParams_ClassName(params));
    if (IsKindOf(type, kEntityType))
    {
        const float angles[3] = {};
        Object* const made = Common_util_82384028(world, &body->rideAsset, &position, angles, 1.0f, entity->gameRef,
                                                  !entity->leavingGameRef && entity->gameRef, 0);
        body->rideVehicle = reinterpret_cast<Entity*>(made);
        body->rideObject = made;
        body->rideVehicle->typeBits = entity->typeBits;
    }
    else if (IsKindOf(type, kVehicleBlockType))
    {
        VehicleBlock* const block = VehicleBlock_CreateFromAsset(&body->rideAsset, nullptr, world, 0, 0);
        body->rideObject = block;
        SingleBlockSpawner spawn(world, &position, &kIdentityRotation);
        spawn.block = block;
        spawn.turn = 0;
        PassOn(entity, &spawn);
        body->rideVehicle = FnTable82100A40_util_8254CD78(&spawn);
    }
    Mem_Free(params);
}
} // namespace

// 0x823CE778
void banjoactorBody_util_823CE778(EntityAC8* body, void* message)
{
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarMoveToPosition:
    {
        const auto* const move = static_cast<const ActorMoveToMessage*>(message);
        if (body->rideVehicle)
            banjoactor_util_822B0B20(body->rideVehicle, &move->position, move->angles, &move->velocity, &move->angularVelocity, 0);
        break;
    }
    case kObjMsgAvatarSceneInsert:
    {
        if (!body->rideAsset)
            return;
        const Vec4 position = entity->position;
        if (body->rideAsset >> 24)
            SpawnAsset(body, position);
        else
            SpawnBlueprint(body, position);

        GameWorld* const world = entity->world;
        HudIndicatorSet* const set = world->level->indicators.levelSet;
        if (const HudIndicatorEntry* const own = FindIndicator(set, reinterpret_cast<const Object*>(entity)))
        {
            HudIndicators_Add(world, set, g_session.players[0], body->rideObject, nullptr, own->type, own->showsIcon,
                              own->groups, nullptr, false);
            PutIndicator(set, body->rideObject, true);
        }
        break;
    }
    case kObjMsgSceneAvatarInserted:
        if (body->rideVehicle && static_cast<const WorldMessageAvatarInserted*>(message)->object == body->rideVehicle)
            banjoactorBody_util_helper(body);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (!body->rideVehicle)
            return;
        if (removed == body->rideVehicle)
            body->rideVehicle = nullptr;
        if (removed == entity)
            banjoactorBody_util_helper_823CEC68(body);
        break;
    }
    }
}

// 0x823CEB98
void banjoactorBody_util_helper(EntityAC8* body)
{
    Entity* const ride = body->rideVehicle;
    ++ride->noCarryCount;
    ride->stateFlags |= kEntityRidden;
    if (CollisionInfoListener* const listener = avatar_util_82226410(ride, ride->rigidBody)->listener)
    {
        listener->scalesMass = 1;
        listener->inverseMassScale = 1.0f / kRideMassScale;
        listener->otherInverseMassScale = 1.0f / kRiddenIntoMassScale;
    }
    body->rideDamageRowBefore = Common_util_822A0A30(ride, nullptr, nullptr, nullptr);
    ride->collisionInfo.effectRow = kCollisionSoundFindByMessage;
    if (ride->type == kVehicleType)
        ride->vehicleFlags |= kVehicleRidden;
}

// 0x823CEC68. The Xbox takes the set from the ride's world.
void banjoactorBody_util_helper_823CEC68(EntityAC8* body)
{
    Entity* const ride = body->rideVehicle;
    --ride->noCarryCount;
    ride->stateFlags &= ~kEntityRidden;
    if (CollisionInfoListener* const listener = avatar_util_82226410(ride, ride->rigidBody)->listener)
    {
        listener->scalesMass = 0;
        listener->inverseMassScale = 1.0f;
        listener->otherInverseMassScale = 1.0f;
    }
    ride->collisionInfo.effectRow = body->rideDamageRowBefore;
    if (ride->type == kVehicleType)
        ride->vehicleFlags &= ~kVehicleRidden;

    HudIndicatorSet* const set = ride->world->level->indicators.levelSet;
    if (FindIndicator(set, body->rideObject))
        PutIndicator(set, body->rideObject, false);
    body->rideVehicle = nullptr;
}
