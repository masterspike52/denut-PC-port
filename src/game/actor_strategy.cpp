#include "game/actor_strategy.h"

#include <algorithm>
#include <bit>
#include <cfloat>

#include "core/block_pool.h"
#include "core/caff.h"
#include "game/actor_body.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/script_commands.h"
#include "game/script_conditions.h"
#include "game/target_search.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

namespace
{
constexpr uint32_t kSearchOutsideShapes = 0x8000; // in Entity_AC0::searchFlags
constexpr uint32_t kSearchKeepsToShape = 0x20000; // likewise, a target that leaves targetShape is dropped
constexpr uint32_t kSearchMultiplayer = 0x80000;
constexpr uint32_t kSearchFlag8 = 8;
constexpr uint32_t kSearchForPath = 0x20;
constexpr uint32_t kAllCounters = 63;
constexpr uint16_t kDroneQueueSize = 12;
constexpr uint32_t kEmitterFlag8 = 8;
constexpr float kDegreesThreshold = 5.0f;

constexpr uint8_t kBodyDroneAppear = 0x10; // in EntityAC8_118::flags0
constexpr uint8_t kBodyIsAttached = 0x4;   // in flags16
constexpr uint8_t kBodyIsBeingHit = 0x20;  // likewise
constexpr uint8_t kBodyInKnockDown = 0x1;  // in flags56
constexpr uint8_t kBodyIsStanding = 0x40;  // in flags72

enum DroneActionKind : uint16_t
{
    kDroneNull = 0,
    kDroneWalkToDest = 1,
    kDroneBurst = 2,
    kDroneBurstFromWall = 3,
    kDroneBurstFromFloor = 4,
    kDroneGenerating = 5,
    kDroneStandNervously = 6,
    kDroneWalkToDestThenTaunt = 7,
    kDroneEat = 8,
    kDroneDance = 9,
    kDroneRestartFromFaint = 10,
    kDroneNothing = 11,
    kDroneNothingInvulnerable = 12,
    kDroneWalkToDestThenDelete = 13,
    kDroneAppear = 14,
    kDroneDisappear = 15,
    kDroneCelebrate = 16,
    kDroneWorry = 17,
    kDroneBurstFromCeiling = 18,
    kDroneWalkToDestNoDecel = 19,
    kDroneCelebrateLoop = 20,
    kDroneTurnToFaceDest = 21,
    kDroneDialogConversation = 22,
};

// States the drone actions change to, from kActorBodyStateNames.
constexpr int32_t kStateDialog = 26;
constexpr int32_t kStateDroneAppearIn = 39;
constexpr int32_t kStateDroneAppearOut = 40;
constexpr int32_t kStateGetUp = 68;

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFF) | 0x3F800000) - 1.0f;
}

Entity_AC0* Strategy(Object* object)
{
    return static_cast<Entity_AC0*>(object);
}

const ActorStrategyClass* StrategyClass(const Entity_AC0* strategy)
{
    return reinterpret_cast<const ActorStrategyClass*>(strategy->objectClass);
}

const ActorBodyClass* BodyClass(const EntityAC8* body)
{
    return reinterpret_cast<const ActorBodyClass*>(body->objectClass);
}

int32_t StrategyFromName(const char* name)
{
    return WorldChallenges_FindSortedName(kActorStrategyNames, kActorStrategyActionNames, name) + kActorStrategyActionEnabledDelay;
}

bool HasGoals(const Entity_AC4* mind)
{
    return mind->goals.next != nullptr;
}

// Queues the goals of the mind's named action; false when it has none by the name or they don't load.
bool PlayAction(Entity_AC4* mind, const char* name)
{
    const AssetId* const asset = Common_util_821B2CA8(mind, name);
    return asset && Common_util_8225B268(mind, asset) != 0;
}

void CountDown(float* time, const Entity* entity)
{
    if (*time != 0.0f)
        *time = std::max(*time - entity->frameTime, 0.0f);
}

bool KeepsCounters(uint16_t kind)
{
    return (kind >= kDroneBurst && kind <= kDroneBurstFromFloor) || kind == kDroneStandNervously ||
           kind == kDroneDance || kind == kDroneNothing || kind == kDroneAppear;
}

const ActorDroneAction* FrontDroneAction(const Entity* entity)
{
    return entity->droneActions ? reinterpret_cast<const ActorDroneAction*>(RingQueue_Front(entity->droneActions)) : nullptr;
}

void DropDroneActions(Entity* entity)
{
    while (entity->droneActions)
        Common_util_8227CE90(entity);
}

