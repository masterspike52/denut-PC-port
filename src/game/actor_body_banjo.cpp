#include "game/actor_body_banjo.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/actor_body_carry.h"
#include "game/actor_body_reach.h"
#include "game/actor_body_ride.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatars_nutty_acres.h"
#include "game/banjoactor.h"
#include "game/banjoactor_hit.h"
#include "game/banjoactor_ride.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/game_mode.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/player_stats.h"
#include "game/profiles.h"
#include "game/rope_ends.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_drive.h"
#include "game/state_misc.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace actor_state;

namespace
{
constexpr int32_t kObjMsgAvatarSetEnclosedArea = 59;   // objMsgId_Avatar_SetEnclosedArea
constexpr int32_t kObjMsgBanjoAvatarInContainer = 197; // objMsgId_Banjo_Avatar_InContainer
constexpr int32_t kBodyIsEntitys = 1;                  // ActorBody::physicsKind

// ActorBody::pickUpPhase.
constexpr uint32_t kHoldNone = 0;
constexpr uint32_t kHoldAsking = 1;
constexpr uint32_t kHoldAllowed = 2;

constexpr float kMostSlide = 0.5f;         // ActorBody::slideAmount at the most
constexpr float kSteepestGround = 0.43633232f; // 25 degrees
constexpr uint32_t kSlipperyFlags = 0x8000800; // CastHit::surfaceFlags
constexpr uint32_t kSlopeFlag = 0x10;
constexpr uint32_t kGroundMask = 4;
constexpr int32_t kHotSurface = 12;
constexpr uint32_t kSeatOverWater = 0x20; // VehicleBlock::flags
constexpr uint32_t kBlockSeat = 8;        // VehicleBlockEntry::flags
constexpr uint32_t kRiddenFilterInfo = 20;
constexpr uint32_t kRiddenProperty = 0x2026;

constexpr uint32_t kAttackFacing = 1; // it throws the way the attacker faces
constexpr uint32_t kAttackThrows = 8;

const int32_t kKeepPlaceFlags[5] = {kActorBodyFlagIsInVehicle, kActorBodyFlagIsWaterBased, kActorBodyFlagIsFlying, // 0x82121C20
                                   kActorBodyFlagIsGrabbingLedge, kActorBodyFlagIsAttacking};
const int32_t kFallOrDropFlags[2] = {kActorBodyFlagIsDropping, kActorBodyFlagIsFalling}; // 0x82121C34

struct SetEnclosedAreaMessage : WorldMessage // 8 bytes on the Xbox
{
    int32_t area; // 0x04, the area, 0 for none
};
struct InContainerMessage : WorldMessage // 16 bytes on the Xbox
{
    int32_t isInside; // 0x04, set as it goes in, clear as it comes out
    uint8_t unk08[4];
    const VehicleBlock* container; // 0x0C, the container
};

// A world query skipping one thing, let go of as the callers do.
struct Query
{
    Query(GameWorld* world, void* skip) : entry(WorldQueries_ClaimQuery(world->queries))
    {
        *static_cast<void**>(InlineArray_Push(&entry->ignored)) = skip;
    }
    ~Query()
    {
        entry->ignored.count = 0;
        entry->ignored.end = entry->ignored.data;
        entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    }

