#include "game/banjoactor.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "core/system_clock.h"
#include "game/achievements.h"
#include "game/actor_body_physics.h"
#include "game/actor_body_reach.h"
#include "game/actor_net_object.h"
#include "game/avatar_callouts.h"
#include "game/avatar_messages.h"
#include "game/avatar_physics.h"
#include "game/avatars_misc_util.h"
#include "game/banjoactor_hit.h"
#include "game/banjoactor_ride.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_mind_drive.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/state_common.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/world_clock.h"
#include "game/world_effects.h"
#include "game/world_path.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using actor_state::ClearFlag;
using actor_state::Flag;
using actor_state::IsLocal;
using actor_state::Send;
using actor_state::SetFlag;

LocalPlayerSphere g_localPlayerSpheres[2];

namespace
{
constexpr int32_t kMsgAvatarSetEnclosedArea = 59; // objMsgId_Avatar_SetEnclosedArea
constexpr uint32_t kLocalPlayers = 2;
constexpr float kHalfPi = 1.5707964f;

struct SetEnclosedAreaMessage : WorldMessage // 8 bytes on the Xbox
{
    int32_t area; // 0x04, the area, 0 for none
};

Object* AsObject(Entity* entity)
{
    return reinterpret_cast<Object*>(entity);
}

bool InOnlineLobby()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

// Whether a player here rides something whose isRewinding is set.
bool RideIsRewinding(const Entity* entity)
{
    return entity->ride && entity->ride->isRewinding && IsLocal(entity) && entity->player;
}

float DistanceSquared(const Vec4& a, const Vec4& b)
{
    const float x = a.x - b.x;
    const float y = a.y - b.y;
    const float z = a.z - b.z;
    return x * x + y * y + z * z;
}

Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + m.r[3].x,
                v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + m.r[3].y,
                v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + m.r[3].z,
                v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + m.r[3].w};
}

// The middle of the body's box, and the larger of its half sizes across x and z.
Vec4 BodyMiddle(void* body, float* reach)
{
    Vec4 min;
    Vec4 max;
    HavokEntity_GetBox(body, &min, &max);
    const Vec4 half{(max.x - min.x) * 0.5f, (max.y - min.y) * 0.5f, (max.z - min.z) * 0.5f, 0.0f};
    *reach = std::max(half.x, half.z);
    return Vec4{min.x + half.x, min.y + half.y, min.z + half.z, 0.0f};
}

// Who's in the ride's first part of the kind, or null.
Entity* PartPassenger(const Entity* ride, int32_t kind)
{
    for (const VehiclePart* part = ride->parts; part < ride->partsEnd; ++part)
    {
        if (part->kind == kind)
            return part->block->firstRider;
    }
    return nullptr;
}

// The player whose entity in the level's game it is, or null.
Profile* GamePlayer(const WorldLevel* level, const Entity* entity)
{
    if (!level->playerEntities)
        return nullptr;
    for (uint32_t value = 0; value < level->sessionPlayerCount; ++value)
    {
        if (level->playerEntities[value] == entity)
            return Session_FindPlayerByValue(static_cast<int32_t>(value));
    }
    return nullptr;
}

// The squares that take a thing away, and those that bring it back.
void LeaveWithEffect(GameWorld* world, Entity* entity)
{
    constexpr int32_t kCalloutLeave = 198;
    new EntityBreakUpEffect(world, entity, 0, 1, nullptr, nullptr, nullptr, nullptr);
    Entity_RunCallouts(entity, kCalloutLeave, nullptr);
}
void AppearWithEffect(GameWorld* world, Entity* entity, Entity* vehicle)
{
    constexpr int32_t kCalloutAppear = 9;
    new EntityGenerateEffect(world, entity, vehicle, 0.5f, 1.0f, 1.5f, 128, 2.0999999f, 0);
    Entity* const shown = vehicle ? vehicle : entity;
    Entity_RunCallouts(shown, kCalloutAppear, nullptr);
    Entity_RemoveFromVisibleList(shown);
}