// Whether the target is a player's, by its entity.
int32_t IsPlayersTarget(const TargetBox* target)
{
    if (target->kind)
        return 0;
    return target->entity->entityKind == 2 || Common_util_82206CB0(target->entity) != 0 ? 1 : 0;
}

// Its drone action begins now, or as it's put in a world.
void EnterDroneAction(Entity_AC0* strategy)
{
    if (strategy->entity->world)
        actorStrategy_SetState(strategy, kActorStrategyDroneAction);
    else
        strategy->entryStrategy = kActorStrategyDroneAction;
}

// The entity's trigger shape: the first whose element has its id.
const LevelShape* FindDroneShape(const Entity* entity, const GameWorld* world)
{
    if (!entity->elementId)
        return nullptr;
    const LevelElementLists* const elements = world->levelShapes.world->elementLists;
    for (const LevelShape* shape = world->levelShapes.begin; shape < world->levelShapes.end; ++shape)
    {
        const LevelElement* const element = LevelElements_FindById(elements, shape->elementId);
        if (element && element->linkedElementId == entity->elementId)
            return shape;
    }
    return nullptr;
}

// Drops a target that has left the shape the search keeps to, unless the body is attached to it.
void DropTargetOutsideShape(const Entity_AC0* strategy)
{
    const Entity* const entity = strategy->entity;
    Entity_AC4* const mind = entity->mind;
    if (!(strategy->searchFlags & kSearchKeepsToShape))
        return;
    if ((entity->body->flags->flags16 & kBodyIsAttached) && entity->body->attackingCount)
        return;
    const TargetBox* const target = mind ? mind->target : nullptr;
    if (!target || !entity->targetShape)
        return;
    Vec4 point = target->shape.base;
    point.y += target->shape.axis.y * 0.5f;
    if (!LevelShape_ContainsPoint(&point, entity->targetShape))
        Common_util_8227E238(mind, nullptr, 0);
}

// Out of the region it's to keep out of, once it is and there's a way on.
void RunExitExclusionRegion(Entity_AC0* strategy, Entity_AC4* mind, Entity* entity)
{
    if (TargetBox* const target = mind->target)
    {
        const LevelShape* const region = target->kind ? nullptr : target->entity->typeShape;
        if (region && region != entity->avoidedShape &&
            (!entity->tag || !region->objectType || region->objectType == entity->tag))
        {
            --target->targetedByCount;
            mind->target = nullptr;
        }
    }

    // Without a goal the Xbox hands the callback a point it never set.
    Entity* const self = strategy->entity;
    const Vec4 point = HasGoals(mind) ? self->mind->destinations[self->mind->destinationIndex] : Vec4{};
    if (self->typeShape)
        return;
    if (g_isReachableHook && !g_isReachableHook(self, &point, 4, self->avoidedShape))
        return;
    entity->unkB24 = 0;
    entity->lastInsidePosition = entity->position;
    actorStrategy_SetState(strategy, Common_util_822012A8(self) ? strategy->enabledStrategy : kActorStrategyNull);
}
} // namespace

// 0x82281C48. The Xbox gives its own 144 bytes.
void actorStrategy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity_AC0);
    sizes->paramsSize = sizeof(ActorStrategyParams);
}

// 0x82281C60
const ObjectClass* ActorStrategy_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {actorStrategy_GetSize, actorStrategy_Init, ObjectClass_DoNothing, actorStrategy_HandleMessage, nullptr},
        Character_PlayCelebrate,
        ObjectClass_DoNothing,
        actorStrategy_Slot7,
        actorStrategy_Slot8};
    return &objectClass;
}

// 0x82281CF0
int32_t actorStrategy_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity_AC0* const strategy = Strategy(object);
    const auto* const params = static_cast<const ActorStrategyParams*>(createParams);
    strategy->entity = reinterpret_cast<Entity*>(Caff_Pointer(params->entity));
    strategy->startStrategy = StrategyFromName(params->startStrategyName);
    strategy->celebratedStrategy = StrategyFromName(params->celebratedStrategyName);
    strategy->stalledStrategy = StrategyFromName(params->stalledStrategyName);
    strategy->targetLostStrategy = StrategyFromName(params->targetLostStrategyName);
    strategy->targetHiddenStrategy = StrategyFromName(params->targetHiddenStrategyName);
    strategy->enabledStrategy = StrategyFromName(params->enabledStrategyName);
    strategy->previousStrategy = strategy->startStrategy;
    strategy->entryStrategy = strategy->startStrategy;
    strategy->currentStrategy = kActorStrategyNull;
    strategy->canDie = 1;
    strategy->searchFlags = params->searchFlags;
    strategy->targetKinds = params->targetKinds;
    strategy->targetObjectType = ObjType_FindByName(params->targetTypeName);
    strategy->maxTargetPursuers = params->maxTargetPursuers;
    strategy->searchRadius = params->searchRadius;
    strategy->engageRange = params->unk270;
    strategy->findsNoTarget = 0;
    strategy->mayAttack = 1;
    if (params->team)
    {
        if (strategy->entity->targetBox)
            strategy->entity->targetBox->allegiance = params->team;
        strategy->entity->targetKind = params->team;
    }
    if (g_isOnline && (UIManager_Get()->isInLobby || !Multiplayer_IsTeamGame()))
        strategy->searchFlags |= kSearchMultiplayer;
    return 1;
}

