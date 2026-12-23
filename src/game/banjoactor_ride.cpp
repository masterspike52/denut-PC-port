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
constexpr uint32_t kHangingSeat = 1; // VehicleBlock::flags

bool Drives(const Entity_C40* seat)
{
    return seat->firstPoint && seat->isDriverSeat;
}
bool Hangs(const Entity_C40* seat)
{
    return seat->firstPoint && (seat->flags & kHangingSeat);
}
bool Rides(const Entity_C40* seat)
{
    return seat->firstPoint && !seat->isDriverSeat && !(seat->flags & kHangingSeat);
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
void banjoactor_HandleMessage_helper_823D1448(Entity* entity, BlockMessageVehicleAvailable* message)
{
    auto* const seat = static_cast<Entity_C40*>(message->block);
    if (entity->ride || !banjoactorBody_util_823D11D0(entity, seat, message->placeIndex))
        return;

    Vec4 eye;
    const Vec4* from = nullptr;
    if (!message->ignoresSight && entity->world)
    {
        const EntityAC8* const body = entity->body;
        const Entity* const own = body->entity;
        eye = entity->position;
        eye.y += own->modelScale * body->height * own->scaleY * 0.75f;
        from = &eye;
    }
    if (!banjoactor_util_82541310(message->vehicle, entity, seat, from, message->anyTurn))
        return;
    if (!entity->boardingVehicle || banjoactor_HandleMessage_helper_823D1688(entity, seat, message->preferredKinds) ||
        banjoactor_HandleMessage_helper_823D15B0(entity, message->vehicle, &message->blockPosition, message->hasSecondPlace))
    {
        entity->boardingVehicle = message->vehicle;
        entity->boardingSeat = seat;
        entity->boardingPlace = static_cast<uint16_t>(message->placeIndex);
        entity->unkCAA_actor = static_cast<uint8_t>(message->hasSecondPlace);
        entity->boardingSeatPosition = message->blockPosition;
        entity->boardingPosition = message->localPlacePosition;
        for (int i = 0; i < 3; ++i)
            entity->boardingAngles[i] = message->blockAngles[i];
    }
    message->isHandled = 1;
}

// 0x823D15B0
bool banjoactor_HandleMessage_helper_823D15B0(const Entity* entity, const Entity* vehicle, const Vec4* point,
                                              int32_t places)
{
    constexpr int32_t kPassengerScene = 8; // Entity::unkC9C_actor
    constexpr int32_t kDriver = 2;
    const Entity* const current = entity->boardingVehicle;
    if (vehicle == current)
    {
        if (places && !entity->unkCAA_actor)
            return false;
        if (!places && entity->unkCAA_actor)
            return true;
    }
    else if (entity->unkC9C_actor == kPassengerScene)
    {
        const bool driven = Common_util_8223EBF0(vehicle, kDriver) != 0;
        const bool currentDriven = Common_util_8223EBF0(current, kDriver) != 0;
        if (driven != currentDriven)
            return driven;
    }
    return DistanceSquared(entity->position, *point) < DistanceSquared(entity->position, entity->boardingSeatPosition);
}

// 0x823D1688
bool banjoactor_HandleMessage_helper_823D1688(const Entity* entity, const Entity_C40* seat, int32_t kinds)
{
    if (kinds == 1)
        return false;
    const Entity_C40* const current = entity->boardingSeat;
    if ((kinds & kBetterDriver) && Drives(seat) && (!current || !Drives(current)))
        return true;
    if ((kinds & kBetterHanging) && Hangs(seat) && (!current || !Hangs(current)))
        return true;
    return (kinds & kBetterPassenger) && Rides(seat) && (!current || !Rides(current));
}

// 0x82541310
bool banjoactor_util_82541310(Entity* vehicle, Entity* entity, Entity_C40* seat, const Vec4* from, int32_t ignoresTilt)
{
    constexpr uint32_t kVehicle100 = 0x100;
    constexpr float kLeastUpright = 0.15f;
    constexpr uint32_t kLayers = 2;
    constexpr uint32_t kMask = 4;
    if (vehicle->editorCount > 0 || (vehicle->vehicleFlags & kVehicle100))
        return false;
    if (g_isOnline)
    {
        if (!OwnerAllows(vehicle, entity, Common_util_82617388(seat)))
            return false;
        if ((entity->isGhost != 0) != (vehicle->isGhost != 0))
            return false;
    }
    if (Common_util_82206CB0(entity))
        ignoresTilt = 1;
    if (!ignoresTilt && !(Vec3_Normalize(seat->transform.r[1]).y >= kLeastUpright))
        return false;
    if (!from)
        return true;

    Vec4 to = seat->transform.r[3];
    WorldQuery* const query = Common_util_8223A330(vehicle->world->queries);
    query->collisionLayers = kLayers;
    const int32_t hit = Common_util_82241C30(query, from, &to, kMask, 1, 1);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    return hit != 1;
}

// 0x823A5C58
void Common_util_helper_823A5C58(Entity* entity, int32_t apply)
{
    if (entity->shiftsCenterOfMass)
    {
        entity->shiftsCenterOfMass = 0;
        entity->takesCenterOfMass = 1;
    }
    if (apply && entity->rigidBody && entity->takesCenterOfMass)
    {
        const Vec4 centre = entity->centerOfMass;
        avatar_util_8296AEA8(entity->rigidBody, &centre);
        entity->takesCenterOfMass = 0;
    }
}

// 0x82205AF0
void Common_util_82205AF0(EntityAC8* body)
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
        EntityAC8_6F8* const physics = body->capsule;
        if (wanted)
            Common_util_helper_823A5C58(wanted, 1);
        void* const held = body->pickUpBody;
        Common_util_82343030(physics);
        physics->carry->heldEntity = static_cast<Entity*>(HavokEntity_UserData(held));
        physics->carry->heldBody = held;
        HavokEntity_SetQuality(held, kHeldQuality);
        UsesStr_Carry_MouseSpring(physics);
        entityMindPlayer_util_823D0A58(entity, body->pickUpBody, body->pickUpEntity);
        if (body->pickUpEntity == entity->targetVehicle)
            entity->targetVehicle = nullptr;
    }
    banjoactorBody_util_823CE2D8(body, 0);
}

