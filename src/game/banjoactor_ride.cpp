#include "game/banjoactor_ride.h"

#include "core/inline_array.h"
#include "core/math.h"
#include "game/actor_body_banjo.h"
#include "game/actor_body_physics.h"
#include "game/banjoactor.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_container.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using actor_state::IsLocal;

namespace
{
constexpr int32_t kBetterDriver = 2; // BlockMessageVehicleAvailable::preferredKinds
constexpr int32_t kBetterHanging = 4;
constexpr int32_t kBetterPassenger = 8;
constexpr uint32_t kSeatIsWeapon = 1; // VehicleBlock::flags

bool Drives(const VehicleSeat* seat)
{
    return seat->firstPoint && seat->isDriverSeat;
}
bool Hangs(const VehicleSeat* seat)
{
    return seat->firstPoint && (seat->flags & kSeatIsWeapon);
}
bool Rides(const VehicleSeat* seat)
{
    return seat->firstPoint && !seat->isDriverSeat && !(seat->flags & kSeatIsWeapon);
}

bool InOnlineLobby()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

// Whether a vehicle can change owner: always, outside a live challenge.
bool OwnersChange()
{
    const CurrentLiveChallenge* const game = Multiplayer_Get();
    return !game || game->allowsVehicleOwnerChange != 0;
}

// Whether the rules of who owns the vehicle let the entity's player sit in it that way.
bool OwnerAllows(const Entity* vehicle, const Entity* entity, int32_t way)
{
    constexpr int32_t kDriving = 2;
    const Profile* const player = entity->player;
    const Profile* const owner = vehicle->ownerPlayer;
    if (!IsLocal(entity) || (!InOnlineLobby() && OwnersChange()))
        return true;
    if (way == kDriving)
        return player && owner && IsLocal(vehicle) && owner == player;
    if (OwnersChange())
        return true;
    if (!player || !owner)
        return false;
    return Multiplayer_IsTeamGame() ? owner->team == player->team : owner == player;
}

float DistanceSquared(const Vec4& a, const Vec4& b)
{
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    return x * x + y * y + z * z;
}
} // namespace

// 0x823D1448
void banjoactor_ConsiderSeat(Entity* entity, BlockMessageVehicleAvailable* message)
{
    auto* const seat = static_cast<VehicleSeat*>(message->block);
    if (entity->ride || !banjoactor_CanSitInSeat(entity, seat, message->placeIndex))
        return;

    Vec4 eye;
    const Vec4* from = nullptr;
    if (!message->ignoresSight && entity->world)
    {
        const ActorBody* const body = entity->body;
        const Entity* const own = body->entity;
        eye = entity->position;
        eye.y += own->modelScale * body->height * own->scaleY * 0.75f;
        from = &eye;
    }
    if (!Vehicle_CanEntityTakeSeat(message->vehicle, entity, seat, from, message->anyTurn))
        return;
    if (!entity->boardingVehicle || banjoactor_IsSeatOfBetterKind(entity, seat, message->preferredKinds) ||
        banjoactor_IsSeatBetterPlaced(entity, message->vehicle, &message->blockPosition, message->hasSecondPlace))
    {
        entity->boardingVehicle = message->vehicle;
        entity->boardingSeat = seat;
        entity->boardingPlace = static_cast<uint16_t>(message->placeIndex);
        entity->boardingHasSecondPlace = static_cast<uint8_t>(message->hasSecondPlace);
        entity->boardingSeatPosition = message->blockPosition;
        entity->boardingPosition = message->localPlacePosition;
        for (int i = 0; i < 3; ++i)
            entity->boardingAngles[i] = message->blockAngles[i];
    }
    message->isHandled = 1;
}

// 0x823D15B0
bool banjoactor_IsSeatBetterPlaced(const Entity* entity, const Entity* vehicle, const Vec4* point,
                                              int32_t places)
{
    constexpr int32_t kPassengerRider = 8; // Entity::wantedRiderKind
    constexpr int32_t kDriver = 2;
    const Entity* const current = entity->boardingVehicle;
    if (vehicle == current)
    {
        if (places && !entity->boardingHasSecondPlace)
            return false;
        if (!places && entity->boardingHasSecondPlace)
            return true;
    }
    else if (entity->wantedRiderKind == kPassengerRider)
    {
        const bool driven = Vehicle_CountRiders(vehicle, kDriver) != 0;
        const bool currentDriven = Vehicle_CountRiders(current, kDriver) != 0;
        if (driven != currentDriven)
            return driven;
    }
    return DistanceSquared(entity->position, *point) < DistanceSquared(entity->position, entity->boardingSeatPosition);
}

// 0x823D1688
bool banjoactor_IsSeatOfBetterKind(const Entity* entity, const VehicleSeat* seat, int32_t kinds)
{
    if (kinds == 1)
        return false;
    const VehicleSeat* const current = entity->boardingSeat;
    if ((kinds & kBetterDriver) && Drives(seat) && (!current || !Drives(current)))
        return true;
    if ((kinds & kBetterHanging) && Hangs(seat) && (!current || !Hangs(current)))
        return true;
    return (kinds & kBetterPassenger) && Rides(seat) && (!current || !Rides(current));
}