// 0x82231B30
void actorStrategy_HandleMessage(Object* object, void* message)
{
    Entity_AC0* const strategy = Strategy(object);
    Entity* const entity = strategy->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case 1:
        actorStrategy_HandleMessage_helper_823A4F60(strategy);
        break;
    case kObjMsgAvatarSceneInsert:
    {
        const WorldTypeSettings& settings = entity->world->typeSettings;
        for (int32_t i = 0; i < settings.stallTimeCount; ++i)
        {
            const auto& stall = settings.stallTimes[i];
            if (stall.objectType == entity->tag)
            {
                strategy->stallTime = (stall.longestTime - stall.shortestTime) * RandomUnit() + stall.shortestTime;
                break;
            }
        }
        break;
    }
    case kObjMsgActorActionBegin:
        if (!Common_util_822012A8(entity) || (Common_util_821E1C48(entity) && !entity->isDroneDone))
            break;
        entity->body->noInputThisStep = 1;
        if (Common_util_821E1C48(entity))
        {
            DropDroneActions(entity);
            actorStrategy_SetState(strategy, strategy->stallTime > 0.0f ? kActorStrategyStall : strategy->stalledStrategy);
        }
        else if (Common_util_821EFE20(strategy))
        {
            const bool delays = entity->mind && entity->mind->target && entity->entityKind == 1;
            actorStrategy_SetState(strategy, delays ? kActorStrategyActionEnabledDelay : strategy->enabledStrategy);
        }
        break;
    case kObjMsgActorActionEnd:
        if (!Common_util_821E1C48(entity) && !strategy->ignoresActionEnd && strategy->currentStrategy != kActorStrategyCelebrateLoop &&
            strategy->currentStrategy != kActorStrategyDying && strategy->currentStrategy != kActorStrategyScriptedAction)
            actorStrategy_SetState(strategy, kActorStrategyNull);
        break;
    case kObjMsgActorEndDroneAction:
        actorStrategy_util_823A5208(strategy, entity);
        break;
    case kObjMsgActorReset:
        actorStrategy_SetState(strategy, strategy->startStrategy);
        break;
    case kObjMsgActorScriptedActionBegin:
    {
        const auto* const action = static_cast<const WorldMessageScriptedAction*>(message);
        const AssetId* const asset =
            action->arguments ? action->arguments
                          : Common_util_821B2CA8(entity->mind, reinterpret_cast<const char*>(action->actionName));
        if (!asset)
            break;
        strategy->scriptedGoals = *asset;
        strategy->repeatsScriptedGoals = static_cast<int32_t>(action->unk48);
        actorStrategy_SetState(strategy, kActorStrategyScriptedAction);
        break;
    }
    case kObjMsgActorSetDroneAction:
        actorStrategy_HandleMessage_helper(strategy, static_cast<const WorldMessageDroneAction*>(message));
        break;
    case kObjMsgActorWithinExclusionRegion:
        if (Common_util_821EFE20(strategy) && Common_util_822012A8(entity))
            actorStrategy_SetState(strategy, kActorStrategyExitExclusionRegion);
        break;
    case kObjMsgActorMindTargetLost:
        if (!entity->world->isTearingDown && Common_util_822012A8(entity) && Common_util_821EFE20(strategy))
            actorStrategy_SetState(strategy, static_cast<const WorldMessageTargetLost*>(message)->unk04
                                                 ? strategy->targetHiddenStrategy
                                                 : strategy->targetLostStrategy);
        break;
    case kObjMsgActorStrategySetStrategyId:
        if (Common_util_821EFE20(strategy))
            actorStrategy_SetState(strategy, static_cast<const WorldMessageStrategy*>(message)->strategyId);
        break;
    case kObjMsgSceneActorHit:
    case kObjMsgSceneActorHitInvulnerable:
    {
        const auto* const hit = static_cast<const WorldMessageActorHit*>(message);
        if (hit->type == kObjMsgSceneActorHit && hit->actor == entity)
            actorStrategy_util_823A49F0(strategy);
        actorStrategy_HandleMessage_helper_823A53D8(strategy, hit->actor, hit->attacker);
        break;
    }
    case kObjMsgSceneBegin:
        if (!Common_util_822012A8(entity) && !Common_util_821E1C48(entity))
        {
            WorldMessage ended;
            WorldMessage_Init(&ended, kObjMsgActorActionEnd);
            static_cast<WorldEntityObject*>(entity)->vf3(&ended);
        }
        else
        {
            actorStrategy_SetState(strategy, strategy->entryStrategy);
        }
        break;
    case kObjMsgSceneEnd:
        actorStrategy_SetState(strategy, kActorStrategyNull);
        break;
    default:
        break;
    }
}