// 0x8253DA18
bool banjoactor_Slot6_helper_8253DA18(Entity* entity, void* held, Entity* vehicle, const Entity* carried,
                                      const VehicleBlock* container)
{
    constexpr uint16_t kPointInside = 37;
    Vec4 point;
    if (!Common_util_8225BCE8(vehicle, container, kPointInside, &point, nullptr, nullptr, nullptr) ||
        !banjoactor_shared(held, &point))
        return false;
    float angles[3];
    const bool turn = !static_cast<const VehicleBlockContainer*>(container)->keepsOneObject;
    if (turn)
        banjoactor_Slot6_helper_8253DCB8(vehicle, container, carried, angles);
    banjoactor_shared_82343188(entity->body->capsule, turn ? angles : nullptr, false, point);
    return true;
}

// 0x8253DCB8
void banjoactor_Slot6_helper_8253DCB8(Entity* vehicle, const VehicleBlock* container, const Entity* carried,
                                      float* angles)
{
    constexpr float kMargin = 0.2f;
    constexpr float kEighthTurn = 0.78539819f; // flt_82DA32F4
    constexpr float kQuarterTurn = 1.5707964f;
    Common_util_82217FD0(vehicle, angles);

    const Vec4 least = Common_util_82366DC0(&container->boxMin);
    const Vec4 most = Common_util_82366DC0(&container->boxMax);
    uint32_t cells;
    PackedGridPos_SetFromFloats(&cells, Vec4{most.x - least.x + 1.0f, most.y - least.y + 1.0f,
                                             most.z - least.z + 1.0f, 0.0f});
    const Vec4 turn = kBlockTurns[container->turn];
    uint32_t turned;
    vehicleBlock_util_82367368(&turned, &turn, &cells);
    const Vec4 size = Common_util_82366DC0(&turned);

    Vec4 min;
    Vec4 max;
    Common_util_822052E8(carried, &min, &max);
    if (max.z - min.z + kMargin > size.z)
        angles[0] += kEighthTurn;
    if (max.x - min.x + kMargin > size.x)
        angles[2] += kEighthTurn;
    if (carried->unk1B6[1])
        angles[0] += kQuarterTurn;
}