    WorldQuery* entry;
};

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

bool HasState(const ActorBody* body, int32_t state)
{
    return body->states.states && actorBody_FindState(&body->states, state);
}

// It's in water it doesn't ignore.
bool InWater(const ActorBody* body)
{
    return body->isUnderwater && !Flag(body, kActorBodyFlagSupressWater);
}

void KeepPlace(ActorBody* body)
{
    const Vec4& position = body->entity->position;
    body->fallStartPosition[0] = position.x;
    body->fallStartPosition[1] = position.y;
    body->fallStartPosition[2] = position.z;
}

// The part of an object tag's name after its last '_'.
const char* TagSuffix(int32_t tag)
{
    const char* const name = tag ? kObjectTags[tag - 1] : g_nullObjectTag;
    const char* const last = std::strrchr(name, '_');
    return last ? last + 1 : name + 1;
}

// The attack its state has: a name of 64 bytes, then these.
uint8_t AttackType(const ActorBody* body)
{
    return body->currentAttack ? static_cast<uint8_t>(body->currentAttack[0x40]) : 0;
}
uint32_t AttackFlags(const ActorBody* body)
{
    uint32_t flags = 0;
    if (body->currentAttack)
        std::memcpy(&flags, body->currentAttack + 0x5C, sizeof(flags));
    return flags;
}

// The body its wrench holds, or null.
void* HeldBody(const ActorBody* body)
{
    return body->capsule && body->capsule->carry ? body->capsule->carry->heldBody : nullptr;
}

// The entity its wrench holds and isn't letting go of, or null.
Entity* HeldEntity(const ActorBody* body)
{
    const ActorWrenchCarry* const carry = body->capsule ? body->capsule->carry : nullptr;
    return carry && carry->spring && !carry->letsGo ? carry->heldEntity : nullptr;
}

// Starts the camera's segment over at the camera, in the group; the Xbox writes through null without one.
void ResetCameraSegment(const Entity* entity, EnclosedArea* group)
{
    const Camera& camera = entity->camera->camera;
    InlineArray& segments = entity->world->enclosedAreaSegments;
    for (auto* segment = InlineArray_Begin<EnclosedAreaSegment>(segments);
         segment < InlineArray_End<EnclosedAreaSegment>(segments); ++segment)
    {
        if (segment->owner != &camera)
            continue;
        segment->end = camera.position;
        segment->start = camera.position;
        segment->area = group;
        segment->box = nullptr;
        return;
    }
}

EnclosedArea* FindArea(GameWorld* world, int32_t area)
{
    if (!area)
        return nullptr;
    for (auto* group = InlineArray_Begin<EnclosedArea>(world->enclosedAreas);
         group < InlineArray_End<EnclosedArea>(world->enclosedAreas); ++group)
    {
        if (group->areaId == area)
            return group;
    }
    return nullptr;
}

// Looks for water round the entity, and has the body start in its waterStartState when it's put down in some.
void StartInWater(ActorBody* body, Entity* entity, GameWorld* world)
{
    banjoactor_UpdateWaterContact(entity, world);
    actorBody_UpdateIsUnderwater(body, entity);
    if (InWater(body) && !entity->boardingVehicle)
        body->insertState = body->waterStartState;
}

void EndBurning(ActorBody* body)
{
    CalloutEffects_Stop(body->entity, &body->slideEffects);
    body->slideEffectsRun = 0;
}

// objMsgId_Banjo_Actor_EnterVehicle: takes the seat named, else the one by it, and changes to the state for it.
void EnterVehicle(ActorBody* body, Entity* entity, const VehicleMessageEnterVehicle* message)
{
    entity->boardingPlace = 0;
    entity->boardingVehicle = nullptr;
    entity->boardingSeat = nullptr;
    entity->boardingHasSecondPlace = 0;
    entity->boardsAtOnce = 0;

    const VehicleSeat* const seat = message->seat;
    if (seat && banjoactor_CanSitInSeat(entity, seat, 0))
    {
        entity->boardingSeat = const_cast<VehicleSeat*>(seat);
        entity->boardingVehicle = message->vehicle;
        entity->boardingSeatPosition = seat->transform.r[3];
        VehicleSeat_GetRiderPlacement(seat, seat->firstPoint, &entity->boardingPosition, entity->boardingAngles);
    }
    else
    {
        Entity* const vehicle = message->vehicle;
        int32_t found = 0;
        for (const VehicleBlockEntry* block = InlineArray_Begin<VehicleBlockEntry>(vehicle->blockList);
             block < InlineArray_End<VehicleBlockEntry>(vehicle->blockList); ++block)
        {
            if (block->flags & kBlockSeat)
                found |= vehicleBlock_OfferFreePlaces(block->block, vehicle, reinterpret_cast<Object*>(entity), 2, 1, 0);
        }
        if (!found || entity->boardingVehicle != vehicle || !entity->boardingSeat->firstPoint ||
            !entity->boardingSeat->isDriverSeat)
            return;
    }

    int32_t state = 0;
    switch (Seat_GetRole(entity->boardingSeat))
    {
    case 2:
        state = 35;
        break;
    case 4:
        state = 36;
        break;
    case 8:
        state = 38;
        break;
    case 16:
        state = 37;
        break;
    }
    if (!HasState(body, state))
        return;
    entity->boardsAtOnce = message->entersAtOnce != 0;
    if (state)
        actorBody_ChangeState(body, state);
}
} // namespace

