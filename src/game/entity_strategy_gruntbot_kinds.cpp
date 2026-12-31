#include <cfloat>
#include <cmath>

#include "core/memory.h"
#include "game/actor_drone.h"
#include "game/avatar_projectiles.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_strategy_gruntbot.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/scene_control_common.h"
#include "game/script_conditions.h"

using namespace entity_strategy;
using actor_state::ClearFlag;
using actor_state::Flag;
using actor_state::Length3;
using actor_state::SetFlag;

namespace
{
constexpr int32_t kArmedCallout = 49; // ActorRigidMover::deathState of an armed exploder
constexpr int32_t kMoveCallout = 63;
constexpr int32_t kFlyCallout = 64;
constexpr uint8_t kAttackKindOwn = 5; // AttackReactionSource::attackKind
constexpr uint32_t kCountsAsDestroyed = 0x10;

struct GruntbotExploderStrategy : GruntbotStrategy // 652 bytes on the Xbox
{
    float unk260;       // 0x260
    float emergeTime;   // 0x264, how long it takes to emerge
    int32_t hasEmerged; // 0x268, set once it has
    int32_t isArmed;    // 0x26C, set while it's armed
    AssetId armedCue;   // 0x270, the cue it plays then
    AudioEmitterHandle armedSound; // 0x274, its sound
    int32_t explodesOutsideShape; // 0x284, set, it explodes outside its shape
    int32_t skipsCountOutsideShape;               // 0x288, set, that clears its object's flag 0x10
};
struct GruntbotExploderParams : GruntbotStrategyParams
{
    float emergeTime;             // 0x38C
    AssetId armedCue;             // 0x390
    int32_t explodesOutsideShape; // 0x394
    int32_t skipsCountOutsideShape;               // 0x398
};
static_assert(sizeof(GruntbotExploderParams) == 0x39C);

struct GruntbotGoalkeeperStrategy : GruntbotStrategy // 620 bytes on the Xbox
{
    float unk260;                // 0x260
    float retargetDelay;         // 0x264, below 0 once it looks for other targets
    const LevelShape* goalShape; // 0x268, the goal it guards
};
struct GruntbotGoalkeeperParams : GruntbotStrategyParams
{
    float retargetDelay; // 0x38C
};
static_assert(sizeof(GruntbotGoalkeeperParams) == 0x390);

struct GruntbotJinjoCombatStrategy : GruntbotStrategy // 672 bytes on the Xbox
{
    Vec4 arenaCentre;        // 0x260, the centre of its shape
    float arenaRadius;       // 0x270, that shape's half size along x
    float firstEdgePercent;  // 0x274, two shares of it in percent that firstEdgeRadius and secondEdgeRadius leave out
    float secondEdgePercent; // 0x278
    float backOffAngle;      // 0x27C, how far off its facing a target makes it back off
    int32_t arenaZone;       // 0x280, what entityStrategyGruntbotJinjoCombat_FindArenaZone says of where it is
    float edgeDistance;      // 0x284, how far from the edge it is
    float secondEdgeRadius;  // 0x288
    float firstEdgeRadius;   // 0x28C
};
struct GruntbotJinjoCombatParams : GruntbotStrategyParams
{
    float firstEdgePercent;  // 0x38C
    float secondEdgePercent; // 0x390
    float backOffAngle;      // 0x394
};
static_assert(sizeof(GruntbotJinjoCombatParams) == 0x398);

struct GruntbotMineStrategy : GruntbotStrategy // 644 bytes on the Xbox
{
    float heldFuseTime;     // 0x260, how long it ticks on what it holds
    float detachedFuseTime; // 0x264, and off it
    float fuseTimeLeft;     // 0x268, what is left of that
    int32_t tickCount;      // 0x270, how often it has ticked
    int32_t tickTotal;      // 0x274, how often it does; the ticks come quicker as the time runs out
    AssetId tickCue;        // 0x278, the cue of a tick
    float lightTime;        // 0x27C, how long its light stays on with one
    float lightTimeLeft;    // 0x280, what is left of that
};
struct GruntbotMineParams : GruntbotStrategyParams
{
    uint8_t unk38C[4];
    int32_t tickTotal;      // 0x390
    AssetId tickCue;        // 0x394
    float heldFuseTime;     // 0x398
    float detachedFuseTime; // 0x39C
};
static_assert(sizeof(GruntbotMineParams) == 0x3A0);

int32_t ExploderCallout(const GruntbotExploderStrategy* self)
{
    if (self->isArmed)
        return kArmedCallout;
    return self->phase == kGruntbotPhaseAir ? kFlyCallout : kMoveCallout;
}
} // namespace