// 0x821F4840
void Character_PlayCelebrate(Object* object, Entity_AC4* mind, EntityAC8*, Entity* entity, GameWorld*)
{
    Entity_AC0* const strategy = Strategy(object);
    DropTargetOutsideShape(strategy);
    switch (strategy->currentStrategy)
    {
    case kActorStrategyNull:
        WorldPad_ResetChain(entity->pad, 0);
        break;
    case kActorStrategyActionEnabledDelay:
    case kActorStrategyCoward:
        if (!HasGoals(mind))
            actorStrategy_SetState(strategy, strategy->enabledStrategy);
        break;
    case kActorStrategyCelebrate:
    case kActorStrategyWorried:
        if (!HasGoals(mind))
            actorStrategy_SetState(strategy,
                                   Common_util_822012A8(strategy->entity) ? strategy->celebratedStrategy : kActorStrategyNull);
        break;
    case kActorStrategyCelebrateLoop:
        if (!HasGoals(mind))
            PlayAction(mind, "celebrate");
        break;
    case kActorStrategyDroneAction:
        Character_PlayCelebrate_helper(strategy);
        break;
    case kActorStrategyExitExclusionRegion:
        RunExitExclusionRegion(strategy, mind, entity);
        break;
    case kActorStrategyScriptedAction:
        if (HasGoals(mind))
            break;
        if (strategy->repeatsScriptedGoals)
            Common_util_8225B268(mind, &strategy->scriptedGoals);
        else
            actorStrategy_SetState(strategy,
                                   Common_util_822012A8(strategy->entity) ? strategy->startStrategy : kActorStrategyNull);
        break;
    case kActorStrategyStall:
        CountDown(&strategy->stallTime, entity);
        if (strategy->stallTime == 0.0f)
            actorStrategy_SetState(strategy, strategy->stalledStrategy);
        break;
    default:
        break;
    }
}

// 0x82281F48
void actorStrategy_Slot7(Object* object, int32_t state, int32_t)
{
    Entity_AC0* const strategy = Strategy(object);
    Entity_AC4* const mind = strategy->entity->mind;
    switch (state)
    {
    case kActorStrategyActionEnabledDelay:
        PlayAction(mind, "actionenableddelay");
        break;
    case kActorStrategyCelebrate:
    case kActorStrategyCelebrateLoop:
        PlayAction(mind, "celebrate");
        break;
    case kActorStrategyDroneAction:
        UsesStr_taunt(strategy);
        break;
    case kActorStrategyDying:
        if (mind->target)
            --mind->target->targetedByCount;
        mind->target = nullptr;
        strategy->enabledStrategy = kActorStrategyDying;
        ++strategy->busyCount;
        break;
    case kActorStrategyScriptedAction:
        Common_util_8225B268(mind, &strategy->scriptedGoals);
        break;
    case kActorStrategyStall:
        ++strategy->busyCount;
        break;
    case kActorStrategyWorried:
        PlayAction(mind, "worried");
        break;
    default:
        break;
    }
}

// 0x8247DB78
void actorStrategy_Slot8(Object* object, int32_t old, int32_t)
{
    if (old == kActorStrategyDying || old == kActorStrategyExitExclusionRegion || old == kActorStrategyStall)
        --Strategy(object)->busyCount;
}

// 0x82281EC8
void actorStrategy_SetState(Entity_AC0* strategy, int32_t state)
{
    StrategyClass(strategy)->onLeave(strategy, strategy->currentStrategy, state);
    strategy->previousStrategy = strategy->currentStrategy;
    strategy->currentStrategy = state;
    Entity_AC4* const mind = strategy->entity->mind;
    Common_util_8227E078(mind, nullptr);
    mind->extraReturnRadius = 0.0f;
    StrategyClass(strategy)->onEnter(strategy, state, strategy->previousStrategy);
}

// 0x821EFE20
bool Common_util_821EFE20(const Entity_AC0* strategy)
{
    const Entity* const entity = strategy->entity;
    return !strategy->busyCount && Common_util_822012A8(entity) && !Common_util_821E1C48(entity) && !entity->removalLink.prev;
}

