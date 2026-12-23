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
constexpr int32_t kBodyIsEntitys = 1;                  // EntityAC8::physicsKind

// EntityAC8::pickUpPhase.
constexpr uint32_t kHoldNone = 0;
constexpr uint32_t kHoldAsking = 1;
constexpr uint32_t kHoldAllowed = 2;

constexpr float kMostSlide = 0.5f;         // EntityAC8::slideAmount at the most
constexpr float kSteepestGround = 0.43633232f; // 25 degrees
constexpr uint32_t kSlipperyFlags = 0x8000800; // CastHit::surfaceFlags
constexpr uint32_t kSlopeFlag = 0x10;
constexpr uint32_t kWaterMask = 4;
constexpr int32_t kHotSurface = 12;
constexpr uint32_t kSeatOverWater = 0x20; // VehicleBlock::flags
constexpr uint32_t kBlockSeat = 8;        // Entity_1498::flags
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
    Query(GameWorld* world, void* skip) : entry(Common_util_8223A330(world->queries))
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

bool HasState(const EntityAC8* body, int32_t state)
{
    return body->states.states && Common_util_821C5540(&body->states, state);
}

// It's in water it doesn't ignore.
bool InWater(const EntityAC8* body)
{
    return body->isUnderwater && !Flag(body, kActorBodyFlagSupressWater);
}

void KeepPlace(EntityAC8* body)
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
uint8_t AttackType(const EntityAC8* body)
{
    return body->currentAttack ? static_cast<uint8_t>(body->currentAttack[0x40]) : 0;
}
uint32_t AttackFlags(const EntityAC8* body)
{
    uint32_t flags = 0;
    if (body->currentAttack)
        std::memcpy(&flags, body->currentAttack + 0x5C, sizeof(flags));
    return flags;
}

// The body its wrench holds, or null.
void* HeldBody(const EntityAC8* body)
{
    return body->capsule && body->capsule->carry ? body->capsule->carry->heldBody : nullptr;
}

// The entity its wrench holds and isn't letting go of, or null.
Entity* HeldEntity(const EntityAC8* body)
{
    const EntityAC8_6F8_180* const carry = body->capsule ? body->capsule->carry : nullptr;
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
void StartInWater(EntityAC8* body, Entity* entity, GameWorld* world)
{
    banjoactor_util(entity, world);
    actorBody_util_82227B68(body, entity);
    if (InWater(body) && !entity->boardingVehicle)
        body->insertState = body->waterStartState;
}

void EndBurning(EntityAC8* body)
{
    Common_util_821B6020(body->entity, &body->slideEffects);
    body->slideEffectsRun = 0;
}

// objMsgId_Banjo_Actor_EnterVehicle: takes the seat named, else the one by it, and changes to the state for it.
void EnterVehicle(EntityAC8* body, Entity* entity, const VehicleMessageEnterVehicle* message)
{
    entity->boardingPlace = 0;
    entity->boardingVehicle = nullptr;
    entity->boardingSeat = nullptr;
    entity->unkCAA_actor = 0;
    entity->boardsAtOnce = 0;

    const Entity_C40* const seat = message->seat;
    if (seat && banjoactorBody_util_823D11D0(entity, seat, 0))
    {
        entity->boardingSeat = const_cast<Entity_C40*>(seat);
        entity->boardingVehicle = message->vehicle;
        entity->boardingSeatPosition = seat->transform.r[3];
        entityStateDriveVehicle_util(seat, seat->firstPoint, &entity->boardingPosition, entity->boardingAngles);
    }
    else
    {
        Entity* const vehicle = message->vehicle;
        int32_t found = 0;
        for (const Entity_1498* block = InlineArray_Begin<Entity_1498>(vehicle->blockList);
             block < InlineArray_End<Entity_1498>(vehicle->blockList); ++block)
        {
            if (block->flags & kBlockSeat)
                found |= Common_util_8224C930(block->block, vehicle, reinterpret_cast<Object*>(entity), 2, 1, 0);
        }
        if (!found || entity->boardingVehicle != vehicle || !entity->boardingSeat->firstPoint ||
            !entity->boardingSeat->isDriverSeat)
            return;
    }

    int32_t state = 0;
    switch (Common_util_82617388(entity->boardingSeat))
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
        Common_util_822495A8(body, state);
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
    table->step = banjoactorBody_Slot5;
    table->endStep = banjoactorBody_Slot6;
    table->move = ObjectClass_ReturnOne;
    table->lateStep = banjoactorBody_Slot9;
    table->getStandState = banjoactorBody_Slot10;
    table->getWalkState = banjoactorBody_Slot11;
    table->getKnockDownState = banjoactorBody_Slot17;
}

// 0x82436D48
void banjoactorBody_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityAC8);
    sizes->paramsSize = sizeof(BanjoactorBodyParams);
}