// 0x824827A0
static void entityStrategyGruntbotExploder_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotExploderStrategy);
    sizes->paramsSize = sizeof(GruntbotExploderParams);
}

// 0x82482848
static int32_t entityStrategyGruntbotExploder_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<GruntbotExploderStrategy*>(object);
    const auto* const own = static_cast<const GruntbotExploderParams*>(params);
    self->unk260 = 0.0f;
    self->emergeTime = own->emergeTime;
    self->armedCue = own->armedCue;
    self->explodesOutsideShape = own->explodesOutsideShape;
    self->skipsCountOutsideShape = own->skipsCountOutsideShape;
    if (self->emergeTime != 0.0f)
        self->entryStrategy = kActorStrategyActionEnabledDelay;
    SetFlag(self->entity->body, kActorBodyFlagIsGruntbotExploder);
    return 1;
}

// 0x82482C50
static void entityStrategyGruntbotExploder_SetArmed(GruntbotExploderStrategy* self, int32_t on)
{
    Entity* const entity = self->entity;
    self->isArmed = on;
    entity->body->mover->deathState = ExploderCallout(self);
    const ModelInstance* const model = gruntbot::Model(entity);
    nutty_acres::ShowEffects(model, "armed_spark", on != 0);
    nutty_acres::ShowEffects(model, "armed_smoke", on != 0);
    if (on)
    {
        if (self->armedCue && !AudioEmitter_IsPlaying(&self->armedSound))
            AudioEmitter_PlayCue(&entity->world->audioWorkspace, &self->armedSound, &self->armedCue, entity, 4, nullptr, nullptr, 1.0f);
    }
    else if (AudioEmitter_IsPlaying(&self->armedSound))
    {
        AudioEmitter_Release(&self->armedSound, true, 0);
    }
}

// 0x824828A8
static void entityStrategyGruntbotExploder_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                 GameWorld* world)
{
    constexpr uint32_t kContactsSkipped = 0x20004;
    auto* const self = static_cast<GruntbotExploderStrategy*>(object);
    CountDown(&self->emergeTime, entity->frameTime);
    if (self->emergeTime != 0.0f)
        return;
    if (!self->hasEmerged && actorStrategy_CanChangeStrategy(self) && self->currentStrategy != kActorStrategyDying)
    {
        self->hasEmerged = 1;
        actorStrategy_SetState(self, kActorStrategyFar);
        return;
    }
    if (self->explodesOutsideShape && entity->targetShape && !LevelShape_ContainsPoint(&entity->position, entity->targetShape))
    {
        if (self->skipsCountOutsideShape)
            entity->typeBits &= ~kCountsAsDestroyed;
        actorStrategy_SetState(self, self->attackStrategy);
    }
    if (actorStrategy_CanChangeStrategy(self) && self->isArmed)
    {
        const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
        const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
        for (const auto* it = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); it < end; ++it, ++contact)
        {
            const auto* const other = static_cast<const Entity*>(contact->otherEntity);
            if ((it->flags & kContactsSkipped) || !other)
                continue;
            const bool solid = other->rigidBody || (other->targetBox && !other->targetBox->kind);
            if (!solid || other == other->world->background ||
                (other->type == entity->type && Flag(other->body, kActorBodyFlagIsGruntbotExploder)))
                continue;
            actorStrategy_SetState(self, self->attackStrategy);
            break;
        }
    }
    entityStrategyGruntbot_Step(object, mind, body, entity, world);
    entity->body->mover->deathState = ExploderCallout(self);
}