// Has what it holds go to what it's picked: a vehicle's container, or the top of a thing with the same value.
void PutHeldInReach(Entity* entity, void* held)
{
    constexpr uint32_t kReachVehicle = 8; // ActorReachRecord::flags
    constexpr uint32_t kReachPlace = 0x80;
    constexpr uint32_t kContainerBlocks = 128;
    ActorReachRecord record;
    if (!banjoactor_GetPickedReach(entity, &record))
        return;
    const Entity* const carried = entity->carriedEntity;
    if (record.flags & kReachVehicle)
    {
        if (!record.blockAnswer || !(std::fabs(record.turnToIt) < kHalfPi))
            return;
        BlockMessageCheckForContainers message{};
        WorldMessage_Init(&message, kBlockMsgCheckForContainers);
        message.point = carried->position;
        Vehicle_BroadcastMessageToBlocks(record.entity, &message, kContainerBlocks);
        if (message.container)
            banjoactor_PutHeldInContainer(entity, held, record.entity, carried, message.container);
    }
    else if (record.flags & kReachPlace)
    {
        const int32_t tag = HavokEntity_GetBodyId(held);
        if (tag == -1 || record.bodyId != tag)
            return;
        TargetShape shape;
        Entity_GetBoundingCylinder(record.entity, &shape);
        const Vec4 top{shape.base.x + shape.axis.x, shape.base.y + shape.axis.y, shape.base.z + shape.axis.z,
                       shape.base.w + shape.axis.w};
        if (HavokEntity_IsPointNearBox(held, &top))
            EntityBodyHuman_SetCarryTarget(entity->body->capsule, nullptr, false, top);
    }
}

// Clears the world of what the player had and spawns the picked blueprint near it.
void SpawnPicked(Entity* entity, GameWorld* world)
{
    constexpr int32_t kFoundInShape = 2;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    Vec4 position;
    Vec4 rotation;
    const int32_t place = World_FindRoomForVehicle(world, &entity->pickedBlueprintId, nullptr, nullptr, angles[1], 1, entity,
                                               &position, entity->position, &rotation);
    if (!place)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kVehicleMsgActivateContainerContents);
    const InlineArray& entities = world->level->vehicles;
    Entity* const* const end = InlineArray_End<Entity*>(entities);
    for (Entity* const* entry = InlineArray_Begin<Entity*>(entities); entry < end; ++entry)
        Send(*entry, &message);
    World_RemoveLocalVehicles(world, nullptr, nullptr);
    if (place == kFoundInShape)
    {
        SetEnclosedAreaMessage area;
        WorldMessage_Init(&area, kMsgAvatarSetEnclosedArea);
        area.area = 0;
        Send(entity, &area);
        EnclosedAreas_RemoveEntity(&entity->world->enclosedAreas, entity);
    }
    PlayerBlueprintSpawner spawn(world, &position, &rotation);
    spawn.driver = static_cast<int32_t>(Caff_Address(entity));
    spawn.isRaised = 1;
    spawn.player = entity->player;
    spawn.blueprintId = entity->pickedBlueprintId;
    PlayerBlueprintSpawner_Spawn(&spawn);
    entity->blueprintId = entity->pickedBlueprintId;
}

// Fades the screen out, spawns the picked blueprint behind it and fades back in.
void StepPicked(Entity* entity, GameWorld* world)
{
    if (!entity->pickedBlueprintId)
        return;
    if (entity->isFadingIn)
    {
        if (entity->fadeAmount < 1.0f)
        {
            entity->fadeAmount = std::min(entity->fadeAmount + scene_control::WorldStep(world), 1.0f);
        }
        else
        {
            entity->isFadingIn = 0;
            entity->isFadingOut = 1;
            if (entity->player)
                SpawnPicked(entity, world);
        }
    }
    else if (entity->isFadingOut)
    {
        WorldClock_CountDown(&world->clock, &entity->fadeAmount);
        if (entity->fadeAmount <= 0.0f)
        {
            entity->fadeAmount = 0.0f;
            entity->isFadingOut = 0;
            entity->pickedBlueprintId = 0;
            if (entity->fade)
            {
                entity->fade->isStopped = 1;
                entity->fade = nullptr;
            }
        }
    }
    else
    {
        entity->fade = new ScreenBlurEffect(world, -1.0f, 1.0f, false);
        entity->fade->secondFollowsFade = 1;
        entity->isFadingIn = 1;
        entity->fadeAmount = 0.0f;
    }
    if (ScreenBlurEffect* const fade = entity->fade)
    {
        fade->holdsValues = 1;
        fade->fade = entity->fadeAmount;
        fade->scale = 1.0f;
        fade->secondFade = entity->fadeAmount;
    }
}

const ChallengeGameRecord* FindChallengeRecord(const ChallengeGameRecord* record)
{
    while (record && record->type)
    {
        if (record->type == 1)
            return record;
        record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                   record->size);
    }
    return nullptr;
}

