#include "game/state_ground.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/game_mode.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/vehicle_spawn.h"

using namespace actor_state;

namespace
{
constexpr int32_t kMsgBanjoClimbPoleRemoved = 246; // objMsgId_Banjo_ClimbPole_Removed

// The angle from 0 up to 2 pi.
float WrapPositive(float angle)
{
    const float turns = angle * 0.15915494f;
    return (turns - std::nearbyint(turns - 0.49999999f)) * 6.2831855f;
}
} // namespace

// 0x823694B0
void EulerAngles_LerpWrapped(const float* from, const float* to, float t, float* out)
{
    for (int i = 0; i < 3; ++i)
        out[i] = WrapPositive(WrapAngle(to[i] - from[i]) * t + from[i]);
}

// 0x825101A0
void Polyline_SampleAtFraction(const ClimbPole* pole, float fraction, Vec4* position, float* angles, Vec4* direction)
{
    const ClimbPolePoint* const points = pole->points;
    const auto way = [&](int i)
    {
        return Minus(points[i].position, points[i - 1].position);
    };
    float total = 0.0f;
    for (int i = 1; i < pole->pointCount; ++i)
        total += Length3(way(i));
    float left = total * fraction;
    for (int i = 1; i < pole->pointCount; ++i)
    {
        const Vec4 step = way(i);
        const float length = Length3(step);
        if (left > length)
        {
            left -= length;
            continue;
        }
        const float t = left / length;
        *position = Add(points[i - 1].position, Times(step, t));
        EulerAngles_LerpWrapped(points[i - 1].angles, points[i].angles, t, angles);
        *direction = Vec3_Normalize(step);
        return;
    }
    const int last = pole->pointCount - 1;
    *position = points[last].position;
    for (int i = 0; i < 3; ++i)
        angles[i] = points[last].angles[i];
    *direction = Vec3_Normalize(way(last));
}

namespace
{
struct EntityStateClimbPole : ActorState
{
    float climbSpeed; // 0x60, how fast it climbs
    float roundSpeed; // 0x64, and how fast it goes round, in radians
    uint8_t unk68[8];
    int32_t phase; // 0x70, 1 still, 2 climbing, 3 and 4 going round
    const EntityAnimEntry* stillAnimation;         // 0x74, their animations
    const EntityAnimEntry* climbAnimation;         // 0x78
    const EntityAnimEntry* negativeRoundAnimation; // 0x7C
    const EntityAnimEntry* positiveRoundAnimation; // 0x80
    float fastAnimationSpeed;       // 0x84, the fastest its animations play
    float slowAnimationSpeed;       // 0x88, and the slowest
    StateButtons pressState;        // 0x8C
    StateCallout waterState;        // 0x94
    StateInteractions interactions; // 0xA0
    int32_t topState;               // 0xCC, the state at its top
    int32_t poleGoneState;          // 0xD0, the state once it's gone
    int32_t hasTopState;            // 0xD4, the pole's
    const ClimbPole* pole;          // 0xD8
    float heightFraction;           // 0xDC, how far up it is, 0 to 1
    float dropBelow;                // 0xE0, how far under that its position is
    float roundAngle;               // 0xE4, how far round it is
    float lastRoundAngle;           // 0xE8, where it was a step before
    float freeRoundAngle;           // 0xEC, and two
};
struct EntityStateClimbPoleParams : ActorStateParams
{
    float climbSpeed;         // 0xA8
    float roundSpeed;         // 0xAC, in degrees
    float fastAnimationSpeed; // 0xB0
    float slowAnimationSpeed; // 0xB4
    float bodyBack;           // 0xB8, where its body is held
    float bodyUp;             // 0xBC
    char roundAnimations[4][0x40];        // 0xC0, the animations round a pole
    char sideAnimations[2][0x40];         // 0x1C0, and on one side of it
    char pressState[0x40];                // 0x240
    uint32_t pressButtons;                // 0x280
    StateCalloutParams waterState;        // 0x284
    char topState[0x40];                  // 0x308
    char poleGoneState[0x40];             // 0x348
    StateInteractionsParams interactions; // 0x388
    uint8_t unk494[4];
};
static_assert(sizeof(EntityStateClimbPoleParams) == 0x498);

struct ClimbPoleRemovedMessage : WorldMessage
{
    const void* pole; // 0x04, the pole
};
} // namespace

// 0x82454838. The Xbox gives its own 240 bytes.
void entityStateClimbPole_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateClimbPole);
    sizes->paramsSize = sizeof(EntityStateClimbPoleParams);
}

// 0x82455910
void entityStateClimbPole_SetPhase(ActorState* state, ActorBody* body, int32_t phase)
{
    auto* const self = static_cast<EntityStateClimbPole*>(state);
    if (self->phase == phase)
        return;
    self->phase = phase;
    const EntityAnimEntry* const animations[] = {self->stillAnimation, self->climbAnimation, self->negativeRoundAnimation, self->positiveRoundAnimation};
    if (phase >= 1 && phase <= 4 && animations[phase - 1])
        Entity_PlayAnimEntry(body->entity, animations[phase - 1]);
}

// 0x82455348. Finds how far round the pole the entity is.
void entityStateClimbPole_FindRoundAngle(ActorState* state, Entity* entity)
{
    auto* const self = static_cast<EntityStateClimbPole*>(state);
    const ClimbPole* const pole = self->pole;
    if (!pole)
        return;
    Vec4 point;
    float angles[3];
    Vec4 direction;
    Polyline_SampleAtFraction(pole, self->heightFraction, &point, angles, &direction);
    point.y -= self->dropBelow;
    if (pole->staysOnOneSide == 1)
    {
        self->roundAngle = 0.0f;
    }
    else
    {
        const Vec4 away{entity->position.x - point.x, entity->position.y - point.y, entity->position.z - point.z, 0.0f};
        const Vec4 local{Dot(away, Vector3_RotateByEuler(angles, Vec4{1.0f, 0.0f, 0.0f, 0.0f})),
                         Dot(away, Vector3_RotateByEuler(angles, Vec4{0.0f, 1.0f, 0.0f, 0.0f})),
                         Dot(away, Vector3_RotateByEuler(angles, Vec4{0.0f, 0.0f, 1.0f, 0.0f})), 1.0f};
        Vector3_ToYaw(&self->roundAngle, local);
        self->roundAngle = WrapAngle(self->roundAngle);
        if (pole->maxRoundAngle > 0.0f)
            self->roundAngle = std::clamp(self->roundAngle, -pole->maxRoundAngle, pole->maxRoundAngle);
    }
    self->lastRoundAngle = self->roundAngle;
    self->freeRoundAngle = self->roundAngle;
}

