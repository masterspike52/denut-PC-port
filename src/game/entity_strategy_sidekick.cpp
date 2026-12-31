#include <algorithm>
#include <iterator>

#include "game/entity_strategy_townsfolk.h"
#include "game/level_shapes.h"
#include "game/target_search.h"

using namespace entity_strategy;
using actor_state::Flag;
using actor_state::Random;

namespace
{
constexpr int32_t kTargetType = 149; // ActorStrategy::targetObjectType of the one that looks after its target

struct SidekickStrategy : BanjoActorStrategy // 204 bytes on the Xbox
{
    int32_t evadesVehicles;          // 0xA0, set when its mind has an "evadevehicle"
    int32_t returnsToSetup;          // 0xA4, set, it goes back to where it was placed
    StrategySetupReturn setupReturn; // 0xA8
    TargetBox* interruptedTarget;    // 0xB4, the target it left to greet a player, or null
    float targetRange;               // 0xB8, how near a target it stays
    float greetRange;                // 0xBC, how near a player must be to be greeted, 0 for never
    float greetInterval;             // 0xC0, how long until it greets again
    float greetDelay;                // 0xC4, what is left of that
    float lookDelay;                 // 0xC8, the time until it looks around again
};
struct SidekickParams : BanjoActorStrategyParams
{
    float targetRange;       // 0x278
    float greetRange;        // 0x27C
    float greetInterval;     // 0x280
    uint32_t returnsToSetup; // 0x284, in its low byte
};
static_assert(sizeof(SidekickParams) == 0x288);

SidekickStrategy* Self(Object* object)
{
    return static_cast<SidekickStrategy*>(object);
}
} // namespace

// 0x82490A18
static void entityStrategySidekick_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(SidekickStrategy);
    sizes->paramsSize = sizeof(SidekickParams);
}

// 0x82490A30
static int32_t entityStrategySidekick_Init(Object* object, const ObjCreateParams* params)
{
    constexpr int32_t kSilentTypes[] = {151, 153, 160};
    SidekickStrategy* const self = Self(object);
    const auto* const own = static_cast<const SidekickParams*>(params);
    const Entity* const entity = self->entity;
    self->evadesVehicles = actorMind_FindActionGoals(entity->mind, "evadevehicle") != nullptr;
    self->setupReturn = StrategySetupReturn{};
    self->targetRange = own->targetRange;
    self->greetRange = own->greetRange;
    self->greetInterval = own->greetInterval;
    self->returnsToSetup = own->returnsToSetup & 0xFF;
    if (std::find(std::begin(kSilentTypes), std::end(kSilentTypes), entity->tag) != std::end(kSilentTypes))
        self->hitDialog = 0;
    return 1;
}

// 0x824911A8. Whether it's time to look around again, every one to two seconds.
static bool entityStrategySidekick_TickRandomTimer(SidekickStrategy* self, const Entity* entity)
{
    if (!CountDown(&self->lookDelay, entity->frameTime))
        return false;
    self->lookDelay = Random() + 1.0f;
    return true;
}

// 0x82491238. Whether it's near enough to the target.
static bool entityStrategySidekick_IsNearTarget(const SidekickStrategy* self, const Entity* entity,
                                                         const TargetBox* target)
{
    const float reach = Radius(entity->body->entity) + target->shape.radius;
    return std::max(Distance(entity->position, target->shape.base) - reach, 0.0f) <= self->targetRange;
}

// 0x824912D8. Gives up without a target in its shape; whether it did.
static bool entityStrategySidekick_GiveUpLostTarget(SidekickStrategy* self, const Entity* entity,
                                                         const TargetBox* target)
{
    if (target)
    {
        if (!entity->targetShape || LevelShape_ContainsPoint(&target->shape.base, entity->targetShape))
            return false;
        DropTarget(entity->mind);
    }
    actorStrategy_SetState(self, kActorStrategyFar);
    return true;
}