// 0x82281B88
TargetBox* Character_util(Entity_AC0* strategy)
{
    if (strategy->findsNoTarget)
        return nullptr;
    Entity* const entity = strategy->entity;
    const uint32_t flags = (strategy->searchFlags & ~kSearchForPath) | kSearchFlag8;
    float distance;
    if (!entity->targetShape || (strategy->searchFlags & kSearchOutsideShapes))
        return Common_util_8239E058(&entity->world->targets, entity, FLT_MAX, &distance, strategy->targetKinds, flags,
                                    entity->targetKind, -1, 0);
    return entityStrategySidekick_util(entity, entity->targetShape, entity->avoidedShape, strategy->searchRadius, &distance,
                                       strategy->targetKinds, flags, entity->targetKind, -1, 0);
}

// 0x823A49F0
int32_t actorStrategy_util_823A49F0(Entity_AC0* strategy)
{
    Entity* const entity = strategy->entity;
    const EntityAC8* const body = entity->body;
    if (body->regeneratesHealth || body->health != 0.0f || body->maxHealth == 0.0f || !strategy->canDie)
        return 0;
    if (strategy->currentStrategy != kActorStrategyNull && strategy->currentStrategy != kActorStrategyDying)
    {
        DropDroneActions(entity);
        strategy->enabledStrategy = kActorStrategyDying;
        strategy->targetLostStrategy = kActorStrategyDying;
        strategy->targetHiddenStrategy = kActorStrategyDying;
        actorStrategy_SetState(strategy, kActorStrategyDying);
    }
    return 1;
}

// 0x823A4BD8
void UsesStr_taunt(Entity_AC0* strategy)
{
    Entity* const entity = strategy->entity;
    if (entity->droneShape)
        return;
    Entity_AC4* const mind = entity->mind;
    const ActorDroneAction* const front = FrontDroneAction(entity);
    const Vec4 point = front ? front->destination : Vec4{};
    const bool runsOn = (front && front->runsOn) || entity->foundDroneShape;
    switch (Common_util_821E1C48(entity))
    {
    case kDroneWalkToDest:
    case kDroneWalkToDestThenDelete:
    {
        ActorGoal* const goal = UsesStr_taunt_helper(mind, &point);
        ActorGoal_Param<int32_t>(goal, 0x3C) = 3;
        if (runsOn)
            ActorGoal_Param<float>(goal, 0x30) = 0.0f;
        break;
    }
    case kDroneWalkToDestThenTaunt:
    {
        ActorGoal* const goal = UsesStr_taunt_helper(mind, &point);
        if (runsOn)
            ActorGoal_Param<float>(goal, 0x30) = 0.0f;
        Common_util_8227E238(mind, Character_util(strategy), 0);
        if (!PlayAction(mind, "taunt"))
            PlayAction(mind, "celebrate");
        break;
    }
    case kDroneWalkToDestNoDecel:
        ActorGoal_Param<float>(UsesStr_taunt_helper(mind, &point), 0x30) = 0.0f;
        break;
    case kDroneTurnToFaceDest:
    {
        ActorGoal* const goal = Common_util_8225B318(mind, kActorGoalTurnToFacePoint);
        ActorGoal_Param<float>(goal, 0x18) = point.x;
        ActorGoal_Param<float>(goal, 0x1C) = point.y;
        ActorGoal_Param<float>(goal, 0x20) = point.z;
        ActorGoal_Param<float>(goal, 0x24) = kDegreesThreshold;
        break;
    }
    default:
        break;
    }
}

// 0x823A3EE0
ActorGoal* UsesStr_taunt_helper(Entity_AC4* mind, const Vec4* point)
{
    ActorGoal* const goal = Common_util_8225B318(mind, kActorGoalWalkToPoint);
    ActorGoal_Param<float>(goal, 0x18) = point->x;
    ActorGoal_Param<float>(goal, 0x1C) = point->y;
    ActorGoal_Param<float>(goal, 0x20) = point->z;
    ActorGoal_Param<float>(goal, 0x24) = 0.7f;
    ActorGoal_Param<float>(goal, 0x28) = 1.0f;
    ActorGoal_Param<float>(goal, 0x2C) = 0.5f;
    ActorGoal_Param<float>(goal, 0x30) = 2.0f;
    ActorGoal_Param<int32_t>(goal, 0x3C) = 1;
    ActorGoal_Param<float>(goal, 0x44) = 2.0f;
    ActorGoal_Param<float>(goal, 0x48) = 1.0f;
    ActorGoal_Param<float>(goal, 0x4C) = 5.0f;
    ActorGoal_Param<float>(goal, 0x50) = 2.5f;
    ActorGoal_Param<float>(goal, 0x54) = 5.0f;
    ActorGoal_Param<float>(goal, 0x60) = 0.2f;
    ActorGoal_Param<float>(goal, 0x64) = 0.2f;
    ActorGoal_Param<float>(goal, 0x68) = 0.3f;
    return goal;
}