// 0x824548C0
int32_t entityStateClimbPole_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateClimbPole*>(object);
    const auto* const own = static_cast<const EntityStateClimbPoleParams*>(params);
    ActorBody* const body = self->body;
    self->pole = static_cast<const ClimbPole*>(body->climbPole);
    self->heightFraction = body->climbPoleHeight;
    self->dropBelow = body->climbPoleReachUp;
    if (self->pole && self->pole->staysOnOneSide == 1)
    {
        self->stillAnimation = FindAnimation(body, own->sideAnimations[0]);
        self->climbAnimation = FindAnimation(body, own->sideAnimations[1]);
    }
    else
    {
        self->stillAnimation = FindAnimation(body, own->roundAnimations[0]);
        self->climbAnimation = FindAnimation(body, own->roundAnimations[1]);
        self->negativeRoundAnimation = FindAnimation(body, own->roundAnimations[2]);
        self->positiveRoundAnimation = FindAnimation(body, own->roundAnimations[3]);
    }
    self->climbSpeed = own->climbSpeed;
    self->roundSpeed = own->roundSpeed * 0.017453292f;
    self->fastAnimationSpeed = own->fastAnimationSpeed;
    self->slowAnimationSpeed = own->slowAnimationSpeed;
    if (ActorCapsule* const physics = body->capsule)
    {
        physics->targetOffset = Vec4{0.0f, own->bodyUp, -own->bodyBack, 0.0f};
        physics->offset = physics->targetOffset;
        if (physics->carry)
            physics->carry->holdsBehind = 1;
    }
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->topState = StateByName(own->topState);
    self->poleGoneState = StateByName(own->poleGoneState);
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    SetFlag(body, kActorBodyFlagIsOnClimbPole);
    body->isUnpushed = 1;
    body->slideAmount = 0.0f;
    body->hasJumpGoal = 0;
    body->slideRestarted = 1;
    actorBody_ApplySlideAmount(body);
    if (self->pole)
    {
        self->hasTopState = self->pole->hasTopState;
        entityStateClimbPole_FindRoundAngle(self, body->entity);
        entityStateClimbPole_SetPhase(self, body, 1);
    }
    return 1;
}

// 0x82454BE0
void entityStateClimbPole_Destroy(Object* object)
{
    ActorBody* const body = static_cast<EntityStateClimbPole*>(object)->body;
    body->isUnpushed = 0;
    if (ActorCapsule* const physics = body->capsule)
    {
        physics->targetOffset = Vec4{};
        if (physics->carry)
            physics->carry->holdsBehind = 0;
    }
    ClearFlag(body, kActorBodyFlagIsOnClimbPole);
    body->abilityDelays[3] = 0.5f;
    body->timersRun = 1;
    body->climbPoleHeight = -1.0f;
    body->climbPole = nullptr;
}

// 0x824556B8. Goes round the pole by the stick, giving the entity's position and the angles that face the pole.
void entityStateClimbPole_MoveRound(ActorState* state, const float* stick, Entity* entity, Vec4* position,
                                       float* angles, float speed, float limit, const Vec4* direction)
{
    auto* const self = static_cast<EntityStateClimbPole*>(state);
    if (std::fabs(stick[0]) > 0.1f)
        self->roundAngle += entity->frameTime * speed * stick[0];
    if (limit <= 0.0f)
        self->roundAngle = WrapAngle(self->roundAngle);
    else
        self->roundAngle = std::clamp(self->roundAngle, -limit, limit);
    const Vec4 offset =
        Vector3_RotateByEuler(angles, Vector3_MoveAlongYaw(Vec4{}, self->roundAngle, self->pole->radius));
    *position = Add(*position, offset);
    Vector3_ToYaw(&angles[1], Times(offset, -1.0f));
    Math_GetSlopeTilt(*direction, angles[1], &angles[0], &angles[2]);
}

// 0x82454C50
void entityStateClimbPole_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateClimbPole*>(object);
    self->runTime += entity->frameTime;
    float stick[2];
    Entity_GetStick(entity, pad, stick, 0);
    Entity* const own = body->entity;
    body->fallStartPosition[0] = own->position.x;
    body->fallStartPosition[1] = own->position.y;
    body->fallStartPosition[2] = own->position.z;
    const Vec4 still{};
    Actor_SetVelocity(body, &still, false);
    const ClimbPole* const pole = self->pole;
    if (!pole)
    {
        self->nextState = actorState_GetStandState(body);
        return;
    }

    if (body->contacts[3].isHit)
        stick[1] = std::min(stick[1], 0.0f);
    if (Flag(body, kActorBodyFlagIsOnTheFloor))
        stick[1] = std::max(stick[1], 0.0f);
    if (body->contacts[1].isHit)
    {
        // Back to where it was before the wall, and no further that way.
        if (avatar_YawDeltaToPoint(entity, &body->contacts[1].position) >= 0.0f)
        {
            if (stick[0] <= 0.0f)
                self->roundAngle = self->freeRoundAngle;
            stick[0] = std::max(stick[0], 0.0f);
        }
        else
        {
            if (stick[0] >= 0.0f)
                self->roundAngle = self->freeRoundAngle;
            stick[0] = std::min(stick[0], 0.0f);
        }
    }
    else
    {
        self->freeRoundAngle = self->lastRoundAngle;
        self->lastRoundAngle = self->roundAngle;
    }
    const bool round = pole->staysOnOneSide == 0 && std::fabs(stick[0]) > 0.1f;
    bool atEnd = false;
    if (std::fabs(stick[1]) > 0.1f)
    {
        float length = 0.0f;
        for (int i = 1; i < pole->pointCount; ++i)
        {
            const Vec4& from = pole->points[i - 1].position;
            const Vec4& to = pole->points[i].position;
            length += Length3(Vec4{to.x - from.x, to.y - from.y, to.z - from.z, 0.0f});
        }
        self->heightFraction += self->climbSpeed / length * entity->frameTime * stick[1];
        if (self->heightFraction > 1.0f)
        {
            self->heightFraction = 1.0f;
            atEnd = true;
            if (self->hasTopState && self->topState)
            {
                if (pole->hasTopJumpGoal)
                {
                    body->jumpGoal[0] = pole->topJumpGoal.x;
                    body->jumpGoal[1] = pole->topJumpGoal.y;
                    body->jumpGoal[2] = pole->topJumpGoal.z;
                    body->hasJumpGoal = 1;
                }
                self->nextState = self->topState;
                return;
            }
        }
        if (self->heightFraction < 0.0f || (self->heightFraction < 0.5f && Flag(body, kActorBodyFlagIsOnTheFloor)))
        {
            self->nextState = actorState_GetStandState(body);
            return;
        }
    }

    Vec4 position;
    float angles[3];
    Vec4 direction;
    Polyline_SampleAtFraction(pole, self->heightFraction, &position, angles, &direction);
    position.y -= self->dropBelow;
    if (pole->staysOnOneSide == 0)
        entityStateClimbPole_MoveRound(self, stick, entity, &position, angles, self->roundSpeed, pole->maxRoundAngle, &direction);
    else if (pole->staysOnOneSide == 1)
        entityStateClimbPole_MoveRound(self, stick, entity, &position, angles, 0.0f, 0.0f, &direction);
    body->entity->wantedPosition = position;
    Entity_SetWantedAngles(body->entity, angles);
    if (actorState_ChangeOnEnteringWater(self, &self->waterState) || actorState_ChangeOnRecentPress(self, pad, &self->pressState, 1, 1) ||
        actorState_UpdateInteractions(entity, self, pad, &self->interactions))
        return;

    const bool climbing = std::fabs(stick[1]) >= 0.1f;
    const int32_t way = stick[0] >= 0.0f ? 4 : 3;
    const auto climb = [&]
    {
        if ((stick[1] >= 0.0f ? 1.0f : 0.0f) != self->heightFraction)
            entityStateClimbPole_SetPhase(self, body, 2);
    };
    const auto animate = [&](float amount)
    { Actor_SetAnimSlotDuration(entity, 0, std::fabs(amount) * (self->fastAnimationSpeed - self->slowAnimationSpeed) + self->slowAnimationSpeed); };
    switch (self->phase)
    {
    case 1:
        if (climbing)
            climb();
        else if (round && !(pole->maxRoundAngle > 0.0f && std::fabs(self->roundAngle) == std::fabs(pole->maxRoundAngle)))
            entityStateClimbPole_SetPhase(self, body, way);
        break;
    case 2:
        animate(stick[1]);
        Avatar_SetAnimLayerDirection(entity, 0, stick[1] < 0.0f);
        if (!atEnd && climbing)
            break;
        entityStateClimbPole_SetPhase(self, body, round ? way : 1);
        break;
    case 3:
        animate(stick[0]);
        if (climbing)
            climb();
        else if (!round || (pole->maxRoundAngle > 0.0f && self->roundAngle == -pole->maxRoundAngle))
            entityStateClimbPole_SetPhase(self, body, 1);
        else if (stick[0] > 0.0f)
            entityStateClimbPole_SetPhase(self, body, 4);
        break;
    case 4:
        animate(stick[0]);
        if (climbing)
            climb();
        else if (!round || (pole->maxRoundAngle > 0.0f && self->roundAngle == pole->maxRoundAngle))
            entityStateClimbPole_SetPhase(self, body, 1);
        else if (stick[0] < 0.0f)
            entityStateClimbPole_SetPhase(self, body, 3);
        break;
    default:
        break;
    }
}