// 0x82541310
bool Vehicle_CanEntityTakeSeat(Entity* vehicle, Entity* entity, VehicleSeat* seat, const Vec4* from, int32_t ignoresTilt)
{
    constexpr uint32_t kHologramFlag = 0x100;
    constexpr float kLeastUpright = 0.15f;
    constexpr uint32_t kLayers = 2;
    constexpr uint32_t kMask = 4;
    if (vehicle->editorCount > 0 || (vehicle->vehicleFlags & kHologramFlag))
        return false;
    if (g_isOnline)
    {
        if (!OwnerAllows(vehicle, entity, Seat_GetRole(seat)))
            return false;
        if ((entity->isGhost != 0) != (vehicle->isGhost != 0))
            return false;
    }
    if (Entity_IsLocalHumanPlayer(entity))
        ignoresTilt = 1;
    if (!ignoresTilt && !(Vec3_Normalize(seat->transform.r[1]).y >= kLeastUpright))
        return false;
    if (!from)
        return true;

    Vec4 to = seat->transform.r[3];
    WorldQuery* const query = WorldQueries_ClaimQuery(vehicle->world->queries);
    query->collisionLayers = kLayers;
    const int32_t hit = WorldQuery_CastRay(query, from, &to, kMask, 1, 1);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    return hit != 1;
}

// 0x823A5C58
void Entity_EndCentreOfMassShift(Entity* entity, int32_t apply)
{
    if (entity->shiftsCenterOfMass)
    {
        entity->shiftsCenterOfMass = 0;
        entity->takesCenterOfMass = 1;
    }
    if (apply && entity->rigidBody && entity->takesCenterOfMass)
    {
        const Vec4 centre = entity->centerOfMass;
        hkpRigidBody_setCenterOfMassLocal(entity->rigidBody, &centre);
        entity->takesCenterOfMass = 0;
    }
}

// 0x82205AF0
void banjoactorBody_PickUpWhenAllowed(ActorBody* body)
{
    constexpr uint16_t kHeldQuality = 5;
    Entity* const wanted = body->pickUpEntity;
    if (wanted && !body->pickUpBody)
        body->pickUpBody = wanted->rigidBody;
    if (!body->pickUpBody || !body->mayPickUp)
        return;
    if ((!wanted || !wanted->isHeld) && HavokEntity_World(body->pickUpBody))
    {
        Entity* const entity = body->entity;
        ActorCapsule* const physics = body->capsule;
        if (wanted)
            Entity_EndCentreOfMassShift(wanted, 1);
        void* const held = body->pickUpBody;
        EntityBodyHuman_StopCarrying(physics);
        physics->carry->heldEntity = static_cast<Entity*>(HavokEntity_UserData(held));
        physics->carry->heldBody = held;
        HavokEntity_SetQuality(held, kHeldQuality);
        EntityBodyHuman_StartCarrying(physics);
        Entity_SetCarried(entity, body->pickUpBody, body->pickUpEntity);
        if (body->pickUpEntity == entity->targetVehicle)
            entity->targetVehicle = nullptr;
    }
    banjoactorBody_SetPickUpPhase(body, 0);
}

// 0x8253DA18
bool banjoactor_PutHeldInContainer(Entity* entity, void* held, Entity* vehicle, const Entity* carried,
                                      const VehicleBlock* container)
{
    constexpr uint16_t kPointInside = 37;
    Vec4 point;
    if (!vehicleBlock_GetPointWorldPlacement(vehicle, container, kPointInside, &point, nullptr, nullptr, nullptr) ||
        !HavokEntity_IsPointNearBox(held, &point))
        return false;
    float angles[3];
    const bool turn = !static_cast<const VehicleBlockContainer*>(container)->keepsOneObject;
    if (turn)
        VehicleBlockContainer_GetFittingAngles(vehicle, container, carried, angles);
    EntityBodyHuman_SetCarryTarget(entity->body->capsule, turn ? angles : nullptr, false, point);
    return true;
}

// 0x8253DCB8
void VehicleBlockContainer_GetFittingAngles(Entity* vehicle, const VehicleBlock* container, const Entity* carried,
                                      float* angles)
{
    constexpr float kMargin = 0.2f;
    constexpr float kEighthTurn = 0.78539819f; // flt_82DA32F4
    constexpr float kQuarterTurn = 1.5707964f;
    Entity_GetWorldAngles(vehicle, angles);

    const Vec4 least = PackedGridPos_ToVector(&container->boxMin);
    const Vec4 most = PackedGridPos_ToVector(&container->boxMax);
    uint32_t cells;
    PackedGridPos_SetFromFloats(&cells, Vec4{most.x - least.x + 1.0f, most.y - least.y + 1.0f,
                                             most.z - least.z + 1.0f, 0.0f});
    const Vec4 turn = kBlockTurns[container->turn];
    uint32_t turned;
    PackedGridPos_Rotate(&turned, &turn, &cells);
    const Vec4 size = PackedGridPos_ToVector(&turned);

    Vec4 min;
    Vec4 max;
    Entity_GetScaledLocalBox(carried, &min, &max);
    if (max.z - min.z + kMargin > size.z)
        angles[0] += kEighthTurn;
    if (max.x - min.x + kMargin > size.x)
        angles[2] += kEighthTurn;
    if (carried->turnsWhenCarried)
        angles[0] += kQuarterTurn;
}