// Whether the entity's player is first of three or more in a game that shows it.
bool LeadsGame(const Entity* entity, const WorldLevel* level)
{
    constexpr uint32_t kPlayerClass = 1;
    constexpr size_t kPlayers = 2; // it takes more than these
    if (MultiplayerObjectMaps_Get(g_slaveParty->netObjects->objectsByClass, kPlayerClass).size() <= kPlayers || !level->gameRecords)
        return false;
    if (level->isTeamGame && FindChallengeRecord(level->gameRecords)->sidePlaceRule)
        return false;
    return entity->player && level->players[Session_LookupPlayerValue(entity->player)].place == 0;
}
} // namespace

// 0x8220CC48
void banjoactor_Step(Entity* entity, GameWorld* world)
{
    if (entity->collisionInfo.contacts.count)
        banjoactorBody_CheckContactHits(entity->body);
    if (HudIndicatorSet* const indicators = entity->indicators)
    {
        for (uint32_t slot = 0; slot < kLocalPlayers; ++slot)
            HudIndicators_ClearPlayer(indicators, slot);
    }
    actor_Step(entity, world);
    if (entity->netObject)
        BanjoactorNetObj_Step(entity->netObject);
    if (entity->body->checksDeepWater || entity->body->waterWatchCount)
        banjoactor_UpdateWaterContact(entity, world);
    entity->boardingVehicle = nullptr;
    entity->boardingSeat = nullptr;
    entity->boardingPlace = 0;
    entity->boardingHasSecondPlace = 0;
    entity->boardsAtOnce = 0;
    if (entity->nearBoltHead)
    {
        entity->lastBoltHead = static_cast<Entity*>(entity->nearBoltHead);
        entity->nearBoltHead = nullptr;
    }
    if (Entity_IsLocalHumanPlayer(entity) && entity->player)
    {
        const uint32_t slot = Player_SlotFromController(entity->player);
        if (slot < kLocalPlayers)
        {
            const Entity* const shown = entity->ride ? entity->ride : entity;
            const float radius = shown->modelScale * shown->scaleZ * shown->sphereRadius;
            LocalPlayerSphere& sphere = g_localPlayerSpheres[slot];
            sphere.middle = TransformPoint(shown->sphereCentre, shown->transform);
            sphere.middle.w = radius * radius * 64.0f;
            sphere.velocity = entity->velocity;
        }
    }
    if (entity->isGarageSpawn && Garage_BeginEntering(world->level->garage, entity, entity->player, 0))
        entity->isGarageSpawn = 0;
    if (entity->isDriveOffPath)
        banjoactor_ReturnToPath(entity);
    if (g_isOnline)
    {
        banjoactor_UpdateScreenCorruption(entity, world);
        banjoactor_AddPlayerIndicators(entity, world);
        banjoactor_UpdateLeaderHologram(entity, world);
        banjoactor_MarkSuperUser(entity);
    }
}

// 0x8221FB18
void banjoactor_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    if (entity->isWarpWaiting)
        banjoactor_TryWarp(entity);
    actor_StepAfterPhysics(entity, world);

    if (auto* const net = static_cast<BanjoactorNetObj*>(entity->netObject); net && net->takenFromRemote)
    {
        if (auto* const made = reinterpret_cast<Entity*>(net->linkedObject); made && made->world)
        {
            GameWorld* const its = made->world;
            actor_SetMind(made, &net->mindAsset);
            actor_SetStrategy(made, &net->strategyAsset, its);
            net->takenFromRemote = 0;
        }
    }

    if (void* const held = entity->carriedBody; held && IsLocal(entity))
    {
        if (banjoactor_MustDropHeld(entity, entity->body, held, entity->carriedEntity))
            actorBody_LetGoOfCarried(entity->body, 1);
        else if (!banjoactor_CarryHeldToPlace(entity, held))
            PutHeldInReach(entity, held);
    }

    banjoactor_FindObstaclesAhead(entity, world);
    if (entity->lastBoltHead)
    {
        const bool seen = banjoactor_CanSeeBoltHead(entity, entity->body, world);
        entity->seenBoltHead = seen ? entity->lastBoltHead : nullptr;
        entity->lastBoltHead = nullptr;
    }
    if (entity->indicatorKind)
    {
        const Vec4 position{entity->indicatorPosition[0], entity->indicatorPosition[1], entity->indicatorPosition[2], entity->indicatorPosition[3]};
        Entity_ShowIndicator(entity, entity->indicatorKind, nullptr, &position, 1);
        entity->indicatorKind = 0;
    }
    StepPicked(entity, world);
}