// 0x823CCAC8
const ObjectClass* BanjoactorBody_GetClass()
{
    static const ActorBodyClass objectClass = []
    {
        ActorBodyClass table{};
        banjoactorBody_InitClass(&table);
        return table;
    }();
    return &objectClass;
}

// 0x823CCB20
void banjoactorBody_InitClass(ActorBodyClass* table)
{
    actorBody_InitClass(table);
    table->getSize = banjoactorBody_GetSize;
    table->init = banjoactorBody_Init;
    table->destroy = banjoactorBody_Destroy;
    table->handleMessage = banjoactorBody_HandleMessage;
    table->step = banjoactorBody_Step;
    table->endStep = banjoactorBody_EndStep;
    table->move = ObjectClass_ReturnOne;
    table->lateStep = banjoactorBody_LateStep;
    table->getStandState = banjoactorBody_GetStandState;
    table->getWalkState = banjoactorBody_GetWalkState;
    table->getKnockDownState = banjoactorBody_GetKnockDownState;
}

// 0x82436D48
void banjoactorBody_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ActorBody);
    sizes->paramsSize = sizeof(BanjoactorBodyParams);
}

// 0x823CDF88
int32_t banjoactorBody_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const body = static_cast<ActorBody*>(object);
    const auto* const params = static_cast<const BanjoactorBodyParams*>(createParams);
    body->canBeSuckedUp = params->canBeSuckedUp;
    body->leapsWithoutTurning = params->leapsWithoutTurning;
    body->climbPoleHeight = -1.0f;
    body->damageColumn = -1;
    body->alongTightrope = -1.0f;
    body->climbPole = nullptr;
    body->tightrope = nullptr;
    body->jumpedOntoTightrope = 0;
    body->tracksFallStart = HasState(body, 51);
    KeepPlace(body);
    if (!HasState(body, 115))
    {
        ++body->noSlideCount;
        body->slideRestarted = 1;
        body->slideAmount = 0.0f;
        actorBody_ApplySlideAmount(body);
    }
    banjoactorBody_CreateCarryAnimSet(body, params);
    if (params->rideAsset)
        body->rideAsset = params->rideAsset;
    return 1;
}

// 0x823CE0A8
void banjoactorBody_Destroy(Object* object)
{
    auto* const body = static_cast<ActorBody*>(object);
    if (body->buddy)
    {
        Mem_Free(body->buddy);
        body->buddy = nullptr;
    }
}