// 0x823A4E20
int32_t Character_PlayCelebrate_helper(Entity_AC0* strategy)
{
    Entity* const entity = strategy->entity;
    if (entity->droneShape)
    {
        TargetBox* target;
        if (!Character_PlayCelebrate_helper_8253B480(strategy, entity->droneShape, &target))
            return 0;
        CountDown(&entity->droneWait, entity);
        if (entity->droneWait == 0.0f)
        {
            actorStrategy_util_823A33B8(entity, IsPlayersTarget(target));
            actorStrategy_util(entity);
            actorStrategy_util_823A5340(strategy, entity, entity->world);
        }
        return 0;
    }
    if (Character_PlayCelebrate_helper_823A3250(entity))
        return actorStrategy_util_823A5208(strategy, entity);
    if (Common_util_821E1C48(entity) == kDroneCelebrateLoop && !HasGoals(entity->mind))
        PlayAction(entity->mind, "celebrate");
    return 0;
}

// 0x8253B480
bool Character_PlayCelebrate_helper_8253B480(Entity_AC0* strategy, const LevelShape* shape, TargetBox** target)
{
    Entity_AC4* const mind = strategy->entity->mind;
    if (mind->target)
    {
        *target = mind->target;
        return true;
    }
    TargetBox* found = Character_util(strategy);
    if (found && !LevelShape_ContainsPoint(&found->shape.base, shape))
        found = nullptr;
    Common_util_8227E238(mind, found, 0);
    if (!found)
        mind->focusEntity = nullptr;
    else if (!found->kind)
        mind->focusEntity = found->entity;
    *target = found;
    return found != nullptr;
}

// 0x823A3250
bool Character_PlayCelebrate_helper_823A3250(Entity* entity)
{
    switch (Common_util_821E1C48(entity))
    {
    case kDroneNull:
    case kDroneNothing:
    case kDroneNothingInvulnerable:
        return true;
    case kDroneWalkToDest:
    case kDroneWalkToDestThenTaunt:
    case kDroneWalkToDestThenDelete:
    case kDroneWalkToDestNoDecel:
    case kDroneTurnToFaceDest:
        return !HasGoals(entity->mind);
    case kDroneBurst:
    case kDroneBurstFromWall:
    case kDroneBurstFromFloor:
    case kDroneRestartFromFaint:
    case kDroneCelebrate:
    case kDroneWorry:
    case kDroneBurstFromCeiling:
        return (entity->body->flags->flags72 & kBodyIsStanding) != 0;
    case kDroneStandNervously:
        return entity->isDroneDone != 0;
    case kDroneAppear:
        return !(entity->body->flags->flags0 & kBodyDroneAppear);
    case kDroneDialogConversation:
        return !entity->dialogCount;
    default:
        return false;
    }
}

// 0x823A4AA0
int32_t actorStrategy_HandleMessage_helper(Entity_AC0* strategy, const WorldMessageDroneAction* message)
{
    Entity* const entity = strategy->entity;
    const bool wasDroning = Common_util_821E1C48(entity) != 0;
    const auto kind = static_cast<uint16_t>(message->action);
    if (!entity->droneActions)
    {
        entity->droneActions = RingQueue_Create(sizeof(ActorDroneAction), kDroneQueueSize);
        if (!KeepsCounters(kind))
            Common_util_8227B178(entity->body, kAllCounters);
    }
    auto* const action = reinterpret_cast<ActorDroneAction*>(RingQueue_PushBack(entity->droneActions));
    action->kind = kind;
    action->runsOn = static_cast<uint8_t>(message->hasMorePoints);
    action->destination = message->position;
    std::copy_n(message->angles, 3, action->angles);
    entity->isDroneDone = 0;
    return wasDroning ? 1 : actorStrategy_util_823A5098(strategy, entity, message->world);
}

// 0x823A4F60
void actorStrategy_HandleMessage_helper_823A4F60(Entity_AC0* strategy)
{
    Entity* const entity = strategy->entity;
    strategy->stallTime = 0.0f;
    if (!Common_util_821E1C48(entity))
        return;
    TargetBox* const target = static_cast<WorldEntityObject*>(entity)->vf14();
    if (!target)
        return;
    Entity_AC4* const mind = entity->mind;
    Common_util_8227E238(mind, target, 0);
    if (!target->kind)
        mind->focusEntity = target->entity;
    const bool waiting = entity->droneShape != nullptr;
    actorStrategy_util_823A33B8(entity, IsPlayersTarget(target));
    actorStrategy_util(entity);
    if (waiting)
        actorStrategy_util_823A5340(strategy, entity, entity->world);
    else
        actorStrategy_util_823A5208(strategy, entity);
}