// 0x823CF970
void banjoactor_TryWarp(Entity* entity)
{
    constexpr int32_t kGunnerPart = 4; // VehiclePart::kind
    constexpr int32_t kGrenadeGunnerPart = 16;
    constexpr uint32_t kMadeFlag = 0x20; // Entity::drawFlags
    GameWorld* const world = entity->world;
    ActorBody* const body = entity->body;
    float angles[3];
    QuaternionToAngles(entity->warpRotation, angles);
    Vec4 at = entity->warpPosition;

    Entity* ride = entity->ride;
    Entity* target = ride;
    Entity* other = nullptr;
    void* havokBody = nullptr;
    const AssetId* blueprint = nullptr;
    if (ride)
    {
        if (entity->warpRemakesVehicle)
        {
            blueprint = &ride->spawnBlueprintId;
            other = PartPassenger(ride, kGunnerPart);
            if (!other)
                other = PartPassenger(ride, kGrenadeGunnerPart);
        }
    }
    else if (entity->buggy)
    {
        target = entity->buggy;
    }
    else
    {
        target = entity;
        if (body->physicsKind)
        {
            havokBody = entity->rigidBody;
        }
        else
        {
            havokBody = body->capsule->characterBody->rigidBody;
            at.y += body->entity->modelScale * body->radius * body->entity->scaleZ;
        }
    }

    if (!entity->warpRemakesVehicle &&
        !Entity_IsClearAt(target, havokBody, 0, 0xFFFFFFFFu, at, entity->warpRotation))
    {
        entity->warpStage = 0;
        entity->isWarpWaiting = entity->warpRetries;
        return;
    }

    SetFlag(body, kActorBodyFlagIsTeleportingToDestination);
    WorldMessage warped;
    WorldMessage_Init(&warped, kMsgActorWarped);
    Send(entity, &warped);
    EnclosedAreas_RemoveEntity(&entity->world->enclosedAreas, entity);
    entity->area = nullptr;
    entity->areaBox = nullptr;

    if (entity->warpHasEffect)
    {
        if (target != entity)
        {
            constexpr int32_t kCalloutLeave = 198;
            new EntityBreakUpEffect(world, ride ? nullptr : target, ride ? entity->warpRemakesVehicle : 0, 1, ride, nullptr,
                              nullptr, nullptr);
            Entity_RunCallouts(ride ? ride : target, kCalloutLeave, nullptr);
        }
        LeaveWithEffect(world, entity);
        if (other)
            LeaveWithEffect(world, other);
    }

    if (entity->warpRemakesVehicle)
    {
        Profile* const player = GamePlayer(world->level, entity);
        if (player)
        {
            World_RemoveLocalVehicles(world, ride, player);
        }
        else
        {
            Entity_LeaveParent(entity, 0);
            if (other)
                Entity_LeaveParent(other, 0);
            if (ride != target)
                Entity_RemoveWithChildren(target, 0);
        }
        BlueprintAssetSpawner spawn(world, blueprint, &entity->warpPosition, &entity->warpRotation);
        spawn.driver = static_cast<int32_t>(Caff_Address(entity));
        spawn.isRaised = 1;
        if (other)
            spawn.secondRider = static_cast<int32_t>(Caff_Address(other));
        Entity* const made = BlueprintSpawner_Spawn(&spawn);
        ride = made;
        target = made;
        if (made)
        {
            made->spawnBlueprintId = spawn.blueprintId;
            made->ownerPlayer = player;
            made->velocity = entity->warpVelocity;
            made->isGhost = 1;
            made->ghostTimeLeft = 5.0f;
            made->savedOpacity = made->colour.w;
            made->colour.w = 0.30000001f;
            made->colourWeight = 1.0f;
            made->drawFlags |= kMadeFlag;
        }
    }
    else
    {
        const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f};
        Entity_MoveToPositionWithVelocity(target, &entity->warpPosition, angles, &entity->warpVelocity, &still, 0);
    }

    if (!entity->warpHasEffect)
    {
        ClearFlag(body, kActorBodyFlagIsTeleportingToDestination);
    }
    else if (!entity->warpRemakesVehicle)
    {
        if (target != entity)
            AppearWithEffect(world, ride ? nullptr : target, ride);
        AppearWithEffect(world, entity, nullptr);
        if (other)
            AppearWithEffect(world, other, nullptr);
    }
    entity->warpStage = 1;
    entity->isWarpWaiting = 0;
}