// 0x82226750
void banjoactorBody_HandleMessage(Object* object, void* message)
{
    auto* const body = static_cast<ActorBody*>(object);
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarEscapedBackground:
        if (!g_isOnline || !entity->netObject)
            Entity_Die(entity);
        else if (NetObj_IsLocal(entity->netObject))
            SlaveParty_Leave(46);
        break;
    case kMsgAvatarHitByActor:
    {
        actorBody_HandleMessage(object, message);
        auto* const hit = static_cast<WorldMessageHitByActor*>(message);
        if (!hit->wasTaken)
            banjoactorBody_TakeHitByActor(body, hit);
        return;
    }
    case kObjMsgAvatarMoveToPosition:
    {
        const auto* const move = static_cast<const ActorMoveToMessage*>(message);
        Entity_SetPositionAndAngles(entity, &move->position, move->angles);
        KeepPlace(body);
        if (body->checksDeepWater || body->waterWatchCount)
        {
            banjoactor_UpdateWaterContact(entity, entity->world);
            actorBody_UpdateIsUnderwater(body, entity);
        }
        if (body->waterStartState)
            StartInWater(body, entity, entity->world);
        if (entity->camera)
        {
            EnclosedArea* group = nullptr;
            if (move->cameraGroup)
                group = reinterpret_cast<EnclosedArea*>(Caff_Pointer(static_cast<uint32_t>(move->cameraGroup)));
            ResetCameraSegment(entity, group);
        }
        actorBody_LetGoOfCarried(body, 0);
        break;
    }
    case kObjMsgAvatarSceneInsert:
    {
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        if (body->airStartState && banjoactorBody_FindGroundBelow(body, world) > 5.0f)
            body->insertState = body->airStartState;
        if (body->waterStartState)
            StartInWater(body, entity, world);
        actorBody_HandleMessage(object, message);
        banjoactorBody_InitStats(body, entity);
        if (body->physicsKind == kBodyIsEntitys)
            actorBody_HandleRideMessage(body, message);
        return;
    }
    case kObjMsgAvatarSceneInsertHavok:
        actorBody_HandleMessage(object, message);
        if (body->physicsKind == kBodyIsEntitys)
        {
            HavokEntity_SetFilterInfo(entity->rigidBody, kRiddenFilterInfo);
            hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, entity->rigidBody, 0, 1);
            hkpWorldObject_AddProperty(entity->rigidBody, kRiddenProperty, 1);
        }
        return;
    case kObjMsgAvatarSetEnclosedArea:
        if (entity->camera)
        {
            const int32_t area = static_cast<const SetEnclosedAreaMessage*>(message)->area;
            ResetCameraSegment(entity, FindArea(entity->world, area));
        }
        break;
    case kObjMsgAvatarSuckUpQuery:
        if (body->canBeSuckedUp && !Entity_GetDroneActionKind(entity) && !entity->removalLink.prev &&
            !Flag(body, kActorBodyFlagUnderSuckUpControl) && body->state)
            actorBody_ChangeState(body, 124);
        break;
    case kObjMsgSceneAvatarInserted:
        if (body->physicsKind == kBodyIsEntitys)
            actorBody_HandleRideMessage(body, message);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == body->pickUpEntity)
        {
            body->pickUpEntity = nullptr;
            banjoactorBody_SetPickUpPhase(body, kHoldNone);
        }
        if (body->physicsKind == kBodyIsEntitys)
            actorBody_HandleRideMessage(body, message);
        if (removed == entity)
        {
            if (body->slideEffectsRun)
                EndBurning(body);
        }
        else if (body->rideVehicle && removed == body->rideVehicle)
        {
            body->rideVehicle = nullptr;
        }
        break;
    }
    case kObjMsgSceneMoveToPositionHavok:
        if (static_cast<const StateEntityMessage*>(message)->entity == entity->carriedEntity)
            actorBody_LetGoOfCarried(body, 1);
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const removed = static_cast<const WorldMessageRigidBody*>(message)->body;
        const void* const held = HeldBody(body);
        if (held && (!removed || removed == held))
            actorBody_LetGoOfCarried(body, 1);
        if (body->pickUpBody && (!removed || removed == body->pickUpBody))
        {
            body->pickUpBody = nullptr;
            banjoactorBody_SetPickUpPhase(body, kHoldNone);
        }
        break;
    }
    case kMsgBanjoActorEnterBuggy:
        if (HasState(body, 34))
        {
            entity->boardsAtOnce = 1;
            entity->buggy = static_cast<const StateEntityMessage*>(message)->entity;
            actorBody_ChangeState(body, 34);
        }
        break;
    case kMsgBanjoActorEnterVehicle:
        if (entity->removalLink.prev)
            break;
        EnterVehicle(body, entity, static_cast<const VehicleMessageEnterVehicle*>(message));
        return;
    case kObjMsgBanjoAvatarInContainer:
    {
        const auto* const container = static_cast<const InContainerMessage*>(message);
        PutFlag(body, kActorBodyFlagIsInContainer, container->isInside != 0);
        entity->containerVehicle = container->isInside ? container->container->vehicle : nullptr;
        break;
    }
    case kVehicleMsgShouldApplyContainerEffect:
        if (body->capsule && body->capsule->entity->noCarryCount)
            static_cast<VehicleMessageContainerEffect*>(message)->shouldApply = 0;
        break;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick =
            body->physicsKind == kBodyIsEntitys && !entity->buggy;
        return;
    case kVehicleMsgVehicleDrop:
        if (static_cast<const VehicleMessageEntity*>(message)->entity == HeldEntity(body))
            actorBody_LetGoOfCarried(body, 0);
        break;
    }
    actorBody_HandleMessage(object, message);
}