// 0x823A53D8
void actorStrategy_HandleMessage_helper_823A53D8(Entity_AC0* strategy, Entity* actor, Entity* by)
{
    Entity* const entity = strategy->entity;
    if (actor != entity || !by || !Common_util_821E1C48(entity) || !entity->droneShape)
        return;
    const EntityAC8_440* const settings = entity->body->hitReactions;
    if ((settings && !settings->rousesWhenHit) || !by->targetBox)
        return;
    actorStrategy_util_823A33B8(entity, IsPlayersTarget(by->targetBox));
    TargetBox* const target = by->targetBox;
    if (target && target->removedCount <= 0)
    {
        Common_util_8227E238(entity->mind, target, 0);
        entity->mind->focusEntity = by;
    }
    actorStrategy_util(entity);
    actorStrategy_util_823A5340(strategy, entity, entity->world);
}

// 0x823A5098
int32_t actorStrategy_util_823A5098(Entity_AC0* strategy, Entity* entity, GameWorld* world)
{
    if (!world)
        world = entity->world;
    const LevelShape* const shape = entity->lookedForDroneShape ? nullptr : FindDroneShape(entity, world);
    entity->lookedForDroneShape = 1;
    entity->droneShape = shape;
    if (!shape)
    {
        if (entity->droneHoldsCounters)
        {
            Common_util_8227B060(entity->body, kAllCounters);
            entity->droneHoldsCounters = 0;
        }
        entity->foundDroneShape = 0;
        return actorStrategy_util_823A5340(strategy, entity, world);
    }
    if (Common_util_821E1C48(entity) == kDroneBurstFromWall && !entity->droneHoldsCounters)
    {
        Common_util_8227B178(entity->body, kAllCounters);
        entity->droneHoldsCounters = 1;
    }
    entity->foundDroneShape = 1;
    int32_t changed;
    entityStateDizzy_util_823A3320(entity, &changed);
    EnterDroneAction(strategy);
    return 1;
}

// 0x823A5208. The last action stays until its actor can act, other than one that ends in its removal.
int32_t actorStrategy_util_823A5208(Entity_AC0* strategy, Entity* entity)
{
    const uint16_t kind = Common_util_821E1C48(entity);
    const RingQueueHolder queue{entity, entity->droneActions};
    if (RingQueue_Count(&queue) == 1 && !Common_util_822012A8(strategy->entity) && kind != kDroneWalkToDestThenDelete)
    {
        entity->isDroneDone = 1;
        return 0;
    }
    Common_util_8227CE90(entity);
    if (kind == kDroneWalkToDestThenDelete && Common_util_821E1C48(entity) != kDroneWalkToDestThenDelete)
        Common_util_82384340(entity, 0);
    if (Common_util_821E1C48(entity))
    {
        actorStrategy_util_823A5098(strategy, entity, entity->world);
        return 0;
    }
    int32_t next = kActorStrategyNull;
    if (Common_util_822012A8(strategy->entity))
        next = strategy->stallTime > 0.0f ? kActorStrategyStall : strategy->stalledStrategy;
    actorStrategy_SetState(strategy, next);
    return 1;
}

// 0x823A5340
int32_t actorStrategy_util_823A5340(Entity_AC0* strategy, Entity* entity, GameWorld* world)
{
    int32_t changed;
    if (!entityStateDizzy_util_823A3470(entity, Common_util_821E1C48(entity), &changed))
    {
        DropDroneActions(entity);
        return 0;
    }
    actorStrategy_util_helper(entity, world);
    EnterDroneAction(strategy);
    return 1;
}

// 0x8227D008
void actorStrategy_util(Entity* entity)
{
    entity->droneShape = nullptr;
    if (!entity->droneHoldsCounters)
        return;
    Common_util_8227B060(entity->body, kAllCounters);
    entity->droneHoldsCounters = 0;
}