// 0x823D0068
bool banjoactor_CarryHeldToPlace(Entity* entity, void* held)
{
    constexpr int32_t kIndicatorThere = 55;
    constexpr int32_t kIndicatorAttach = 120;
    constexpr uint32_t kButtonAttach = 0x4000;
    constexpr float kNear = 2.0f;
    const int32_t tag = HavokEntity_GetBodyId(held);
    if (tag == -1)
        return false;
    Vec4 position;
    Vec4 rotation;
    int32_t kind;
    int32_t facing;
    const uint16_t spot =
        LevelPlaces_FindNearestFree(&entity->world->level->places, tag, &entity->position, &entity->rotation,
                                         &position, &rotation, &kind, &facing);
    if (!spot)
        return false;
    if (!HavokEntity_IsPointNearBox(held, &position) || !facing)
    {
        if (kind)
            Entity_ShowIndicator(entity, kIndicatorThere, nullptr, &position, 1);
        return false;
    }

    ActorBody* const body = entity->body;
    float angles[3];
    QuaternionToAngles(rotation, angles);
    EntityBodyHuman_SetCarryTarget(body->capsule, angles, kind != 0, position);
    if (!kind || !(std::sqrt(DistanceSquared(HavokEntity_CenterOfMass(held), position)) < kNear))
        return true;

    Entity* const carried = entity->carriedEntity;
    Vec4 centre = HavokRigidBody_CenterOfMassLocal(held);
    centre.w = 0.0f;
    const Vec4 offset = Quat_Rotate(rotation, centre);
    position = Vec4{position.x - offset.x, position.y - offset.y, position.z - offset.z, position.w - offset.w};
    if (!Entity_IsClearAt(carried, nullptr, 1, 0xFFFFFFFFu, position, rotation))
        return true;
    Entity_ShowIndicator(entity, kIndicatorAttach, nullptr, &position, 0);
    if (body->noInputThisStep || body->noInputCount || !(body->noInputTime <= 0.0f) || !Entity_IsGroupReleased(entity))
        return true;
    entity->blockedButtons |= kButtonAttach;
    if (actor_state::Sample(entity->pad).pressed & kButtonAttach)
    {
        actorBody_LetGoOfCarried(body, 1);
        VehicleMessageAttach attach{};
        WorldMessage_Init(&attach, kVehicleMsgAttachToAttachPoint);
        attach.attachPoint[0] = spot;
        Send(carried, &attach);
    }
    return true;
}

// 0x82258B18
uint16_t LevelPlaces_FindNearestFree(const InlineArray* spots, int32_t tag, const Vec4* position,
                                          const Vec4* rotation, Vec4* outPosition, Vec4* outRotation, int32_t* kind,
                                          int32_t* facing)
{
    constexpr float kFacing = 1.0f;
    float angles[3];
    QuaternionToAngles(*rotation, angles);
    const LevelPlace* nearest = nullptr;
    float nearestDistance = std::numeric_limits<float>::max();
    bool faces = false;
    const auto* const end = InlineArray_End<LevelPlace>(*spots);
    for (const auto* spot = InlineArray_Begin<LevelPlace>(*spots); spot < end; ++spot)
    {
        if (spot->isUsed || static_cast<int32_t>(spot->tag) != tag)
            continue;
        const float distance = std::sqrt(DistanceSquared(spot->position, *position));
        if (!(distance < nearestDistance))
            continue;
        const Vec4 way{spot->position.x - position->x, spot->position.y - position->y, spot->position.z - position->z, 0.0f};
        float yaw;
        Vector3_ToYaw(&yaw, way);
        nearest = spot;
        nearestDistance = distance;
        faces = std::fabs(actor_state::WrapAngle(yaw - angles[1])) < kFacing;
    }
    if (!nearest)
        return 0;
    *outPosition = nearest->position;
    *outRotation = nearest->rotation;
    *kind = nearest->kind;
    *facing = faces;
    return static_cast<uint16_t>(nearest->placeId);
}

// 0x823D0478
bool banjoactor_CanSeeBoltHead(const Entity* entity, const ActorBody* body, GameWorld* world)
{
    constexpr uint32_t kLayers = 26;
    constexpr uint32_t kMask = 4;
    const Entity* const target = entity->lastBoltHead;
    const Entity* const own = body->entity;
    const float height = own->modelScale * own->scaleY * body->height * 0.5f;
    Vec4 from = own->position;
    from.y += height;
    Vec4 up;
    Entity_GetUpAxis(target, &up);
    Vec4 to{target->position.x + up.x * height, target->position.y + up.y * height, target->position.z + up.z * height,
            target->position.w + up.w * height};

    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    *static_cast<const void**>(InlineArray_Push(&query->ignored)) = target;
    *static_cast<const void**>(InlineArray_Push(&query->ignored)) = entity;
    query->collisionLayers = kLayers;
    const int32_t hit = WorldQuery_CastRay(query, &from, &to, kMask, 0, 0);
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    return hit != 1;
}