// 0x82482AD0. A hit while it's armed disarms it.
static void entityStrategyGruntbotExploder_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<GruntbotExploderStrategy*>(object);
    entityStrategyGruntbot_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsert)
    {
        entityStrategyGruntbotExploder_SetArmed(self, 0);
        return;
    }
    if (type != kMsgActorFindAttackReaction)
        return;
    const Entity* const entity = self->entity;
    auto* const ask = static_cast<AttackReactionMessage*>(message);
    const AttackReactionSource* const source = ask->source;
    if (ask->asker != entity || source->attackKind == kAttackKindOwn)
        return;
    if (self->isArmed)
    {
        ask->isAnswered = 1;
        if (source->attacker && source->attacker != entity && source->attacker->body->attackingCount)
        {
            ask->reaction = 4;
        }
        else if (source->isThrowContact)
        {
            ask->reaction = 2;
        }
        else
        {
            ask->reaction = 0;
            return;
        }
        entityStrategyGruntbotExploder_SetArmed(self, 0);
    }
    else if (Flag(entity->body, kActorBodyFlagIsDying))
    {
        ask->reaction = 0;
        ask->isAnswered = 1;
    }
}

// 0x82482BE0
static void entityStrategyGruntbotExploder_OnEnter(Object* object, int32_t state, int32_t old)
{
    if (state == kActorStrategyActionEnabledDelay)
        return;
    if (state >= kActorStrategyApproach && state <= kActorStrategyApproachSwim)
        entityStrategyGruntbotExploder_SetArmed(static_cast<GruntbotExploderStrategy*>(object), 1);
    entityStrategyGruntbot_OnEnter(object, state, old);
}

// 0x82482C30
static void entityStrategyGruntbotExploder_OnLeave(Object* object, int32_t old, int32_t state)
{
    if (old >= kActorStrategyApproach && old <= kActorStrategyApproachSwim)
        entityStrategyGruntbotExploder_SetArmed(static_cast<GruntbotExploderStrategy*>(object), 0);
    else
        entityStrategyGruntbot_OnLeave(object, old, state);
}

// 0x824827B8
const ObjectClass* EntityStrategyGruntbotExploder_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotExploder_GetSize, entityStrategyGruntbotExploder_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotExploder_HandleMessage, nullptr},
        entityStrategyGruntbotExploder_Step,
        entityStrategyGruntbot_LateStep,
        entityStrategyGruntbotExploder_OnEnter,
        entityStrategyGruntbotExploder_OnLeave,
    };
    return &objectClass;
}

// 0x82482E08
static void entityStrategyGruntbotGoalkeeper_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotGoalkeeperStrategy);
    sizes->paramsSize = sizeof(GruntbotGoalkeeperParams);
}

// 0x82482EB0
static int32_t entityStrategyGruntbotGoalkeeper_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<GruntbotGoalkeeperStrategy*>(object);
    self->unk260 = 0.0f;
    self->retargetDelay = static_cast<const GruntbotGoalkeeperParams*>(params)->retargetDelay;
    return 1;
}

// 0x82483170. Follows a target nearer the goal than its own; whether it found one. Of several the last is taken.
static bool entityStrategyGruntbotGoalkeeper_FindNearerTarget(GruntbotGoalkeeperStrategy* self, ActorMind* mind,
                                                          Entity* entity, GameWorld* world)
{
    constexpr uint32_t kShapeGoal = 0x2000;
    TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    self->retargetDelay -= entity->frameTime;
    if (self->retargetDelay >= 0.0f || self->findsNoTarget)
        return false;
    Entity* const own = self->entity;
    Array* const list = World_ListTargetsInRadius(own->world, own, self->targetKinds, self->searchFlags, self->searchRadius, 0, own->targetKind,
                                             static_cast<int32_t>(self->maxTargetPursuers), self->targetObjectType);
    // The Xbox leaks a list it emptied again.
    if (!list || TargetsBegin(list) == TargetsEnd(list))
        return false;
    self->goalShape = LevelShapes_FindContainingOrNearest(&world->levelShapes, &entity->position, kShapeGoal);
    TargetBox* chosen = nullptr;
    if (self->goalShape)
    {
        const Vec4& goal = self->goalShape->center;
        const float nearest = target ? DistanceSq(goal, BoxMiddle(target)) : FLT_MAX;
        for (const StrategyTarget* it = TargetsBegin(list); it < TargetsEnd(list); ++it)
        {
            if (entity->targetShape && !LevelShape_ContainsPoint(&it->box->shape.base, entity->targetShape))
                continue;
            if (DistanceSq(goal, BoxMiddle(it->box)) < nearest)
                chosen = it->box;
        }
    }
    const bool found = chosen && chosen != target;
    if (found)
        actorMind_SetTarget(mind, chosen, 0);
    Mem_Free(list);
    return found;
}