// 0x823CDF88
int32_t banjoactorBody_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const body = static_cast<EntityAC8*>(object);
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
        Common_util_823CE4F8(body);
    }
    banjoactorBody_CreateCarryAnimSet(body, params);
    if (params->rideAsset)
        body->rideAsset = params->rideAsset;
    return 1;
}

// 0x823CE0A8
void banjoactorBody_Destroy(Object* object)
{
    auto* const body = static_cast<EntityAC8*>(object);
    if (body->buddy)
    {
        Mem_Free(body->buddy);
        body->buddy = nullptr;
    }
}

// 0x82226750
void banjoactorBody_HandleMessage(Object* object, void* message)
{
    auto* const body = static_cast<EntityAC8*>(object);
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarEscapedBackground:
        if (!g_isOnline || !entity->netObject)
            Common_util_823A3140(entity);
        else if (NetObj_IsLocal(entity->netObject))
            Common_util_82353820(46);
        break;
    case kMsgAvatarHitByActor:
    {
        actorBody_HandleMessage(object, message);
        auto* const hit = static_cast<WorldMessageHitByActor*>(message);
        if (!hit->wasTaken)
            banjoactorBody_util_823CCC80(body, hit);
        return;
    }
    case kObjMsgAvatarMoveToPosition:
    {
        const auto* const move = static_cast<const ActorMoveToMessage*>(message);
        Common_util_821CD310(entity, &move->position, move->angles);
        KeepPlace(body);
        if (body->checksDeepWater || body->waterWatchCount)
        {
            banjoactor_util(entity, entity->world);
            actorBody_util_82227B68(body, entity);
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
        banjoactor_util_8253D990(body, 0);
        break;
    }
    case kObjMsgAvatarSceneInsert:
    {
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        if (body->airStartState && banjoactorBody_HandleMessage_helper_823CE1C8(body, world) > 5.0f)
            body->insertState = body->airStartState;
        if (body->waterStartState)
            StartInWater(body, entity, world);
        actorBody_HandleMessage(object, message);
        banjoactorBody_HandleMessage_helper(body, entity);
        if (body->physicsKind == kBodyIsEntitys)
            banjoactorBody_util_823CE778(body, message);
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
        if (body->canBeSuckedUp && !Common_util_821E1C48(entity) && !entity->removalLink.prev &&
            !Flag(body, kActorBodyFlagUnderSuckUpControl) && body->state)
            Common_util_822495A8(body, 124);
        break;
    case kObjMsgSceneAvatarInserted:
        if (body->physicsKind == kBodyIsEntitys)
            banjoactorBody_util_823CE778(body, message);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == body->pickUpEntity)
        {
            body->pickUpEntity = nullptr;
            banjoactorBody_util_823CE2D8(body, kHoldNone);
        }
        if (body->physicsKind == kBodyIsEntitys)
            banjoactorBody_util_823CE778(body, message);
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
            banjoactor_util_8253D990(body, 1);
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const removed = static_cast<const WorldMessageRigidBody*>(message)->body;
        const void* const held = HeldBody(body);
        if (held && (!removed || removed == held))
            banjoactor_util_8253D990(body, 1);
        if (body->pickUpBody && (!removed || removed == body->pickUpBody))
        {
            body->pickUpBody = nullptr;
            banjoactorBody_util_823CE2D8(body, kHoldNone);
        }
        break;
    }
    case kMsgBanjoActorEnterBuggy:
        if (HasState(body, 34))
        {
            entity->boardsAtOnce = 1;
            entity->buggy = static_cast<const StateEntityMessage*>(message)->entity;
            Common_util_822495A8(body, 34);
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
            banjoactor_util_8253D990(body, 0);
        break;
    }
    actorBody_HandleMessage(object, message);
}