// 0x82455298
void entityStateClimbPole_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateClimbPole*>(object);
    StepFlip(self, &self->interactions);
}

// 0x824552C0
void entityStateClimbPole_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateClimbPole*>(object);
    const auto* const own = static_cast<const ClimbPoleRemovedMessage*>(message);
    if (own->type != kMsgBanjoClimbPoleRemoved)
    {
        actorState_HandleMessage(object, message);
        return;
    }
    if (own->pole != self->pole)
        return;
    self->pole = nullptr;
    const int32_t next = self->poleGoneState ? self->poleGoneState : actorState_GetStandState(self->body);
    if (next)
        actorBody_ChangeState(self->body, next);
}

// 0x82454850
const ObjectClass* EntityStateClimbPole_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateClimbPole_GetSize, entityStateClimbPole_Init,
                                                entityStateClimbPole_Destroy, entityStateClimbPole_HandleMessage,
                                                nullptr},
                                               entityStateClimbPole_Step,
                                               entityStateClimbPole_LateStep};
    return &objectClass;
}

namespace
{
constexpr int kIdleAnimations = 10;

struct EntityStateIdle : ActorState
{
    int32_t phase;                         // 0x60, 1 going into it, 2 in it, 3 coming out
    const EntityAnimEntry* intoAnimation;  // 0x64, their animations
    const EntityAnimEntry* idleAnimation;  // 0x68
    const EntityAnimEntry* outOfAnimation; // 0x6C
    int32_t afterState;           // 0x70, the state after it
    uint32_t activeFlag;          // 0x74, a flag it sets
    int32_t tiltsWithGround;      // 0x78, set, it stands on the ground's slope
    int32_t restoresModel;        // 0x7C, set, it puts modelBefore back
    int32_t repeatsLeft;          // 0x80, how many times more idleAnimation plays
    ModelObjectValues modelBefore; // 0x84, its model's from before
    int32_t touchedState;         // 0xCC, a state
    Vec4 rootPosition;            // 0xD0, where its animation has moved it
    float rootAngles[3];          // 0xE0, and turned it
    Vec4 rootRotation;            // 0xF0, that as a rotation
};
struct EntityStateIdleParams : ActorStateParams
{
    struct Entry
    {
        char animation[0x40]; // 0x00
        float weight;         // 0x40, how likely it is
        float pitch;          // 0x44, how far it's pitched
    };
    char afterState[0x40];        // 0xA8
    char activeFlag[0x40];        // 0xE8
    int32_t tiltsWithGround;      // 0x128
    int32_t repeatCount;          // 0x12C
    int32_t restoresModel;        // 0x130
    Entry idles[kIdleAnimations]; // 0x134
    char touchedState[0x40];      // 0x404
};
static_assert(sizeof(EntityStateIdleParams) == 0x444);

// Has what moves its body hold it where the animation puts it.
void HoldIdle(EntityStateIdle* self, ActorBody* body)
{
    body->mover->goalRotation = self->rootRotation;
    body->mover->goalPosition = self->rootPosition;
    body->mover->hasGoalRotation = 1;
    body->mover->hasGoalPosition = 1;
}
} // namespace

// 0x824633C0. The Xbox gives its own 256 bytes.
void entityStateIdle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateIdle);
    sizes->paramsSize = sizeof(EntityStateIdleParams);
}

// 0x824633D8
int32_t entityStateIdle_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateIdle*>(object);
    const auto* const own = static_cast<const EntityStateIdleParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->afterState = StateByName(own->afterState);
    self->tiltsWithGround = own->tiltsWithGround;
    self->repeatsLeft = own->repeatCount;
    self->restoresModel = own->restoresModel;
    self->modelBefore = reinterpret_cast<const ModelInstance*>(entity->model)->objectValues;
    self->activeFlag = FlagByName(own->activeFlag);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    SetFlag(body, kActorBodyFlagIsIdle);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PutStepAssist(body, true);

    int32_t count = 0;
    float total = 0.0f;
    for (const auto& entry : own->idles)
    {
        if (entry.animation[0] && entry.weight > 0.0f)
        {
            ++count;
            total += entry.weight;
        }
    }
    if (!count)
        return 0;
    int32_t chosen = entity->idleAnimation;
    if (chosen < 0 || chosen >= count)
    {
        const float wanted = Random() * total;
        chosen = count - 1;
        float sum = 0.0f;
        for (int32_t i = 0; i < count; ++i)
        {
            sum += own->idles[i].weight;
            if (sum >= wanted)
            {
                chosen = i;
                break;
            }
        }
    }

    const EntityStateIdleParams::Entry& entry = own->idles[chosen];
    self->idleAnimation = FindAnimation(body, entry.animation);
    self->intoAnimation = Entity_PickAnim(entity, entry.animation, "into");
    self->outOfAnimation = Entity_PickAnim(entity, entry.animation, "outof");
    self->phase = self->intoAnimation ? 1 : 2;
    Entity_PlayAnimEntry(entity, self->intoAnimation ? self->intoAnimation : self->idleAnimation);
    float s;
    float c;
    Math_SinCos(entry.pitch * 0.5f, &s, &c);
    if (body->capsule)
        body->capsule->targetTurn = Vec4{s, 0.0f, 0.0f, c};
    self->touchedState = StateByName(own->touchedState);
    if (body->physicsKind == 1)
    {
        self->rootPosition = entity->position;
        Entity_GetWorldAngles(entity, self->rootAngles);
        self->rootRotation = Quat_Normalize(Quat_FromEuler(self->rootAngles));
    }
    return 1;
}