// 0x823D05A8
bool banjoactor_MustDropHeld(const Entity* entity, const ActorBody* body, void* held, const Entity* carried)
{
    constexpr int32_t kVehicleType = 267;
    constexpr int32_t kModeSwims = 3; // ActorBody::bodyMode
    constexpr int32_t kModeDives = 4;
    constexpr float kFar = 25.0f;
    if (carried->noCarryCount)
        return true;
    if (carried->type == kVehicleType && Vehicle_CountRiders(carried, 1) > 0)
        return true;
    if (Flag(body, kActorBodyFlagIsOnTheFloor) && (body->bodyMode < kModeSwims || body->bodyMode > kModeDives))
    {
        const CastHit& ground = body->contacts[0];
        if (ground.isHit && ground.body == held)
            return true;
    }
    if (Flag(body, kActorBodyFlagIsDropping) || Flag(body, kActorBodyFlagIsJumping))
        return false;
    float reach;
    const Vec4 middle = BodyMiddle(held, &reach);
    reach += kFar;
    return DistanceSquared(middle, entity->position) > reach * reach;
}

// 0x821C5980
bool HavokEntity_IsPointNearBox(void* body, const Vec4* point)
{
    constexpr float kMargin = 8.0f;
    float reach;
    const Vec4 middle = BodyMiddle(body, &reach);
    reach += kMargin;
    return DistanceSquared(*point, middle) <= reach * reach;
}

// 0x822391A8
void HavokEntity_GetBoundingCylinder(void* body, Vec4* base, float* height, float* radius)
{
    Vec4 min;
    Vec4 max;
    HavokEntity_GetBox(body, &min, &max);
    *base = Vec4{(max.x - min.x) * 0.5f + min.x, min.y, (max.z - min.z) * 0.5f + min.z, 0.0f};
    const float x0 = min.x - base->x;
    const float z0 = min.z - base->z;
    const float x1 = max.x - base->x;
    const float z1 = max.z - base->z;
    *radius = std::sqrt(std::max({z0 * z0 + x0 * x0, x1 * x1 + z0 * z0, z1 * z1 + x0 * x0, z1 * z1 + x1 * x1}));
    *height = max.y - min.y;
}

// 0x823CBDD8
void banjoactor_FindObstaclesAhead(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kFilterInfo = 0x19;
    constexpr uint32_t kPropertyLeftOut = 0x2009;
    if (entity->hasLookAhead)
    {
        if (!entity->lookAheadPhantom)
        {
            entity->lookAheadPhantom = static_cast<HavokAabbPhantom*>(
                avatars_misc::NewPhantom(entity->lookAheadMin, entity->lookAheadMax, kFilterInfo));
            HavokWorldObject_SetUserData(entity->lookAheadPhantom, entity);
        }
        if (!HavokPhantom_World(entity->lookAheadPhantom))
            WorldPhysics_AddPhantom(&world->physics, entity->lookAheadPhantom, 1);
    }
    else if (entity->lookAheadPhantom && HavokPhantom_World(entity->lookAheadPhantom))
    {
        WorldPhysics_RemovePhantom(&world->physics, entity->lookAheadPhantom, 1);
    }

    HavokAabbPhantom* const phantom = entity->lookAheadPhantom;
    if (!phantom || !HavokPhantom_World(phantom))
        return;
    entity->obstacles.count = 0;
    entity->obstacles.end = entity->obstacles.data;
    const Vec4 box[2] = {entity->lookAheadMin, entity->lookAheadMax};
    hkpAabbPhantom_SetAabb(phantom, box);
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(phantom); ++i)
    {
        void* const body = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(phantom, i));
        if (!body)
            continue;
        auto* const owner = static_cast<Entity*>(HavokEntity_UserData(body));
        if (owner == entity || (owner && (owner == entity->ride || owner == entity->buggy)))
            continue;
        if (HavokEntity_HasProperty(body, kPropertyLeftOut))
            continue;
        auto* const found = static_cast<DriveObstacle*>(InlineArray_Push(&entity->obstacles));
        HavokRigidBody_GetCurrentPositionAndRotation(body, &found->position, &found->rotation);
        const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
        found->velocity[0] = velocity.x;
        found->velocity[1] = velocity.y;
        found->velocity[2] = velocity.z;
        found->mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
        if (!owner || owner == world->background)
        {
            HavokEntity_GetBoundingCylinder(body, &found->base, &found->height, &found->radius);
        }
        else
        {
            TargetShape shape;
            Entity_GetBoundingCylinder(owner, &shape);
            found->base = shape.base;
            found->height = shape.axis.y;
            found->radius = shape.radius;
        }
        found->isMerged = 0;
    }
}