// 0x82227CC0
void banjoactorBody_Slot5(Object* object, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const body = static_cast<EntityAC8*>(object);
    banjoactorBody_Slot5_helper(body);
    actorBody_Slot5(object, entity, world, pad);
    if (body->pickUpPhase == kHoldNone && body->pickUpBody)
        banjoactorBody_util_823CE2D8(body, kHoldAsking);
    if (body->pickUpPhase == kHoldAsking)
        banjoactorBody_util_823CE3B8(body);
    banjoactorBody_Slot5_helper_822283D8(body);
    banjoactorBody_Slot5_helper_822280D8(body);
}

// 0x8220FFA0
void banjoactorBody_Slot6(Object* object, Entity* entity, GameWorld* world)
{
    auto* const body = static_cast<EntityAC8*>(object);
    actorBody_Slot6(object, entity, world);
    if (Flag(body, kActorBodyFlagNoAttackUntilLanded) &&
        (Flag(body, kActorBodyFlagIsOnTheFloor) || body->abilityDelays[7] <= 0.0f))
    {
        ClearFlag(body, kActorBodyFlagNoAttackUntilLanded);
        body->abilityDelays[7] = 0.0f;
    }
    if (body->tracksFallStart && !Flag(body, kActorBodyFlagIsFalling) &&
        (Common_util_822397B0(body, 0.15000001f) || Common_util_821DE6D8(body, kKeepPlaceFlags, 5)))
        KeepPlace(body);
}

// 0x82206908
void banjoactorBody_Slot9(Object* object, Entity* entity, GameWorld* world)
{
    Common_util_82205AF0(static_cast<EntityAC8*>(object));
    banjoactorBody_Slot9_helper(entity, world);
    actorBody_Slot9(object, entity, world);
}

// 0x823CE570
int32_t banjoactorBody_Slot10(Object* object)
{
    const auto* const body = static_cast<const EntityAC8*>(object);
    if (InWater(body) || body->bodyMode == 3)
    {
        const CastHit& water = body->contacts[2];
        if (!Flag(body, kActorBodyFlagSupressWater) && water.isHit &&
            (body->floatDepth + body->entity->position.y + 2.0f >= water.position.y || body->bodyMode == 3) && HasState(body, 141))
            return 141;
        if (HasState(body, 130))
            return 130;
    }
    if (!Flag(body, kActorBodyFlagIsOnTheFloor) && HasState(body, 43) && Common_util_821E8B38(body, 1.0f))
        return 43;
    return actorBody_Slot10(object);
}

// 0x823CE6D8
int32_t banjoactorBody_Slot11(Object* object)
{
    const auto* const body = static_cast<const EntityAC8*>(object);
    if (!Flag(body, kActorBodyFlagIsOnTheFloor) && HasState(body, 43) && Common_util_821E8B38(body, 1.0f))
        return 43;
    return actorBody_Slot11(object);
}

// 0x823CE758
int32_t banjoactorBody_Slot17(Object* object)
{
    const auto* const body = static_cast<const EntityAC8*>(object);
    return body->physicsKind == kBodyIsEntitys ? body->mover->deathState : 89;
}

// 0x82227F18
void banjoactorBody_Slot5_helper(EntityAC8* body)
{
    const EntityAC8_6F8* const physics = body->capsule;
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
                slides = up < Math_Cos_8221C298(physics->maxSlope);
            }
            else
            {
                slides = Dot3(ground.normal, banjoactorBody_util_82264788(&ground)) < 0.82f &&
                         ground.normal.y < Math_Cos_8221C298(kSteepestGround) &&
                         (!physics->ground.isHit || physics->ground.position.y + 0.4f < entity->position.y);
            }
        }
        if (!slides)
            body->slideAmount = 0.0f;
        else if (Common_util_821DE6D8(body, kFallOrDropFlags, 2))
            body->slideAmount = kMostSlide;
        else
            body->slideAmount = std::min(body->slideAmount + entity->frameTime, kMostSlide);
    }
    Common_util_823CE4F8(body);
    body->slideRestarted = 0;
}