// 0x82227CC0
void banjoactorBody_Step(Object* object, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const body = static_cast<ActorBody*>(object);
    banjoactorBody_UpdateSliding(body);
    actorBody_Step(object, entity, world, pad);
    if (body->pickUpPhase == kHoldNone && body->pickUpBody)
        banjoactorBody_SetPickUpPhase(body, kHoldAsking);
    if (body->pickUpPhase == kHoldAsking)
        banjoactorBody_RequestPickUp(body);
    banjoactorBody_UpdateBuddy(body);
    banjoactorBody_UpdateDrowningAndBurning(body);
}

// 0x8220FFA0
void banjoactorBody_EndStep(Object* object, Entity* entity, GameWorld* world)
{
    auto* const body = static_cast<ActorBody*>(object);
    actorBody_EndStep(object, entity, world);
    if (Flag(body, kActorBodyFlagNoAttackUntilLanded) &&
        (Flag(body, kActorBodyFlagIsOnTheFloor) || body->abilityDelays[7] <= 0.0f))
    {
        ClearFlag(body, kActorBodyFlagNoAttackUntilLanded);
        body->abilityDelays[7] = 0.0f;
    }
    if (body->tracksFallStart && !Flag(body, kActorBodyFlagIsFalling) &&
        (actorBody_IsNearFloor(body, 0.15000001f) || actorBody_HasAnyFlag(body, kKeepPlaceFlags, 5)))
        KeepPlace(body);
}

// 0x82206908
void banjoactorBody_LateStep(Object* object, Entity* entity, GameWorld* world)
{
    banjoactorBody_PickUpWhenAllowed(static_cast<ActorBody*>(object));
    banjoactor_UpdateReach(entity, world);
    actorBody_LateStep(object, entity, world);
}

// 0x823CE570
int32_t banjoactorBody_GetStandState(Object* object)
{
    const auto* const body = static_cast<const ActorBody*>(object);
    if (InWater(body) || body->bodyMode == 3)
    {
        const CastHit& water = body->contacts[2];
        if (!Flag(body, kActorBodyFlagSupressWater) && water.isHit &&
            (body->floatDepth + body->entity->position.y + 2.0f >= water.position.y || body->bodyMode == 3) && HasState(body, 141))
            return 141;
        if (HasState(body, 130))
            return 130;
    }
    if (!Flag(body, kActorBodyFlagIsOnTheFloor) && HasState(body, 43) && actorBody_IsOverDrop(body, 1.0f))
        return 43;
    return actorBody_GetStandState(object);
}

// 0x823CE6D8
int32_t banjoactorBody_GetWalkState(Object* object)
{
    const auto* const body = static_cast<const ActorBody*>(object);
    if (!Flag(body, kActorBodyFlagIsOnTheFloor) && HasState(body, 43) && actorBody_IsOverDrop(body, 1.0f))
        return 43;
    return actorBody_GetWalkState(object);
}

// 0x823CE758
int32_t banjoactorBody_GetKnockDownState(Object* object)
{
    const auto* const body = static_cast<const ActorBody*>(object);
    return body->physicsKind == kBodyIsEntitys ? body->mover->deathState : 89;
}