// 0x82463BE8
void entityStateIdle_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateIdle*>(object);
    ActorBody* const body = self->body;
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsIdle);
    ClearStepAssist(body);
    if (body->physicsKind == 1 && body->mover)
    {
        body->mover->hasGoalRotation = 0;
        body->mover->hasGoalPosition = 0;
    }
    if (self->restoresModel)
    {
        ModelObjectValues& values = reinterpret_cast<ModelInstance*>(body->entity->model)->objectValues;
        values = self->modelBefore;
        values.firstSlotChanged = 1;
        values.secondSlotChanged = 1;
    }
    if (body->capsule)
        body->capsule->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// 0x82463CD8
void entityStateIdle_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateIdle*>(object);
    self->runTime += entity->frameTime;
    actorBody_StandUpright(body);
    if (self->tiltsWithGround)
        actorBody_TiltWithGround(body);
    bool over = false;
    if (self->phase == 1)
    {
        if (AnimationDone(entity))
        {
            Entity_PlayAnimEntry(body->entity, self->idleAnimation);
            self->phase = 2;
        }
    }
    else if (self->phase == 2)
    {
        if (AnimationDone(entity) || !StickIdle(pad, entity))
        {
            if (self->repeatsLeft)
            {
                --self->repeatsLeft;
                Entity_PlayAnimEntry(body->entity, self->idleAnimation);
            }
            else if (self->outOfAnimation)
            {
                Entity_PlayAnimEntry(body->entity, self->outOfAnimation);
                self->phase = 3;
            }
            else
            {
                over = true;
            }
        }
    }
    else if (self->phase == 3)
    {
        over = AnimationDone(entity);
    }
    if (over)
    {
        self->nextState = self->afterState ? self->afterState : actorState_GetStandState(body);
        return;
    }
    if (actorState_ChangeOnTouchingVehicle(self, &self->touchedState) || body->physicsKind != 1)
        return;

    float turned[3];
    if (Entity_GetRootTurn(body->entity, turned))
    {
        for (int i = 0; i < 3; ++i)
            self->rootAngles[i] += turned[i];
        self->rootRotation = Quat_Normalize(Quat_FromEuler(self->rootAngles));
    }
    Vec4 moved;
    if (Entity_GetRootTranslation(body->entity, &moved))
        self->rootPosition = Add(self->rootPosition, moved);
    HoldIdle(self, body);
}

// 0x821D49F8
const ObjectClass* EntityStateIdle_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateIdle_GetSize, entityStateIdle_Init, entityStateIdle_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateIdle_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
struct EntityStateSkid : ActorState
{
    Vec4 tippedRotation;           // 0x60, the way it's held, tipped back along its velocity
    int32_t phase;                 // 0x70, 0 until it hops, then 2
    float friction;                // 0x74, how hard the ground slows it
    float endSpeedSquared;         // 0x78, the speed squared it ends under
    float tipAngle;                // 0x7C, how far back it's tipped
    float hopSpeed;                // 0x80, the speed it hops at
    int32_t afterState;            // 0x84, the state after it
    CalloutEffects calloutEffects; // 0x88, what its callout started
    int32_t calloutOn;             // 0xF0, set while that lasts
};
struct EntityStateSkidParams : ActorStateParams
{
    float friction;        // 0xA8
    float endSpeed;        // 0xAC
    float hopSpeed;        // 0xB0
    float tipAngle;        // 0xB4
    char afterState[0x40]; // 0xB8
};
static_assert(sizeof(EntityStateSkidParams) == 0xF8);
} // namespace

// 0x8246F1C0. The Xbox gives its own 256 bytes.
void entityStateSkid_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSkid);
    sizes->paramsSize = sizeof(EntityStateSkidParams);
}

// 0x8246F508
void entityStateSkid_GetTippedRotation(ActorState* state, Vec4* rotation)
{
    const auto* const self = static_cast<const EntityStateSkid*>(state);
    float angles[3] = {self->tipAngle, 0.0f, 0.0f};
    Vector3_ToYaw(&angles[1], self->body->entity->velocity);
    *rotation = Quat_Normalize(Quat_FromEuler(angles));
}

// 0x8246F248
int32_t entityStateSkid_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSkid*>(object);
    const auto* const own = static_cast<const EntityStateSkidParams*>(params);
    if (self->body->entity->body->physicsKind != 1)
        return 0;
    self->friction = own->friction;
    self->endSpeedSquared = own->endSpeed * own->endSpeed;
    self->tipAngle = own->tipAngle;
    self->hopSpeed = own->hopSpeed;
    self->afterState = StateByName(own->afterState);
    entityStateSkid_GetTippedRotation(self, &self->tippedRotation);
    self->phase = 0;
    return 1;
}

// 0x8246F9D8. Starts or ends its callout, and moves what it started along.
void entityStateSkid_UpdateCallout(ActorState* state, int32_t on)
{
    auto* const self = static_cast<EntityStateSkid*>(state);
    Entity* const entity = self->body->entity;
    if (on != self->calloutOn)
    {
        self->calloutOn = on;
        if (!on)
            CalloutEffects_Stop(entity, &self->calloutEffects);
        else if (entity->world)
            AvatarCallout_RunWithId(entity->callouts, 234, AvatarCallout_RunKeepingEffects, nullptr, entity, &self->calloutEffects);
    }
    if (self->calloutOn)
        CalloutEffects_MoveToEntity(entity, &self->calloutEffects);
}

// 0x8246F300
void entityStateSkid_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSkid*>(object);
    if (self->body->mover)
        self->body->mover->hasGoalRotation = 0;
    entityStateSkid_UpdateCallout(self, 0);
}

// 0x8246F388
void entityStateSkid_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateSkid*>(object);
    void* const body = entity->rigidBody;
    if (!self->phase)
    {
        const Vec4 impulse{0.0f, entity->mass * self->hopSpeed, 0.0f, 0.0f};
        hkpRigidBody_applyLinearImpulse(body, &impulse);
        self->phase = 2;
        ActorRigidMover* const mover = self->body->entity->body->mover;
        mover->goalRotation = self->tippedRotation;
        mover->hasGoalRotation = 1;
        return;
    }
    if (self->phase != 2)
        return;
    if (!Flag(entity->body, kActorBodyFlagIsOnTheFloor))
    {
        entityStateSkid_UpdateCallout(self, 0);
        return;
    }
    entityStateSkid_UpdateCallout(self, 1);
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    if (Dot(velocity, velocity) >= self->endSpeedSquared)
    {
        const Vec4 force = Times(velocity, -(entity->mass * self->friction));
        HavokRigidBody_ApplyForce(body, entity->frameTime, &force);
    }
    else
    {
        self->nextState = self->afterState;
    }
}