// 0x822280D8
void banjoactorBody_Slot5_helper_822280D8(EntityAC8* body)
{
    Entity* const entity = body->entity;
    bool burns = body->regeneratesHealth && !body->isRecovering && banjoactorBody_Slot5_helper_823CCBC0(body, entity);
    const bool seatInWater = entity->seat && InWater(body);
    if (burns)
    {
        const bool drowns = Flag(body, kActorBodyFlagIsWaterBased) && !Flag(body, kActorBodyFlagIsAtWaterTop) &&
                            !Flag(body, kActorBodyFlagIgnoreAir) && entity->world->gravityScale * body->gravityScale <= 0.0f;
        if (drowns || (seatInWater && !(entity->seat->flags & kSeatOverWater)))
        {
            entityStateFall_util(body, entity->frameTime * 0.25f);
            if (body->isRecovering)
            {
                banjoactorBody_util_823CDC18(body, 45, 0.0f, 0);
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
            Common_util_82223698(entity, 65, nullptr);
        }
        return;
    }

    const float dt = entity->frameTime;
    entityStateFall_util(body, dt * 0.75f);
    body->slideCalloutDelay -= dt;
    if (body->slideCalloutDelay <= 0.0f)
    {
        body->slideCalloutDelay = Random() + 1.0f;
        Common_util_82223698(entity, 66, nullptr);
    }
    if (Common_util_82206CB0(entity))
    {
        RumbleMotors& pad = g_rumbleMotors[entity->player->padIndex];
        pad.requestedLevels[0] = std::max(pad.requestedLevels[0], 0.12f);
        pad.requestedLevels[1] = std::max(pad.requestedLevels[1], 0.22f);
    }
    if (body->isRecovering)
        banjoactorBody_util_823CDC18(body, 70, 0.0f, 0);
    if (body->slideEffectsRun)
    {
        Common_util_823A7DB0(entity, &body->slideEffects);
    }
    else
    {
        if (entity->world)
            Common_util_8229C850(entity->callouts, 64, Group822755D0_823A8098, nullptr, entity, &body->slideEffects);
        body->slideEffectsRun = 1;
    }
}

// 0x823CCBC0
bool banjoactorBody_Slot5_helper_823CCBC0(const EntityAC8* body, const Entity* entity)
{
    if (!IsLocal(entity) || !Common_util_822012A8(entity) || entity->screenCorruption)
        return false;
    return (!body->noInputThisStep && !body->noInputCount && body->noInputTime <= 0.0f) || Flag(body, kActorBodyFlagIsEditingVehicle);
}

// 0x823CCC80
void banjoactorBody_util_823CCC80(EntityAC8* body, WorldMessageHitByActor* message)
{
    Entity* const attacker = message->attacker;
    const Entity* const own = body->entity;
    const EntityAC8* const attack = attacker->body;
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
    record.unk48 = attacker;
    record.damageScale = 1.0f;
    record.attackKind = AttackType(attack);
    record.hitBone = static_cast<uint8_t>(first->unk20);
    record.unk74 = record.attackKind == 2 ? 2 : 1;
    record.hits = hits;
    if ((AttackFlags(attack) & kAttackThrows) && !Common_util_821E1C48(own) && !body->noCollisionCount)
        record.throwsTarget = 1;

    float yaw = 0.0f;
    if (AttackFlags(attack) & kAttackFacing)
    {
        float angles[3];
        Common_util_82217FD0(attacker, angles);
        yaw = angles[1];
    }
    else
    {
        const bool byBox = body->hitReactions && body->hitReactions->usesBoxDirection && own->targetBox;
        const Vec4& to = byBox ? own->targetBox->shape.base : own->position;
        const Vec4& from = attacker->position;
        Vector3_ToYaw(&yaw, Vec4{to.x - from.x, to.y - from.y, to.z - from.z, 0.0f});
    }
    record.direction = Common_util_82208AE8(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, yaw, 1.0f);
    record.tellsAttacker = 1;
    record.damageRow = attack->attackDamageRow;

    ActorHitResult out{};
    banjoactor_util_823CD070(body, &record, &out);
    banjoactor_util_823CD328(body, &record, &out);
    message->wasTaken = 1;
}

// 0x823CDC18
void banjoactorBody_util_823CDC18(EntityAC8* body, int32_t state, float angle, int16_t bone)
{
    Entity* const entity = body->entity;
    if (entity->entityKind == 5)
        Common_util_82223698(entity, 159, nullptr);
    body->dizzyTime = body->physicsKind == kBodyIsEntitys ? Common_util_823D09D0(entity, 32) : 0.0f;
    banjoactor_util_8253D990(body, 0);
    if (!state || !Common_util_822495A8(body, state) || !body->hitReactions)
        return;
    if (const EntityAnimEntry* const animation = UsesStr_head(body, angle, bone, body->hitReactions))
        Common_util_821C5848(entity, animation);
}

// 0x823CE0E8
void banjoactorBody_HandleMessage_helper(EntityAC8* body, const Entity* entity)
{
    if (entity->entityKind != 2)
    {
        body->runSpeed = Common_util_823D09D0(entity, 1);
        body->baseRunSpeed = body->runSpeed;
        body->flySpeed = Common_util_823D09D0(entity, 13);
        body->swimSpeed = Common_util_823D09D0(entity, 9);
        body->surfaceSwimSpeed = Common_util_823D09D0(entity, 5);
        Common_util_82279920(body, Common_util_823D09D0(entity, 14));
    }
    body->damageColumn = Common_util_82384F08(&entity->world->collisionEffects, TagSuffix(entity->tag));
}

// 0x823CE1C8. What it gives with a hit is where it starts from its middle, which the hit doesn't change.
float banjoactorBody_HandleMessage_helper_823CE1C8(EntityAC8* body, GameWorld* world)
{
    Entity* const entity = body->entity;
    const Vec4 position = entity->position;
    Vec4 from = position;
    Vec4 to = position;
    from.y += entity->modelScale * body->height * entity->scaleY * 0.5f;
    to.y -= 10.0f;
    const Query query(world, entity);
    if (Common_util_82241C30(query.entry, &from, &to, kWaterMask, 0, 0) != 1)
        return 100.0f;
    body->contacts[0] = *vehicleBlockJetEngine_util_82395098(query.entry);
    return position.y - from.y;
}

// 0x823CE2D8
void banjoactorBody_util_823CE2D8(EntityAC8* body, uint32_t state)
{
    EntityAC8_800* const set = body->buddy;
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
        banjoactorBody_util_823CE3B8(body);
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
void banjoactorBody_util_823CE3B8(EntityAC8* body)
{
    if (!IsLocal(body->entity))
    {
        banjoactorBody_util_823CE2D8(body, kHoldAllowed);
        return;
    }
    const Entity* const wanted = body->pickUpEntity;
    if (!wanted)
        return;
    if (IsLocal(wanted))
    {
        banjoactorBody_util_823CE2D8(body, kHoldAllowed);
        return;
    }

    MultiplayerObject* const net = wanted->netObject;
    const int32_t owner = net ? net->ownership : 1;
    const bool answered = owner >= 1 && owner <= 4;
    if (body->askedToPickUp && answered)
    {
        if (owner == 1)
            banjoactorBody_util_823CE2D8(body, kHoldAllowed);
        else if (owner == 3)
            banjoactorBody_util_823CE2D8(body, kHoldNone);
        return;
    }
    if (net)
        Common_util_8267F188(net);
    body->askedToPickUp = 1;
}

// 0x823D11D0
bool banjoactorBody_util_823D11D0(const Entity* entity, const Entity_C40* seat, int32_t place)
{
    const EntityAC8* const body = entity->body;
    switch (Common_util_82617388(seat))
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