// 0x82491370. Turns to greet a player nearby, keeping the target for afterwards; whether it did.
static bool entityStrategySidekick_GreetNearbyPlayer(SidekickStrategy* self, TargetBox* target, Entity* entity)
{
    constexpr uint32_t kTargetPlayer = 1;
    constexpr uint32_t kSearchFlags = 4;
    if (self->greetRange == 0.0f || self->greetDelay > 0.0f)
        return false;
    float distance;
    TargetBox* found =
        entity->targetShape ? TargetSearch_FindNearestInShape(entity, entity->targetShape, entity->avoidedShape, self->greetRange, &distance,
                                                     kTargetPlayer, kSearchFlags, 0, -1, 0)
                       : TargetSearch_FindNearest(&entity->world->targets, entity, self->greetRange, &distance, kTargetPlayer,
                                              kSearchFlags, 0, -1, 0);
    if (!found && self->targetObjectType == kTargetType)
        found = target;
    if (!found)
        return false;
    self->interruptedTarget = target;
    actorMind_SetTarget(entity->mind, found, 0);
    actorStrategy_SetState(self, kActorStrategyObserve);
    return true;
}

// 0x82490AD0
static void entityStrategySidekick_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                         GameWorld* world)
{
    SidekickStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    if (actorStrategy_CanChangeStrategy(self))
    {
        CountDown(&self->greetDelay, entity->frameTime);
        if (self->threateningVehicle && self->evadesVehicles && self->currentStrategy != kActorStrategyEvadeVehicle)
        {
            entity->targetVehicle = self->threateningVehicle;
            actorStrategy_SetState(self, kActorStrategyEvadeVehicle);
        }
    }
    // Stays by the target, or goes to it.
    const auto closeIn = [&](const TargetBox* target) {
        actorStrategy_SetState(self, entityStrategySidekick_IsNearTarget(self, entity, target)
                                         ? kActorStrategyNear
                                         : kActorStrategyApproach);
    };
    // Whether it left the target, or greets someone first.
    const auto turnsAway = [&](TargetBox* target) {
        return entityStrategySidekick_GiveUpLostTarget(self, entity, target) ||
               (entityStrategySidekick_TickRandomTimer(self, entity) &&
                entityStrategySidekick_GreetNearbyPlayer(self, target, entity));
    };
    switch (self->currentStrategy)
    {
    case kActorStrategyApproach:
    {
        const TargetBox* const target = mind->target;
        if (turnsAway(mind->target) || HasGoals(mind))
            break;
        if (mind->lastGoalResult != kActorGoalFailed)
        {
            closeIn(target);
            break;
        }
        DropTarget(mind);
        actorStrategy_SetState(self, kActorStrategyFar);
        break;
    }
    case kActorStrategyEvadeVehicle:
        if (!self->threateningVehicle)
        {
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        else if (!HasGoals(mind))
        {
            entity->targetVehicle = self->threateningVehicle;
            PlayAction(mind, "evadevehicle");
        }
        break;
    case kActorStrategyFar:
    {
        actorStrategy_UpdatePlayerNear(self, -1.0f);
        TargetBox* target = mind->target;
        if (!target && self->returnsToSetup && actorStrategy_ReturnToSetupWhenAway(self, &self->setupReturn))
            break;
        if (!entity->isPlayerNear)
            break;
        if (entityStrategySidekick_TickRandomTimer(self, entity))
        {
            target = mind->target ? mind->target : actorStrategy_FindTarget(self);
            if (target)
            {
                actorMind_SetTarget(mind, target, 0);
            }
            else
            {
                DropTarget(mind);
                if (entityStrategySidekick_GreetNearbyPlayer(self, nullptr, entity))
                    break;
            }
        }
        if (target)
            closeIn(target);
        else if (!HasGoals(mind))
            PlayAction(mind, "sidekick_notarget");
        break;
    }
    case kActorStrategyKnockedDown:
        if (Flag(body, kActorBodyFlagIsStanding) && !banjoactorStrategy_QueueHitDialog(self))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    case kActorStrategyNear:
    {
        TargetBox* const target = mind->target;
        if (turnsAway(target))
            break;
        if (!entityStrategySidekick_IsNearTarget(self, entity, target))
            actorStrategy_SetState(self, kActorStrategyApproach);
        else if (!HasGoals(mind))
            PlayAction(mind, "sidekick_withtarget");
        break;
    }
    case kActorStrategyObserve:
        if (HasGoals(mind))
            break;
        if (!self->interruptedTarget)
        {
            actorStrategy_SetState(self, kActorStrategyFar);
            break;
        }
        actorMind_SetTarget(mind, self->interruptedTarget, 0);
        closeIn(self->interruptedTarget);
        break;
    case kActorStrategyReturnToSetupPosition:
        actorStrategy_StepReturnToSetupPosition(self, &self->setupReturn);
        break;
    default:
        break;
    }
    self->threateningVehicle = nullptr;
}

// 0x82490E90
static void entityStrategySidekick_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kGoalFlag = 5;
    constexpr uint32_t kMostReturns = 3;
    constexpr float kReturnTime = 5.0f;
    SidekickStrategy* const self = Self(object);
    const Entity* const entity = self->entity;
    banjoactorStrategy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgActorGoalFlagSet:
        if (!self->returnsToSetup || static_cast<const WorldMessageGoalFlagSet*>(message)->goalFlag != kGoalFlag)
            break;
        if (self->setupReturn.blockedCount < kMostReturns)
            ++self->setupReturn.blockedCount;
        self->setupReturn.timeLeft = kReturnTime;
        break;
    case kObjMsgSceneActorHit:
        if (static_cast<const WorldMessageActorHit*>(message)->actor == entity && actorStrategy_CanChangeStrategy(self))
            actorStrategy_SetState(self, kActorStrategyKnockedDown);
        break;
    case kObjMsgSceneBegin:
        // A small one is slowed down with its size.
        if (entity->modelScale < 1.0f)
        {
            ActorBody* const body = entity->body;
            const float more = self->targetObjectType == kTargetType ? 0.25f : 0.15f;
            body->runSpeed = std::min((more + 1.0f) * entity->modelScale, 1.0f) * body->baseRunSpeed;
        }
        break;
    case kObjMsgSceneTargetRemoved:
        if (static_cast<const WorldMessageObject*>(message)->object == self->interruptedTarget)
            self->interruptedTarget = nullptr;
        break;
    default:
        break;
    }
}