// 0x82227F18
void banjoactorBody_UpdateSliding(ActorBody* body)
{
    const ActorCapsule* const physics = body->capsule;
    if (body->noSlideCount || !physics)
        return;
    const Entity* const entity = body->entity;
    const CastHit& ground = body->contacts[0];
    const bool onFloor = Flag(body, kActorBodyFlagIsOnTheFloor);
    if (!body->slideRestarted && (onFloor || (physics->slidesWithoutFloor && ground.isHit)) && !Flag(body, kActorBodyFlagIsWaterBased))
    {
        bool slides = false;
        if (ground.isHit)
        {
            if (ground.surfaceFlags & kSlipperyFlags)
            {
                slides = true;
            }
            else if (ground.surfaceFlags & kSlopeFlag)
            {
                const float up = onFloor ? physics->floorNormal.y : ground.normal.y;
                slides = up < Math_PolynomialCos(physics->maxSlope);
            }
            else
            {
                slides = Dot3(ground.normal, CastHit_GetFaceNormal(&ground)) < 0.82f &&
                         ground.normal.y < Math_PolynomialCos(kSteepestGround) &&
                         (!physics->ground.isHit || physics->ground.position.y + 0.4f < entity->position.y);
            }
        }
        if (!slides)
            body->slideAmount = 0.0f;
        else if (actorBody_HasAnyFlag(body, kFallOrDropFlags, 2))
            body->slideAmount = kMostSlide;
        else
            body->slideAmount = std::min(body->slideAmount + entity->frameTime, kMostSlide);
    }
    actorBody_ApplySlideAmount(body);
    body->slideRestarted = 0;
}

// 0x822280D8
void banjoactorBody_UpdateDrowningAndBurning(ActorBody* body)
{
    Entity* const entity = body->entity;
    bool burns = body->regeneratesHealth && !body->isRecovering && banjoactorBody_CanDrownOrBurn(body, entity);
    const bool seatInWater = entity->seat && InWater(body);
    if (burns)
    {
        const bool drowns = Flag(body, kActorBodyFlagIsWaterBased) && !Flag(body, kActorBodyFlagIsAtWaterTop) &&
                            !Flag(body, kActorBodyFlagIgnoreAir) && entity->world->gravityScale * body->gravityScale <= 0.0f;
        if (drowns || (seatInWater && !(entity->seat->flags & kSeatOverWater)))
        {
            actorBody_TakeDamage(body, entity->frameTime * 0.25f);
            if (body->isRecovering)
            {
                banjoactorBody_EnterHurtState(body, 45, 0.0f, 0);
                burns = false;
            }
        }
    }
    if (burns && (body->floorSurface & 0xFF) != kHotSurface)
    {
        const CastHit& water = body->contacts[2];
        burns = (body->bodyMode == 3 || body->bodyMode == 4 || (entity->seat && InWater(body))) && water.isHit &&
                water.surface == kHotSurface;
    }
    if (!burns)
    {
        if (body->slideEffectsRun)
        {
            EndBurning(body);
            Entity_RunCallouts(entity, 65, nullptr);
        }
        return;
    }

    const float dt = entity->frameTime;
    actorBody_TakeDamage(body, dt * 0.75f);
    body->slideCalloutDelay -= dt;
    if (body->slideCalloutDelay <= 0.0f)
    {
        body->slideCalloutDelay = Random() + 1.0f;
        Entity_RunCallouts(entity, 66, nullptr);
    }
    if (Entity_IsLocalHumanPlayer(entity))
    {
        RumbleMotors& pad = g_rumbleMotors[entity->player->padIndex];
        pad.requestedLevels[0] = std::max(pad.requestedLevels[0], 0.12f);
        pad.requestedLevels[1] = std::max(pad.requestedLevels[1], 0.22f);
    }
    if (body->isRecovering)
        banjoactorBody_EnterHurtState(body, 70, 0.0f, 0);
    if (body->slideEffectsRun)
    {
        CalloutEffects_MoveToEntity(entity, &body->slideEffects);
    }
    else
    {
        if (entity->world)
            AvatarCallout_RunWithId(entity->callouts, 64, AvatarCallout_RunKeepingEffects, nullptr, entity, &body->slideEffects);
        body->slideEffectsRun = 1;
    }
}