// 0x82482ED0
static void entityStrategyGruntbotGoalkeeper_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                   GameWorld* world)
{
    auto* const self = static_cast<GruntbotGoalkeeperStrategy*>(object);
    const bool found = entityStrategyGruntbotGoalkeeper_FindNearerTarget(self, mind, entity, world);
    if (self->currentStrategy == kActorStrategyAttackGuardGoal)
    {
        bool again = found || !HasGoals(mind);
        const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
        if (!again && self->goalShape && target)
        {
            // The target got between it and the goal.
            const Vec4 goal = Sub(self->goalShape->center, entity->position);
            Vec4 way = Sub(target->shape.base, entity->position);
            way.y = 0.0f;
            again = Dot3(goal, way) > 0.0f;
        }
        if (again)
            actorStrategy_SetState(self, kActorStrategyAttackGuardGoal);
    }
    entityStrategyGruntbot_Step(object, mind, body, entity, world);
}

// 0x82483100
static void entityStrategyGruntbotGoalkeeper_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<GruntbotGoalkeeperStrategy*>(object);
    if (state == kActorStrategyAttackGuardGoal)
    {
        self->goalShape = nullptr;
        PlayAction(self->entity->mind, "goalkeeper");
    }
    entityStrategyGruntbot_OnEnter(object, state, old);
}

// 0x82482E20
const ObjectClass* EntityStrategyGruntbotGoalkeeper_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotGoalkeeper_GetSize, entityStrategyGruntbotGoalkeeper_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotCharger_HandleMessage, nullptr},
        entityStrategyGruntbotGoalkeeper_Step,
        entityStrategyGruntbot_LateStep,
        entityStrategyGruntbotGoalkeeper_OnEnter,
        entityStrategyGruntbot_OnLeave,
    };
    return &objectClass;
}

// 0x82483430
static void entityStrategyGruntbotJinjoCombat_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotJinjoCombatStrategy);
    sizes->paramsSize = sizeof(GruntbotJinjoCombatParams);
}

// 0x824834D8
static int32_t entityStrategyGruntbotJinjoCombat_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kAllCounters = 63;
    auto* const self = static_cast<GruntbotJinjoCombatStrategy*>(object);
    const auto* const own = static_cast<const GruntbotJinjoCombatParams*>(params);
    ActorBody* const body = self->entity->body;
    self->firstEdgePercent = own->firstEdgePercent;
    self->secondEdgePercent = own->secondEdgePercent;
    self->backOffAngle = own->backOffAngle;
    actorBody_AddInvulnerability(body, kAllCounters);
    ClearFlag(body, kActorBodyFlagCanBeFlipped);
    return 1;
}

// 0x824838A8
static void entityStrategyGruntbotJinjoCombat_MeasureEdge(GruntbotJinjoCombatStrategy* self)
{
    Entity* const entity = self->entity;
    Vec4 middle;
    if (Flag(entity->body, kActorBodyFlagIsDriver))
    {
        const Entity* const vehicle = Entity_GetParent(entity);
        const Vec4 half = AddScaled(vehicle->localBoxMin, Sub(vehicle->localBoxMax, vehicle->localBoxMin), 0.5f);
        middle = TransformPoint(half, vehicle->transform);
    }
    else
    {
        middle = TransformPoint(entity->capsuleBase, entity->transform);
    }
    self->edgeDistance = self->arenaRadius - Distance(self->arenaCentre, middle);
}

// 0x82483A10. Where the point is by the world's shapes with flags 0x400, 0x800 and 0x1000: 0 to 4.
static int32_t entityStrategyGruntbotJinjoCombat_FindArenaZone(const GameWorld* world,
                                                                       const Vec4* point)
{
    const LevelShapes* const shapes = &world->levelShapes;
    const LevelShape* const a = LevelShapes_FindContainingOrNearest(shapes, point, 0x400);
    const LevelShape* const b = LevelShapes_FindContainingOrNearest(shapes, point, 0x800);
    const LevelShape* const c = LevelShapes_FindContainingOrNearest(shapes, point, 0x1000);
    if (!a || !b || !c)
        return 0;
    const bool inA = LevelShape_ContainsPoint(point, a) != 0;
    const bool inB = LevelShape_ContainsPoint(point, b) != 0;
    const bool inC = LevelShape_ContainsPoint(point, c) != 0;
    if (inA && !inB && !inC)
        return 0;
    if (!inA && !inB)
        return inC ? 2 : 3;
    Vec4 halfA;
    Vec4 halfC;
    LevelShape_GetHalfSizes(a, &halfA);
    LevelShape_GetHalfSizes(c, &halfC);
    if (Dot3(halfA, halfA) > Dot3(halfC, halfC))
    {
        if (!inA || !inB)
            return 4;
        return inC ? 2 : 1;
    }
    if (inA)
        return inB && inC ? 0 : 4;
    return inB && inC ? 1 : 4;
}