// 0x8220CA48
void banjoactor_UpdateWaterContact(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kHotWater = 1; // LevelWaterHit::waterKind
    constexpr uint8_t kHotSurface = 12;
    constexpr float kFarOver = 1000.0f;
    constexpr float kFacesDown = 0.89999998f;
    ActorBody* const body = entity->body;
    CastHit& water = body->contacts[2];
    water.isHit = 0;
    water.entity = nullptr;
    water.contactFlags = 0;
    water.body = nullptr;
    water.part = 0;

    const Vec4 position = entity->position;
    Vec4 point = position;
    float surface;
    Vec4 down;
    Vec4 current;
    LevelWaterHit hit;
    if (World_GetWaterAt(world, &position, &surface, &down, &current, &hit))
    {
        ActorCapsule* const physics = body->capsule;
        if (position.y <= surface && current.x * current.x + current.y * current.y + current.z * current.z > 0.0f &&
            physics)
        {
            const float scale = 1.0f / entity->mass;
            physics->decayingPush.x += current.x * scale;
            physics->decayingPush.y += current.y * scale;
            physics->decayingPush.z += current.z * scale;
            physics->decayingPush.w += current.w * scale;
        }
        point.y = surface;
        CastHit_SetFlatSurface(&water, &point, hit.waterKind == kHotWater ? kHotSurface : 0);
        if (surface >= position.y)
            return;
    }

    const EnclosedArea* const area = entity->area;
    if (!area)
        return;
    const EnclosedAreaSurface* const end = InlineArray_End<EnclosedAreaSurface>(world->enclosedAreaSurfaces);
    const EnclosedAreaSurface* entry = InlineArray_Begin<EnclosedAreaSurface>(world->enclosedAreaSurfaces);
    while (entry < end && entry->surfaceKind != area->surfaceKind)
        ++entry;
    if (entry >= end || !entry->hasWater)
        return;
    point = position;
    point.y = position.y + kFarOver;
    if (const EnclosedAreaBox* const box = entity->areaBox)
    {
        const auto* const last = InlineArray_End<EnclosedAreaOccupant>(box->occupants);
        for (const auto* it = InlineArray_Begin<EnclosedAreaOccupant>(box->occupants); it < last; ++it)
        {
            if (it->entity != entity)
                continue;
            if (-box->facing.y > kFacesDown)
                point.y = box->position.y;
            break;
        }
    }
    CastHit_SetFlatSurface(&water, &point, 0);
}

// 0x823D42E8
void CastHit_SetFlatSurface(CastHit* hit, const Vec4* point, uint8_t surface)
{
    hit->position = *point;
    hit->normal = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    hit->shapeKind = 0;
    hit->unk34 = 64;
    hit->unk38 = 1;
    for (Vec4& corner : hit->shapePoints)
        corner = *point;
    hit->shapePoints[0].x -= 1.0f;
    hit->shapePoints[1].x += 1.0f;
    hit->shapePoints[2].z += 1.0f;
    hit->surface = surface;
    hit->surfaceFlags = 0;
    hit->bone = 0;
    hit->isHit = 1;
}

// 0x823D43C8
void banjoactor_UpdateScreenCorruption(Entity* entity, GameWorld* world)
{
    constexpr float kLength = 10.0f;
    constexpr uint32_t kKind = 2;
    if (!RideIsRewinding(entity))
    {
        if (entity->screenCorruption)
        {
            entity->screenCorruption->isStopped = 1;
            entity->screenCorruption = nullptr;
        }
    }
    else if (!entity->screenCorruption)
    {
        const uint32_t slot = Player_SlotFromController(entity->player);
        entity->screenCorruption = new ScreenCorruptionEffect(world, true, kLength, kKind, static_cast<int32_t>(slot));
        ScreenCorruptionEffect_PlaceLines(entity->screenCorruption);
    }
}

// 0x823125E8
void ScreenCorruptionEffect_PlaceLines(ScreenCorruptionEffect* effect)
{
    constexpr int32_t kKind1Lines = 3;
    ScreenCorruptionEffect::Lines& lines = effect->lineState;
    for (int32_t i = 0; static_cast<float>(i) < lines.lineCount; ++i)
    {
        ScreenCorruptionEffect::Line& line = lines.lines[i];
        line.centre = static_cast<float>(i) * 0.66666669f - 0.89999998f;
        line.halfHeight = 0.12f;
        line.uStart = 0.0f;
        line.isThin = i < kKind1Lines;
        lines.drift = actor_state::Random() * 0.039999999f - 0.02f;
    }
}