// 0x823CCBC0
bool banjoactorBody_CanDrownOrBurn(const ActorBody* body, const Entity* entity)
{
    if (!IsLocal(entity) || !Entity_IsGroupReleased(entity) || entity->screenCorruption)
        return false;
    return (!body->noInputThisStep && !body->noInputCount && body->noInputTime <= 0.0f) || Flag(body, kActorBodyFlagIsEditingVehicle);
}

// 0x823CCC80
void banjoactorBody_TakeHitByActor(ActorBody* body, WorldMessageHitByActor* message)
{
    Entity* const attacker = message->attacker;
    const Entity* const own = body->entity;
    const ActorBody* const attack = attacker->body;
    const Array* const hits = message->hits;
    const auto* const first = reinterpret_cast<const CastHit*>(hits->begin);
    const auto* const end = reinterpret_cast<const CastHit*>(hits->end);

    ActorHit record{};
    record.position = message->point;
    Vec4 normal{0.0f, 0.0f, 0.0f, 0.0f};
    for (const CastHit* hit = first; hit < end; ++hit)
    {
        normal.x += hit->normal.x;
        normal.y += hit->normal.y;
        normal.z += hit->normal.z;
    }
    const float length = Length3(normal);
    if (length != 0.0f)
        normal = Vec4{normal.x / length, normal.y / length, normal.z / length, 0.0f};
    record.normal = normal;
    record.impulse = message->direction;
    record.hitter = attacker;
    record.attacker = attacker;
    record.blamedEntity = attacker;
    record.damageScale = 1.0f;
    record.attackKind = AttackType(attack);
    record.hitBone = static_cast<uint8_t>(first->bone);
    record.unk74 = record.attackKind == 2 ? 2 : 1;
    record.hits = hits;
    if ((AttackFlags(attack) & kAttackThrows) && !Entity_GetDroneActionKind(own) && !body->noCollisionCount)
        record.throwsTarget = 1;

    float yaw = 0.0f;
    if (AttackFlags(attack) & kAttackFacing)
    {
        float angles[3];
        Entity_GetWorldAngles(attacker, angles);
        yaw = angles[1];
    }
    else
    {
        const bool byBox = body->hitReactions && body->hitReactions->usesBoxDirection && own->targetBox;
        const Vec4& to = byBox ? own->targetBox->shape.base : own->position;
        const Vec4& from = attacker->position;
        Vector3_ToYaw(&yaw, Vec4{to.x - from.x, to.y - from.y, to.z - from.z, 0.0f});
    }
    record.direction = Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, yaw, 1.0f);
    record.tellsAttacker = 1;
    record.damageRow = attack->attackDamageRow;

    ActorHitResult out{};
    banjoactorBody_TakeHit(body, &record, &out);
    banjoactorBody_ShowHit(body, &record, &out);
    message->wasTaken = 1;
}

// 0x823CDC18
void banjoactorBody_EnterHurtState(ActorBody* body, int32_t state, float angle, int16_t bone)
{
    Entity* const entity = body->entity;
    if (entity->entityKind == 5)
        Entity_RunCallouts(entity, 159, nullptr);
    body->dizzyTime = body->physicsKind == kBodyIsEntitys ? Entity_GetStat(entity, 32) : 0.0f;
    actorBody_LetGoOfCarried(body, 0);
    if (!state || !actorBody_ChangeState(body, state) || !body->hitReactions)
        return;
    if (const EntityAnimEntry* const animation = banjoactorBody_FindHitAnimation(body, angle, bone, body->hitReactions))
        Entity_PlayAnimEntry(entity, animation);
}