// 0x82483540
static void entityStrategyGruntbotJinjoCombat_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                    GameWorld* world)
{
    auto* const self = static_cast<GruntbotJinjoCombatStrategy*>(object);
    const TargetBox* const target = mind->target;
    if (!Entity_IsGroupReleased(entity))
    {
        body->mover->goalPosition = entity->position;
        body->mover->hasGoalPosition = 1;
        return;
    }
    if (body->mover)
        body->mover->hasGoalPosition = 0;
    entityStrategyGruntbotJinjoCombat_MeasureEdge(self);
    self->arenaZone = entityStrategyGruntbotJinjoCombat_FindArenaZone(world, &entity->position);

    const auto backsOff = [self, entity] {
        return self->arenaZone == 2 || self->arenaZone == 3 ||
               (self->arenaZone == 1 && avatar_YawDeltaToTarget(entity, entity->mind->target) > self->backOffAngle);
    };
    int32_t next = kActorStrategyNull;
    switch (self->currentStrategy)
    {
    case kActorStrategyAlert:
    case kActorStrategyWait:
        next = kActorStrategyAttack;
        break;
    case kActorStrategyAttack:
        if (!target)
            next = kActorStrategyFar;
        else if (backsOff())
            next = kActorStrategyRetreat;
        break;
    case kActorStrategyFar:
        if (target)
            next = kActorStrategyAttack;
        break;
    case kActorStrategyRetreat:
        if (!target)
            next = kActorStrategyFar;
        else if (!HasGoals(mind))
            next = backsOff() ? kActorStrategyRetreat : kActorStrategyAttack;
        break;
    default:
        break;
    }
    if (next != kActorStrategyNull)
        actorStrategy_SetState(self, next);
    entityStrategyGruntbot_Step(object, mind, body, entity, world);
}

// 0x824836F0
static void entityStrategyGruntbotJinjoCombat_HandleMessage(Object* object, void* message)
{
    constexpr float kHundredth = 0.01f;
    auto* const self = static_cast<GruntbotJinjoCombatStrategy*>(object);
    entityStrategyGruntbot_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kMsgActorFindAttackReaction)
    {
        auto* const ask = static_cast<AttackReactionMessage*>(message);
        ask->reaction = 0;
        ask->isAnswered = 1;
    }
    else if (type == kObjMsgSceneBegin)
    {
        const LevelShape* const shape = self->entity->targetShape;
        if (!shape)
            return;
        self->arenaCentre = shape->center;
        Vec4 half;
        LevelShape_GetHalfSizes(shape, &half);
        self->arenaRadius = half.x;
        self->firstEdgeRadius = (100.0f - self->firstEdgePercent) * kHundredth * half.x;
        self->secondEdgeRadius = (100.0f - self->secondEdgePercent) * kHundredth * half.x;
    }
}

// 0x824837B8
static void entityStrategyGruntbotJinjoCombat_OnEnter(Object* object, int32_t state, int32_t old)
{
    const Entity* const entity = static_cast<ActorStrategy*>(object)->entity;
    ActorMind* const mind = entity->mind;
    if (state == kActorStrategyAttack)
    {
        PlayAction(mind, "sumo_ram");
    }
    else if (state == kActorStrategyRetreat)
    {
        mind->destinations[mind->destinationIndex] = Vec4{entity->placedPosition[0], entity->placedPosition[1], entity->placedPosition[2], 0.0f};
        mind->unk180[mind->destinationIndex] = 0.0f;
        PlayAction(mind, "sumo_retreat");
    }
    else
    {
        entityStrategyGruntbot_OnEnter(object, state, old);
    }
}