// 0x823D4738
void banjoactor_AddPlayerIndicators(Entity* entity, GameWorld* world)
{
    constexpr int32_t kIndicatorPlayer = 65;
    if (entity->hasPlayerIndicators)
        return;
    int32_t type = kIndicatorPlayer;
    if (!InOnlineLobby())
    {
        const MultiplayerObject* const player = entity->netObject ? entity->netObject->player : nullptr;
        if (!player)
            return;
        type = Multiplayer_IsTeamGame() ? g_sideColourIndicators[player->side] : g_playerColourIndicators[player->colour];
    }
    for (uint32_t slot = 0; slot < kLocalPlayers; ++slot)
    {
        Profile* const local = Session_GetLocalPlayerInSlot(slot, false);
        if (entity->player && local && entity->player != local)
        {
            HudIndicators_Add(world, world->level->indicators.levelSet, local, AsObject(entity), nullptr, type, 1, 0,
                              nullptr, false);
        }
    }
    entity->hasPlayerIndicators = 1;
}

// 0x823D44B8
void banjoactor_UpdateLeaderHologram(Entity* entity, GameWorld* world)
{
    constexpr uint64_t kInterval = 1000;
    if (InOnlineLobby())
        return;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (now - entity->hologramTime < kInterval)
        return;
    entity->hologramTime = now;
    const int32_t shown = !RideIsRewinding(entity) && LeadsGame(entity, world->level);
    if (shown && !entity->hologram)
    {
        AssetId texture;
        NamedAssets_Find("position1texture", &texture);
        // The Xbox passes the unset v77 as the position, which goes unused with an entity given.
        entity->hologram = new HologramEffect(world, entity, &texture, nullptr, nullptr, nullptr, 0.0f, 10.0f, 200.0f,
                                           1.5f, 6.0f, Vec4{}, 1, 0, 0);
    }
    if (entity->hologram && entity->hologram->wantsShown != shown)
    {
        entity->hologram->wantsShown = shown;
        LevelScript_RecordHologramShown(entity->hologram);
    }
}

// 0x823D4898
void banjoactor_MarkSuperUser(Entity* entity)
{
    constexpr int32_t kModeLocal = 3; // MultiplayerSession::mode
    constexpr int32_t kStatusSuperUser = 2;
    constexpr uint8_t kModelValue = 3;
    if (entity->isSuperUserChecked || g_slaveParty->mode == kModeLocal)
        return;
    const Profile* const player = entity->player;
    if (!player)
        return;
    if ((!player->isLocal || !player->isAI) && !player->isSignedOut)
    {
        const auto status = static_cast<uint32_t>(UserStatusCache_Query(UserStatusCache_Get(), player->xuid));
        if (status > kStatusSuperUser)
            return;
        if (status == kStatusSuperUser)
            Entity_SetModelValue(entity, kModelValue, 1, false);
    }
    entity->isSuperUserChecked = 1;
}

// 0x823D4958
void banjoactor_ReturnToPath(Entity* entity)
{
    constexpr float kSpeed = 30.0f;
    constexpr int32_t kLast = 2; // the oldest place kept
    WorldPathFollower* const path = entity->mind->pathFollower;
    Entity* const ride = entity->ride ? entity->ride : entity;
    Vec4 velocity{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4 at;
    float angles[3];
    if (entity->hasPastPositions)
    {
        at = entity->pastPositions[kLast];
        for (int i = 0; i < 3; ++i)
            angles[i] = entity->pastAngles[kLast][i];
    }
    else if (path)
    {
        const WorldPathPoint* const point = path->lastFoundSegment->startPoint;
        at = point->innerPoint;
        Vector3_ToPitchYaw(&angles[0], &angles[1], point->direction);
        angles[2] = 0.0f;
    }
    else
    {
        at = ride->position;
        Entity_GetWorldAngles(ride, angles);
    }
    if (entity->ride && Vehicle_GetTravelKind(entity->ride) == 1)
        velocity = Vector3_MoveAlongAngles(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angles[0], angles[1], kSpeed);
    at.y = at.y - ride->capsuleBase.y * (ride->modelScale * ride->scaleZ) + 1.0f;
    Entity_StartWarp(entity, &at, angles, &velocity, 1, 1);
    if (path)
    {
        WorldPathSegment* const segment = path->lastFoundSegment;
        path->hasStarted = 1;
        path->aimSegment = segment;
        path->segment = segment;
        path->aimFraction = 0.99900001f;
        path->distance = segment->startDistance;
        path->aimPoint = segment->endPoint->position;
    }
    entity->isDriveOffPath = 0;
}