// 0x8246F1D8
const ObjectClass* EntityStateSkid_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSkid_GetSize, entityStateSkid_Init, entityStateSkid_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               actorState_Step,
                                               entityStateSkid_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateSlide : ActorState
{
    float minVelocityYBefore;              // 0x60, the body's minVelocityY from before
    float topSpeed;                        // 0x64, its top speed
    float speed;                           // 0x68, its speed
    float acceleration;                    // 0x6C, how fast that rises
    float steerScale;                      // 0x70, how far the stick steers it
    int32_t pitchesWithSlope;              // 0x74, set, it's pitched along the slope
    int32_t hasSlopeAngles;                // 0x78, set once slopePitch and slopeYaw are the slope's
    int32_t playsLoopSound;                // 0x7C, set, its slot sound 4 plays
    int32_t playsSecondSound;              // 0x80, and slot sound 1
    int32_t phase;                         // 0x84, 0 while startAnimation plays, 1 after
    const EntityAnimEntry* startAnimation; // 0x88
    const EntityAnimEntry* slideAnimation; // 0x8C
    StateFlagButtons flagPressState;       // 0x90
    StateOnFloor slowOnFloorState;       // 0x9C, once it's slow
    StateOnFloor stickOnFloorState;      // 0xA8, with the stick pushed
    StateCallout waterState;               // 0xB4
    int32_t fallState;                     // 0xC0, the state over a drop
    StateButtons jumpState;                // 0xC4, a jump's
    int32_t grabsLedges;                   // 0xCC, set, it grabs ledges
    float noJumpTime;                      // 0xD0, how long until it may jump
    StateInteractions interactions;        // 0xD4
    float jumpSlideLoss;                   // 0x100, how much of the half second to its full speed a jump leaves
    CalloutEffects calloutEffects;         // 0x104, what its callout started
    Vec4 slopeNormal;                      // 0x170, the slope's normal
    float slopePitch;                      // 0x180, the pitch down the slope
    float slopeYaw;                        // 0x184, and the yaw
    float secondRumble;                    // 0x188, its pad's rumble
    float firstRumble;                     // 0x18C
};
struct EntityStateSlideParams : ActorStateParams
{
    uint8_t unkA8[0x40];
    float minVelocityY;                    // 0xE8, the body's
    float topSpeed;                        // 0xEC
    float acceleration;                    // 0xF0
    float steerScale;                      // 0xF4
    int32_t pitchesWithSlope;              // 0xF8
    char startAnimation[0x40];             // 0xFC
    char slideAnimation[0x40];             // 0x13C
    AssetId loopSound;                     // 0x17C
    AssetId secondSound;                   // 0x180
    StateFlagButtonsParams flagPressState; // 0x184
    char slowOnFloorState[0x40];          // 0x208
    int32_t slowIgnoresMovable;            // 0x248
    int32_t slowIgnoresTarget;             // 0x24C
    char stickOnFloorState[0x40];         // 0x250
    int32_t stickIgnoresMovable;           // 0x290
    int32_t stickIgnoresTarget;            // 0x294
    StateCalloutParams waterState;         // 0x298
    char fallState[0x40];                  // 0x31C
    float noJumpTime;                      // 0x35C
    float jumpSlideLoss;                   // 0x360
    char jumpState[0x40];                  // 0x364
    uint32_t jumpButtons;                  // 0x3A4
    StateInteractionsParams interactions;  // 0x3A8
    uint8_t unk4B4[4];
    float secondRumble; // 0x4B8
    float firstRumble;  // 0x4BC
};
static_assert(sizeof(EntityStateSlideParams) == 0x4C0);
} // namespace

// 0x8246FA88. The Xbox gives its own 400 bytes.
void entityStateSlide_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSlide);
    sizes->paramsSize = sizeof(EntityStateSlideParams);
}

// 0x8246FB10
int32_t entityStateSlide_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSlide*>(object);
    const auto* const own = static_cast<const EntityStateSlideParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->topSpeed = own->topSpeed;
    self->speed = own->topSpeed * 0.1f;
    self->acceleration = own->acceleration;
    self->steerScale = own->steerScale;
    self->pitchesWithSlope = own->pitchesWithSlope;
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->slowOnFloorState = {StateByName(own->slowOnFloorState), own->slowIgnoresMovable, own->slowIgnoresTarget};
    self->stickOnFloorState = {StateByName(own->stickOnFloorState), own->stickIgnoresMovable, own->stickIgnoresTarget};
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->fallState = StateByName(own->fallState);
    self->jumpState = {StateByName(own->jumpState), own->jumpButtons};
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->grabsLedges = body->states.states && actorBody_FindState(&body->states, kStateLedgeGrab);
    self->noJumpTime = own->noJumpTime;
    self->jumpSlideLoss = own->jumpSlideLoss;
    self->secondRumble = own->secondRumble;
    self->firstRumble = own->firstRumble;
    self->minVelocityYBefore = body->minVelocityY;
    body->minVelocityY = own->minVelocityY;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    if (body->abilityDelays[4] <= 0.0f)
        Entity_RunCallouts(entity, 232, nullptr);
    body->timersRun = 1;
    body->abilityDelays[4] = 0.5f;
    if (entity->world)
        AvatarCallout_RunWithId(entity->callouts, 234, AvatarCallout_RunKeepingEffects, nullptr, entity, &self->calloutEffects);
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    self->slopeYaw = angles[1];
    self->startAnimation = FindAnimation(body, own->startAnimation);
    self->slideAnimation = FindAnimation(body, own->slideAnimation);
    Entity_PlayAnimEntry(entity, self->startAnimation ? self->startAnimation : self->slideAnimation);
    self->phase = self->startAnimation ? 0 : 1;
    if (own->loopSound)
    {
        avatar_PlaySlotSound(entity, 4, &own->loopSound, nullptr, nullptr, 0);
        self->playsLoopSound = 1;
    }
    if (own->secondSound)
    {
        avatar_PlaySlotSound(entity, 1, &own->secondSound, nullptr, nullptr, 0);
        self->playsSecondSound = 1;
    }
    return 1;
}

// 0x8246FE40
void entityStateSlide_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSlide*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    body->minVelocityY = self->minVelocityYBefore;
    if (body->capsule)
    {
        body->capsule->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
        body->capsule->targetOffset = Vec4{};
    }
    if (self->playsLoopSound)
        AudioEmitter_Release(&entity->soundSlots[4].handle, true, 0);
    if (self->playsSecondSound)
        AudioEmitter_Release(&entity->soundSlots[1].handle, true, 0);
    CalloutEffects_Stop(entity, &self->calloutEffects);
}