// 0x82490FD8
static void entityStrategySidekick_OnEnter(Object* object, int32_t state, int32_t old)
{
    SidekickStrategy* const self = Self(object);
    switch (state)
    {
    case kActorStrategyApproach:
        PlayAction(Mind(self), "sidekick_approachtarget");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    case kActorStrategyFar:
        self->lookDelay = Random() + 1.0f;
        break;
    case kActorStrategyNear:
        break;
    case kActorStrategyObserve:
        PlayAction(Mind(self), "sidekick_greetplayer");
        break;
    case kActorStrategyReturnToSetupPosition:
        if (self->setupReturn.blockedCount)
            --self->setupReturn.blockedCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x824910E0
static void entityStrategySidekick_OnLeave(Object* object, int32_t old, int32_t)
{
    SidekickStrategy* const self = Self(object);
    switch (old)
    {
    case kActorStrategyObserve:
        DropTarget(Mind(self));
        self->interruptedTarget = nullptr;
        self->greetDelay = (Random() * 0.2f + 0.9f) * self->greetInterval;
        break;
    case kActorStrategyDying:
    case kActorStrategyExitExclusionRegion:
    case kActorStrategyStall:
        --self->busyCount;
        break;
    default:
        break;
    }
}

// 0x821F4698
const ObjectClass* EntityStrategySidekick_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategySidekick_GetSize, entityStrategySidekick_Init, ObjectClass_DoNothing,
         entityStrategySidekick_HandleMessage, nullptr},
        entityStrategySidekick_Step,
        ObjectClass_DoNothing,
        entityStrategySidekick_OnEnter,
        entityStrategySidekick_OnLeave,
    };
    return &objectClass;
}