// 0x82483878
static void entityStrategyGruntbotJinjoCombat_OnLeave(Object* object, int32_t old, int32_t state)
{
    if (old == kActorStrategyAttack || old == kActorStrategyRetreat)
        ClearFlag(static_cast<ActorStrategy*>(object)->entity->body, kActorBodyFlagIsRetreating);
    else
        entityStrategyGruntbot_OnLeave(object, old, state);
}

// 0x82483448
const ObjectClass* EntityStrategyGruntbotJinjoCombat_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotJinjoCombat_GetSize, entityStrategyGruntbotJinjoCombat_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotJinjoCombat_HandleMessage, nullptr},
        entityStrategyGruntbotJinjoCombat_Step,
        entityStrategyGruntbot_LateStep,
        entityStrategyGruntbotJinjoCombat_OnEnter,
        entityStrategyGruntbotJinjoCombat_OnLeave,
    };
    return &objectClass;
}

// 0x82483B98
static void entityStrategyGruntbotMine_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotMineStrategy);
    sizes->paramsSize = sizeof(GruntbotMineParams);
}

// 0x82483C40
static int32_t entityStrategyGruntbotMine_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<GruntbotMineStrategy*>(object);
    const auto* const own = static_cast<const GruntbotMineParams*>(params);
    self->tickCount = 0;
    self->heldFuseTime = own->heldFuseTime;
    self->detachedFuseTime = own->detachedFuseTime;
    self->tickTotal = own->tickTotal;
    self->tickCue = own->tickCue;
    self->lightTime = 0.18f;
    self->lightTimeLeft = 0.0f;
    return 1;
}

// 0x82483C90
static void entityStrategyGruntbotMine_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                             GameWorld* world)
{
    constexpr uint8_t kLight = 1; // the model's value that lights it at 1
    auto* const self = static_cast<GruntbotMineStrategy*>(object);
    CountDown(&self->lightTimeLeft, entity->frameTime);
    ModelObjectValues_Set(&gruntbot::Model(entity)->objectValues, kLight, self->lightTimeLeft <= 0.0f ? 2 : 1);
    if (self->currentStrategy == kActorStrategyAttackAttachedToVehicle)
    {
        if (Flag(body, kActorBodyFlagIsAttachedToAttachAvatar))
        {
            CountDown(&self->fuseTimeLeft, entity->frameTime);
            const float wave = Math_PolynomialSin(Math_Remap(self->fuseTimeLeft, 0.0f, self->heldFuseTime, 0.0f, actor_state::kHalfPi));
            const float ticked = static_cast<float>(self->tickCount) / static_cast<float>(self->tickTotal);
            if (self->fuseTimeLeft <= 0.0f)
            {
                actorStrategy_SetState(self, kActorStrategyExplode);
            }
            else if (wave < 1.0f - ticked)
            {
                ++self->tickCount;
                if (self->tickCue)
                {
                    scene_control::PlayCue(world, &self->tickCue);
                    self->lightTimeLeft = self->lightTime;
                }
            }
        }
    }
    else if (self->currentStrategy == kActorStrategyDetachedFromVehicle)
    {
        CountDown(&self->fuseTimeLeft, entity->frameTime);
        if (self->fuseTimeLeft <= 0.0f)
            actorStrategy_SetState(self, kActorStrategyExplode);
    }
    entityStrategyGruntbot_Step(object, mind, body, entity, world);
}

// 0x82483E90
static void entityStrategyGruntbotMine_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<GruntbotMineStrategy*>(object);
    if (state == kActorStrategyExplode)
    {
        PlayAction(self->entity->mind, "explode");
        return;
    }
    if (state == kActorStrategyAttackAttachedToVehicle)
    {
        self->fuseTimeLeft = self->heldFuseTime;
        self->tickCount = 0;
    }
    else if (state == kActorStrategyDetachedFromVehicle)
    {
        self->fuseTimeLeft = self->detachedFuseTime;
    }
    entityStrategyGruntbot_OnEnter(object, state, old);
}

// 0x82483BB0
const ObjectClass* EntityStrategyGruntbotMine_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotMine_GetSize, entityStrategyGruntbotMine_Init, ObjectClass_DoNothing,
         entityStrategyGruntbot_HandleMessage, nullptr},
        entityStrategyGruntbotMine_Step,
        entityStrategyGruntbot_LateStep,
        entityStrategyGruntbotMine_OnEnter,
        entityStrategyGruntbot_OnLeave,
    };
    return &objectClass;
}