// 0x82470398. Its velocity down the slope, sped up while it slides and steered across by the stick.
Vec4 entityStateSlide_MoveDownSlope(ActorState* state, ActorBody* body, const WorldPad* pad, const Vec4* normal,
                                   bool sliding)
{
    auto* const self = static_cast<EntityStateSlide*>(state);
    if (normal->x == 0.0f && normal->z == 0.0f)
        return Vec4{};
    Entity* const entity = body->entity;
    self->speed = sliding ? std::min(entity->frameTime * self->acceleration + self->speed, self->topSpeed) : self->speed * 0.8f;
    Vec4 velocity = Vector3_MoveAlongAngles(Vec4{}, self->slopePitch, self->slopeYaw, self->speed);
    if (pad && sliding && !StickIdle(pad, entity))
    {
        const Vec4 side = Vec3_Normalize(
            Vec3_Cross(Vec4{0.0f, 1.0f, 0.0f, 0.0f}, Vec4{normal->x, 0.0f, normal->z, 0.0f}));
        float stick[2];
        Entity_GetStick(entity, pad, stick, 0);
        const float amount = stick[1] * side.x + stick[0] * side.z;
        velocity = Add(velocity, Times(side, body->baseRunSpeed * self->steerScale * amount));
    }
    float pitch = self->slopePitch;
    float yaw = self->slopeYaw;
    Vector3_ToPitchYaw(&pitch, &yaw, velocity);
    body->rootMotionAngles[0] = pitch;
    body->rootMotionAngles[1] = yaw;
    Actor_SetVelocity(body, &velocity, false);
    SetTarget(body, velocity);
    return velocity;
}

// 0x8246FEF0
void entityStateSlide_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateSlide*>(object);
    const float before = self->runTime;
    self->runTime += entity->frameTime;
    const bool sliding = Flag(body, kActorBodyFlagIsSliding);
    if (body->contacts[0].isHit)
    {
        self->slopeNormal = body->contacts[0].normal;
        if (const ActorCapsule* const physics = body->capsule)
        {
            const Vec4& floor = physics->floorNormal;
            if (floor.x != 0.0f || floor.y != 0.0f || floor.z != 0.0f)
                self->slopeNormal = floor;
        }
        float pitch;
        float yaw;
        if ((self->hasSlopeAngles && self->slopeNormal.y >= 0.99000001f) || !Vector3_ToPitchYaw(&pitch, &yaw, self->slopeNormal))
        {
            self->slopePitch = 0.0f;
        }
        else if (!self->hasSlopeAngles)
        {
            self->hasSlopeAngles = 1;
            self->slopeYaw = yaw;
            self->slopePitch = pitch + kHalfPi;
        }
    }

    Vec4 velocity{};
    if (self->phase == 0)
    {
        velocity = entityStateSlide_MoveDownSlope(self, body, nullptr, &self->slopeNormal, sliding);
        if (AnimationDone(entity))
        {
            Entity_PlayAnimEntry(body->entity, self->slideAnimation);
            self->phase = 1;
        }
    }
    else if (self->phase == 1)
    {
        velocity = entityStateSlide_MoveDownSlope(self, body, pad, &self->slopeNormal, sliding);
    }
    float angles[3] = {0.0f, self->slopeYaw, 0.0f};
    Vector3_ToYaw(&angles[1], velocity);
    if (self->pitchesWithSlope)
        angles[0] = self->slopePitch;
    Entity_SetWantedAngles(body->entity, angles);
    actorBody_TiltWithGround(body);
    if (Entity_IsLocalHumanPlayer(entity) && Entity_IsGroupReleased(entity))
    {
        RumbleMotors& motors = g_rumbleMotors[entity->player->padIndex];
        motors.requestedLevels[0] = std::max(motors.requestedLevels[0], self->firstRumble);
        motors.requestedLevels[1] = std::max(motors.requestedLevels[1], self->secondRumble);
    }

    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    if (before >= self->noJumpTime)
    {
        if (actorState_ChangeOnRecentPress(self, pad, &self->jumpState, 1, 0))
        {
            body->slideAmount = std::max(0.5f - self->jumpSlideLoss, 0.0f);
            actorBody_ApplySlideAmount(body);
            return;
        }
        if (actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState))
            return;
    }
    if (self->fallState && actorBody_IsOverDrop(self->body, 2.75f))
    {
        self->nextState = self->fallState;
        return;
    }
    if (actorState_UpdateInteractions(entity, self, pad, &self->interactions) || sliding || body->slideAmount == 0.5f)
        return;
    const StateOnFloor* record = StickIdle(pad, entity) ? nullptr : &self->stickOnFloorState;
    if ((!record || !record->state) && Length3(entity->velocity) < 0.25f)
        record = &self->slowOnFloorState;
    if (record && record->state)
        actorState_ChangeOnDryFloor(self, record);
}

// 0x82470300
void entityStateSlide_LateStep(Object* object, ActorBody* body, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateSlide*>(object);
    if (!StepFlip(self, &self->interactions) && !actorBody_IsNearFloor(body, 0.15000001f) && self->grabsLedges)
        actorState_ChangeOnReachingLedge(self);
}

// 0x8246FAA0
const ObjectClass* EntityStateSlide_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSlide_GetSize, entityStateSlide_Init,
                                                entityStateSlide_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateSlide_Step,
                                               entityStateSlide_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateStand : ActorState
{
    Vec4 startPosition;  // 0x60, where it stood as it started
    Vec4 startDirection; // 0x70, the way it faced
    int32_t moveState;           // 0x80, the state as the stick is pushed
    uint8_t unk84;               // 0x84, its params' unk16C
    uint8_t unk85;               // 0x85, their unk170
    uint8_t freezesAnimation;    // 0x86, set, it runs Avatar_HoldAnimLayer on its first slot
    uint8_t skipsCollision;      // 0x87, set, it counts in the body's noCollisionCount
    int32_t animationValueIndex; // 0x88, an animation value it sets, -1 for none
    uint8_t keepsAnimationValue; // 0x8C, set, that stays after it
    uint8_t ignoresStick;        // 0x8D, set, the stick doesn't turn it
    uint8_t tiltsWithGround;     // 0x8E, set, it's tilted with the ground
    uint8_t unk8F;               // 0x8F, set, it clears the entity's unk9B4
    int32_t unk90;               // 0x90, that from before
    uint32_t activeFlag;      // 0x94, a flag it sets
    int32_t unk98;            // 0x98, its params' unk194, or the body's unk3D0
    float maxDistance;        // 0x9C, how far from startPosition it may be moved
    float maxDistanceSquared; // 0xA0, squared
    int32_t turnState;        // 0xA4, the state to turn with
    uint8_t playsSound;       // 0xA8, set, its slot sound 4 plays
    int32_t pushState;        // 0xAC, the state as it's at a wall
    float targetYaw;          // 0xB0, the yaw it turns to
    StateButtons pressState; // 0xB4
    int32_t slideState;      // 0xBC, a state
    StateFlagButtons flagPressState; // 0xC0
    StateButtons boltHeadState;     // 0xCC
    int32_t fallState;              // 0xD4, the state over a drop
    StateCallout waterState;        // 0xD8
    StateInteractions interactions; // 0xE4
    int32_t touchedState;           // 0x110, the state once it has been moved
};
struct EntityStateStandParams : ActorStateParams
{
    char moveState[0x40]; // 0xA8
    uint8_t unkE8[0x44];
    char activeFlag[0x40]; // 0x12C
    int32_t unk16C;
    int32_t unk170;
    int32_t freezesAnimation;    // 0x174
    int32_t skipsCollision;      // 0x178
    int32_t animationValueIndex; // 0x17C
    int32_t keepsAnimationValue; // 0x180
    int32_t ignoresStick;        // 0x184
    int32_t unk188;
    int32_t tiltsWithGround; // 0x18C
    AssetId sound;           // 0x190
    int32_t unk194;
    char pushState[0x40];                  // 0x198
    char turnState[0x40];                  // 0x1D8
    float maxDistanceScale;                // 0x218
    char pressState[0x40];                 // 0x21C
    uint32_t pressButtons;                 // 0x25C
    char slideState[0x40];                 // 0x260
    StateFlagButtonsParams flagPressState; // 0x2A0
    char boltHeadState[0x40];              // 0x324
    uint32_t boltHeadButtons;              // 0x364
    char fallState[0x40];                  // 0x368
    StateCalloutParams waterState;         // 0x3A8
    StateInteractionsParams interactions;  // 0x42C
    uint8_t unk538[4];
    char touchedState[0x40]; // 0x53C
};
static_assert(sizeof(EntityStateStandParams) == 0x57C);
} // namespace