// 0x823CE0E8
void banjoactorBody_InitStats(ActorBody* body, const Entity* entity)
{
    if (entity->entityKind != 2)
    {
        body->runSpeed = Entity_GetStat(entity, 1);
        body->baseRunSpeed = body->runSpeed;
        body->flySpeed = Entity_GetStat(entity, 13);
        body->swimSpeed = Entity_GetStat(entity, 9);
        body->surfaceSwimSpeed = Entity_GetStat(entity, 5);
        actorBody_SetFullHealth(body, Entity_GetStat(entity, 14));
    }
    body->damageColumn = CollisionDamageTable_FindColumn(&entity->world->collisionEffects, TagSuffix(entity->tag));
}

// 0x823CE1C8. What it gives with a hit is where it starts from its middle, which the hit doesn't change.
float banjoactorBody_FindGroundBelow(ActorBody* body, GameWorld* world)
{
    Entity* const entity = body->entity;
    const Vec4 position = entity->position;
    Vec4 from = position;
    Vec4 to = position;
    from.y += entity->modelScale * body->height * entity->scaleY * 0.5f;
    to.y -= 10.0f;
    const Query query(world, entity);
    if (WorldQuery_CastRay(query.entry, &from, &to, kGroundMask, 0, 0) != 1)
        return 100.0f;
    body->contacts[0] = *WorldQuery_AddHit(query.entry);
    return position.y - from.y;
}

// 0x823CE2D8
void banjoactorBody_SetPickUpPhase(ActorBody* body, uint32_t state)
{
    BuddyCarryAnimSet* const set = body->buddy;
    if (body->pickUpPhase == kHoldAllowed && set)
        --set->holdCount;
    body->pickUpPhase = static_cast<uint8_t>(state);
    switch (state)
    {
    case kHoldNone:
        ClearFlag(body, kActorBodyFlagIsPickingUp);
        body->mayPickUp = 0;
        body->pickUpBody = nullptr;
        body->pickUpEntity = nullptr;
        body->askedToPickUp = 0;
        break;
    case kHoldAsking:
        banjoactorBody_RequestPickUp(body);
        SetFlag(body, kActorBodyFlagIsPickingUp);
        break;
    case kHoldAllowed:
        if (set)
        {
            if (!set->holdCount)
            {
                set->hidesForCarry = 1;
                set->fadesAfterStart = 0;
            }
            ++set->holdCount;
        }
        body->mayPickUp = 1;
        break;
    }
}

// 0x823CE3B8
void banjoactorBody_RequestPickUp(ActorBody* body)
{
    if (!IsLocal(body->entity))
    {
        banjoactorBody_SetPickUpPhase(body, kHoldAllowed);
        return;
    }
    const Entity* const wanted = body->pickUpEntity;
    if (!wanted)
        return;
    if (IsLocal(wanted))
    {
        banjoactorBody_SetPickUpPhase(body, kHoldAllowed);
        return;
    }

    MultiplayerObject* const net = wanted->netObject;
    const int32_t owner = net ? net->ownership : 1;
    const bool answered = owner >= 1 && owner <= 4;
    if (body->askedToPickUp && answered)
    {
        if (owner == 1)
            banjoactorBody_SetPickUpPhase(body, kHoldAllowed);
        else if (owner == 3)
            banjoactorBody_SetPickUpPhase(body, kHoldNone);
        return;
    }
    if (net)
        NetObj_RequestOwnership(net);
    body->askedToPickUp = 1;
}

// 0x823D11D0
bool banjoactor_CanSitInSeat(const Entity* entity, const VehicleSeat* seat, int32_t place)
{
    const ActorBody* const body = entity->body;
    switch (Seat_GetRole(seat))
    {
    case 4:
        return HasState(body, 36);
    case 16:
        return HasState(body, 37);
    default:
        break;
    }
    const int32_t kinds[3] = {seat->firstKind, seat->secondKind, seat->thirdKind};
    return entity->seatPlaceKind == kinds[place];
}