// 0x823A33B8
int32_t actorStrategy_util_823A33B8(Entity* entity, int32_t byPlayer)
{
    EntityAC8* const body = entity->body;
    actorStrategy_util(entity);
    int32_t result = 1;
    if (!(body->flags->flags16 & kBodyIsBeingHit) && !(body->flags->flags56 & kBodyInKnockDown))
    {
        const int32_t state = BodyClass(body)->getStandState(body);
        result = state ? Common_util_822495A8(body, state) : 0;
    }
    WorldMessageGhoulyTriggered message;
    WorldMessage_Init(&message, kObjMsgDirectorGhoulyTriggered);
    message.objectType = entity->tag;
    message.rousedByPlayer = byPlayer;
    World_util_82394020(&entity->world->scriptEvents, &message, nullptr, 0.0f, 0.0f);
    return result;
}

// 0x8227D060
void actorStrategy_util_helper(Entity* entity, GameWorld* world)
{
    constexpr int32_t kTextureSize = 128;
    constexpr float kRise = 2.1f;
    const Vec4 position = entity->position;
    float angles[3];
    Common_util_82217FD0(entity, angles);
    const Entity_AE0& effects = entity->spawnEffects;
    for (const AssetId& particles : effects.particles)
    {
        if (particles)
            actorStrategy_util_helper_823A9308(world, &particles, &position, angles);
    }
    if (effects.soundCue)
        avatar_PlaySlotSound(entity, 0, &effects.soundCue, nullptr, nullptr, 0);
    if (effects.gridKind == 1)
        new EntityGenerateEffect(world, entity, nullptr, effects.gridSpread, effects.gridWindow, 0.0f, kTextureSize, kRise, 0);
}

// 0x823A9308
int32_t actorStrategy_util_helper_823A9308(GameWorld* world, const AssetId* asset, const Vec4* position,
                                           const float* angles)
{
    ParticleSpawnParams params{};
    params.flags = 1 | 4;
    params.position[0] = position->x;
    params.position[1] = position->y;
    params.position[2] = position->z;
    std::copy_n(angles, 3, params.angles);
    ParticleManager* const emitters = &world->particles;
    const int32_t handle = ParticleManager_SpawnFromAsset(emitters, asset, &params);
    if (handle != -1)
        emitters->tables[(handle >> 8) & 0xFF]->entries[handle & 0xFF]->flags |= kEmitterFlag8;
    return handle;
}

// 0x823A3470
int32_t entityStateDizzy_util_823A3470(Entity* entity, uint16_t kind, int32_t* changed)
{
    EntityAC8* const body = entity->body;
    *changed = 0;
    switch (kind)
    {
    case kDroneNull:
    case kDroneWalkToDest:
    case kDroneGenerating:
    case kDroneWalkToDestThenTaunt:
    case kDroneNothing:
    case kDroneNothingInvulnerable:
    case kDroneWalkToDestThenDelete:
    case kDroneWalkToDestNoDecel:
    case kDroneCelebrateLoop:
    case kDroneTurnToFaceDest:
        return 1;
    case kDroneRestartFromFaint:
        body->entity->hasAnimWeight = 1;
        body->entity->animWeight = 0.0f;
        *changed = entityStateDizzy_shared(body, kStateGetUp);
        if (entity->animPlayer)
            AnimPlayer_Step(entity->animPlayer, 0.0f);
        avatar_util_8221AB58(entity, entity->world);
        return *changed;
    case kDroneAppear:
        *changed = entityStateDizzy_shared(body, kStateDroneAppearIn);
        return *changed;
    case kDroneDisappear:
        *changed = entityStateDizzy_shared(body, kStateDroneAppearOut);
        return *changed;
    case kDroneCelebrate:
        *changed = entityStateDizzy_shared(body, BodyClass(body)->getCheerState(body));
        return *changed;
    case kDroneWorry:
        *changed = entityStateDizzy_shared(body, BodyClass(body)->getCringeState(body));
        return *changed;
    case kDroneDialogConversation:
        if (!Common_util_822179F0(entity))
            *changed = entityStateDizzy_shared(body, kStateDialog);
        return 1;
    default:
        return 0;
    }
}

// 0x823A3320
int32_t entityStateDizzy_util_823A3320(Entity* entity, int32_t* changed)
{
    EntityAC8* const body = entity->body;
    switch (entity->droneKind)
    {
    case 0:
        *changed = entityStateDizzy_shared(body, BodyClass(body)->getDroneWaitState(body));
        return *changed;
    case 3:
        *changed = entityStateDizzy_shared(body, BodyClass(body)->getDroneCheerState(body));
        return *changed;
    case 4:
        *changed = 0;
        return 1;
    default:
        *changed = 0;
        return 0;
    }
}

// 0x823A35B0
int32_t entityStateDizzy_shared(EntityAC8* body, int32_t state)
{
    if (body->entity->world)
        return state ? Common_util_822495A8(body, state) : 0;
    if (!body->states.states || !Common_util_821C5540(&body->states, state))
        return 0;
    body->insertState = state;
    return 1;
}