// 0x82471508. The Xbox gives its own 288 bytes.
void entityStateStand_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateStand);
    sizes->paramsSize = sizeof(EntityStateStandParams);
}

// 0x82471520
int32_t entityStateStand_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateStand*>(object);
    const auto* const own = static_cast<const EntityStateStandParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->moveState = StateByName(own->moveState);
    self->unk84 = static_cast<uint8_t>(own->unk16C);
    self->unk85 = static_cast<uint8_t>(own->unk170);
    self->freezesAnimation = static_cast<uint8_t>(own->freezesAnimation);
    self->skipsCollision = static_cast<uint8_t>(own->skipsCollision);
    self->activeFlag = FlagByName(own->activeFlag);
    self->animationValueIndex = own->animationValueIndex;
    self->keepsAnimationValue = static_cast<uint8_t>(own->keepsAnimationValue);
    self->ignoresStick = static_cast<uint8_t>(own->ignoresStick);
    self->tiltsWithGround = static_cast<uint8_t>(own->tiltsWithGround);
    self->maxDistance = entity->modelScale * entity->capsuleRadius * own->maxDistanceScale * entity->scaleZ;
    self->maxDistanceSquared = self->maxDistance * self->maxDistance;
    self->turnState = StateByName(own->turnState);
    self->pushState = StateByName(own->pushState);
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    self->targetYaw = angles[1];
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->slideState = StateByName(own->slideState);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    self->fallState = StateByName(own->fallState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->touchedState = StateByName(own->touchedState);
    self->unk8F = static_cast<uint8_t>(own->unk188);
    self->unk90 = entity->unk9B4;
    SetFlag(body, kActorBodyFlagIsStanding);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PutStepAssist(body, true);
    body->knockDownCount = 0;
    if (self->freezesAnimation)
        Avatar_HoldAnimLayer(entity, 0);
    if (own->sound)
    {
        avatar_PlaySlotSound(entity, 4, &own->sound, nullptr, nullptr, 0);
        self->playsSound = 1;
    }
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    if (self->animationValueIndex != -1)
        Entity_SetModelValue(entity, static_cast<uint8_t>(self->animationValueIndex), 1, false);
    self->unk98 = own->unk194 ? 1 : body->unk3D0;
    if (self->skipsCollision)
        ++body->noCollisionCount;
    if (self->unk8F && entity->secondModel)
        entity->unk9B4 = 0;
    if (body->physicsKind == 1)
    {
        self->startPosition = entity->position;
        self->startDirection = Times(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
        const Vec4 ahead = Add(entity->position, self->startDirection);
        HoldRotation(body, actorBody_GetRotationOnGround(body, &ahead));
        ++entity->collisionInfo.sounds.holdCount;
        ++entity->collisionInfo.effects.holdCount;
    }
    return 1;
}

// 0x82471A30
void entityStateStand_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateStand*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    ClearFlag(body, kActorBodyFlagIsStanding);
    if (self->freezesAnimation)
        Avatar_ReleaseAnimLayer(entity, 0);
    if (self->playsSound)
        AudioEmitter_Release(&entity->soundSlots[4].handle, true, 0);
    if (body->physicsKind == 1)
    {
        ReleaseRotation(body);
        RestoreCollisions(body);
    }
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (self->animationValueIndex != -1 && !self->keepsAnimationValue)
        Entity_SetModelValue(entity, static_cast<uint8_t>(self->animationValueIndex), 0, false);
    ClearStepAssist(body);
    if (self->skipsCollision)
        actorBody_EndNoCollision(body);
    if (self->unk8F && entity->secondModel)
        entity->unk9B4 = self->unk90;
}

// 0x82471BA8
void entityStateStand_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateStand*>(object);
    self->runTime += entity->frameTime;
    int32_t found = 0;
    actorState_PlayAnimOnLoopEnd(self, nullptr);
    if (body->physicsKind == 1 && entity->isPlayerNear && !(entity->mind && entity->mind->target))
    {
        const Vec4 ahead = Add(body->entity->position, self->startDirection);
        body->mover->goalRotation = actorBody_GetRotationOnGround(body, &ahead);
    }
    if (actorState_ChangeOnTouchingVehicle(self, &self->touchedState) || actorState_UpdateInteractions(entity, self, pad, &self->interactions) ||
        actorState_ChangeOnEnteringWater(self, &self->waterState) || actorState_ChangeOnSliding(self, &self->slideState, 1) ||
        actorState_ChangeOnRecentPress(self, pad, &self->pressState, 0, 1) || actorState_ChangeOnBoltHeadPress(self, pad, &self->boltHeadState, &found) ||
        (!found && actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState)))
        return;
    if (entity->age > 0.0f && self->fallState && actorBody_IsOverDrop(self->body, 1.0f))
    {
        self->nextState = self->fallState;
        return;
    }

    float turn = 0.0f;
    if (self->ignoresStick)
        actorBody_StandUpright(body);
    else
        turn = actorBody_TurnWithStick(body, entity, pad, self->tiltsWithGround, &self->targetYaw);
    if (self->moveState && !StickIdle(pad, entity) && std::fabs(turn) < kSixthPi)
    {
        self->nextState = self->moveState;
        return;
    }
    if (body->physicsKind == 1 && self->touchedState)
    {
        const Entity* const own = body->entity;
        const float x = own->position.x - self->startPosition.x;
        const float z = own->position.z - self->startPosition.z;
        bool moved = std::fabs(own->position.y - self->startPosition.y) > self->maxDistance;
        if (!moved && x * x + z * z > self->maxDistanceSquared)
        {
            for (const auto* record = InlineArray_Begin<CollisionContactRecord>(own->collisionInfo.records);
                 record != InlineArray_End<CollisionContactRecord>(own->collisionInfo.records); ++record)
                moved = moved || record->otherEntity != entity->world->background;
        }
        if (moved)
        {
            self->nextState = self->touchedState;
            return;
        }
    }
    if (self->turnState && std::fabs(turn) > kSixthPi)
        self->nextState = self->turnState;
}

// 0x82471F00
void entityStateStand_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateStand*>(object);
    if (StepFlip(self, &self->interactions))
        return;
    if (self->pushState && actorState_IsRunningIntoWall(self, 1))
    {
        self->nextState = self->pushState;
        return;
    }
    if (body->physicsKind != 1 || !entity->isPlayerNear || Flag(body, kActorBodyFlagIsGuardingSetupPosition))
        return;
    if (Flag(body, kActorBodyFlagIsOnTheFloor))
    {
        body->mover->goalPosition = body->entity->position;
        body->mover->hasGoalPosition = 1;
    }
    else if (body->mover)
    {
        body->mover->hasGoalPosition = 0;
    }
}

// 0x8222E300
const ObjectClass* EntityStateStand_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateStand_GetSize, entityStateStand_Init,
                                                entityStateStand_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateStand_Step,
                                               entityStateStand_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateTurn : ActorState
{
    int32_t afterState;       // 0x60, the state once it has turned
    int32_t movingAfterState; // 0x64, and with the stick still pushed
    int32_t turnWay;          // 0x68, 0 until it turns, then 1 or 2 for the way
    const EntityAnimEntry* negativeTurnAnimation; // 0x6C, their animations
    const EntityAnimEntry* positiveTurnAnimation; // 0x70
    float maxAngleOff;       // 0x74, how far off it may be
    float pushedMaxAngleOff; // 0x78, and with the stick pushed past pushedStickAmount
    float pushedStickAmount; // 0x7C
    float targetYaw;         // 0x80, the yaw it turns to
    StateButtons pressState;         // 0x84
    int32_t slideState;              // 0x8C, a state
    StateFlagButtons flagPressState; // 0x90
    StateButtons boltHeadState;      // 0x9C
    int32_t fallState;               // 0xA4, the state over a drop
    StateCallout waterState;         // 0xA8
    StateOnFloor onFloorState;     // 0xB4
    StateButtons ceilingPressState;  // 0xC0
    StateInteractions interactions;  // 0xC8
};
struct EntityStateTurnParams : ActorStateParams
{
    char afterState[0x40];                 // 0xA8
    char movingAfterState[0x40];           // 0xE8
    char negativeTurnAnimation[0x40];      // 0x128
    char positiveTurnAnimation[0x40];      // 0x168
    float maxAngleOff;                     // 0x1A8
    float pushedMaxAngleOff;               // 0x1AC
    float pushedStickAmount;               // 0x1B0
    char pressState[0x40];                 // 0x1B4
    uint32_t pressButtons;                 // 0x1F4
    char slideState[0x40];                 // 0x1F8
    StateFlagButtonsParams flagPressState; // 0x238
    char boltHeadState[0x40];              // 0x2BC
    uint32_t boltHeadButtons;              // 0x2FC
    char fallState[0x40];                  // 0x300
    StateCalloutParams waterState;         // 0x340
    char onFloorState[0x40];              // 0x3C4
    int32_t onFloorIgnoresMovable;        // 0x404
    int32_t onFloorIgnoresTarget;         // 0x408
    char ceilingPressState[0x40];          // 0x40C
    uint32_t ceilingPressButtons;          // 0x44C
    StateInteractionsParams interactions;  // 0x450
    uint8_t unk55C[4];
};
static_assert(sizeof(EntityStateTurnParams) == 0x560);
} // namespace

// 0x82478040. The Xbox gives its own 244 bytes.
void entityStateTurn_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateTurn);
    sizes->paramsSize = sizeof(EntityStateTurnParams);
}

// 0x824780C8
int32_t entityStateTurn_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateTurn*>(object);
    const auto* const own = static_cast<const EntityStateTurnParams*>(params);
    ActorBody* const body = self->body;
    self->afterState = StateByName(own->afterState);
    self->movingAfterState = StateByName(own->movingAfterState);
    self->turnWay = 0;
    self->negativeTurnAnimation = FindAnimation(body, own->negativeTurnAnimation);
    self->positiveTurnAnimation = FindAnimation(body, own->positiveTurnAnimation);
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->slideState = StateByName(own->slideState);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    self->fallState = StateByName(own->fallState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    self->ceilingPressState = {StateByName(own->ceilingPressState), own->ceilingPressButtons};
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->maxAngleOff = own->maxAngleOff;
    self->pushedMaxAngleOff = own->pushedMaxAngleOff;
    self->pushedStickAmount = own->pushedStickAmount;
    float angles[3];
    Entity_GetWorldAngles(body->entity, angles);
    self->targetYaw = angles[1];
    SetFlag(body, kActorBodyFlagIsTurning);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PutStepAssist(body);
    return 1;
}

// 0x82478378
void entityStateTurn_Destroy(Object* object)
{
    ActorBody* const body = static_cast<EntityStateTurn*>(object)->body;
    ClearFlag(body, kActorBodyFlagIsTurning);
    body->entity->usesSecondMixFlag = 1;
    ClearStepAssist(body);
}

// 0x824783B8
void entityStateTurn_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateTurn*>(object);
    self->runTime += entity->frameTime;
    int32_t found = 0;
    actorBody_StandUpright(body);
    if (actorState_UpdateInteractions(entity, self, pad, &self->interactions))
        return;
    if (self->noGravity)
    {
        if ((self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState)) ||
            actorState_ChangeOnPressOrCeilingHit(self, pad, &self->ceilingPressState))
            return;
    }
    else if (actorState_ChangeOnEnteringWater(self, &self->waterState))
    {
        return;
    }
    if (actorState_ChangeOnSliding(self, &self->slideState, 1) || actorState_ChangeOnRecentPress(self, pad, &self->pressState, 0, 1) ||
        actorState_ChangeOnBoltHeadPress(self, pad, &self->boltHeadState, &found) ||
        (!found && actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState)))
        return;
    if (self->fallState && actorBody_IsOverDrop(self->body, 1.0f))
    {
        self->nextState = self->fallState;
        return;
    }

    const float turn = actorBody_TurnWithStick(body, entity, pad, 0, &self->targetYaw);
    const PadSample& sample = Sample(pad);
    const bool pushed = sample.leftX * sample.leftX + sample.leftY * sample.leftY >= self->pushedStickAmount * self->pushedStickAmount;
    if (std::fabs(turn) < (pushed ? self->pushedMaxAngleOff : self->maxAngleOff) && self->movingAfterState && !StickIdle(pad, entity))
    {
        self->nextState = self->movingAfterState;
        return;
    }
    int32_t way = self->turnWay;
    if (way == 0)
        way = turn < 0.0f ? 1 : 2;
    else if (way == 1 && turn > 0.0f)
        way = 2;
    else if (way == 2 && turn < 0.0f)
        way = 1;
    if (way != self->turnWay)
    {
        if (self->turnWay && StickIdle(pad, entity))
        {
            self->nextState = self->afterState;
            return;
        }
        Entity_PlayAnimEntry(body->entity, way == 1 ? self->negativeTurnAnimation : self->positiveTurnAnimation);
        self->turnWay = way;
    }
    if (std::fabs(turn) < self->maxAngleOff)
        self->nextState = self->afterState;
}

// 0x824786C8
void entityStateTurn_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateTurn*>(object);
    StepFlip(self, &self->interactions);
}

// 0x82478058
const ObjectClass* EntityStateTurn_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateTurn_GetSize, entityStateTurn_Init, entityStateTurn_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateTurn_Step,
                                               entityStateTurn_LateStep};
    return &objectClass;
}
