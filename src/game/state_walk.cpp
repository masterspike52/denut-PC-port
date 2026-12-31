#include "game/state_walk.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <new>

#include "core/frame_timer.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"
#include "game/state_air.h"
#include "game/state_anim2.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/world_effects.h"

using namespace actor_state;

extern ParticleSpawnParams g_attachedFxSpawnParams; // avatar_callouts.cpp

namespace
{
constexpr int kWalkBands = 6;

struct EntityStateWalk : ActorState
{
    struct Band
    {
        const EntityAnimEntry* animation; // 0x00
        float slowAnimationSpeed;         // 0x04, the speed its animation plays at the band's slowest
        float fastAnimationSpeed;         // 0x08, and at its fastest
        float fastestSpeed;               // 0x0C, the band's fastest
    };
    int32_t stopState;            // 0x60, the state as it stops
    int32_t pushState;            // 0x64, the state at a wall
    int32_t fastStopState;        // 0x68, the state as it stops from fastStopSpeedSq on
    float fastStopSpeedSq;        // 0x6C, a speed squared
    int32_t turnRoundState;       // 0x70, the state to turn round with
    int32_t hasSteadyState;       // 0x74, set, it goes on to steadyState
    int32_t steadyState;          // 0x78, the state once it has kept its speed for a while
    int32_t steadyNeedsTarget;    // 0x7C, set, that takes a target or being out of the entity's targetShape
    float steadySpeedMargin;      // 0x80, how far off its speed may be
    float steadyTime;             // 0x84, how long it must keep it
    float steadyTargetDistanceSq; // 0x88, the distance squared the target must be off
    float steadyTimeLeft;         // 0x8C, how long is left
    int32_t tiltsWithGround;      // 0x90, set, it's tilted with the ground
    int32_t stopsAtAnySpeed;      // 0x94, set, it stops however fast it goes
    float leadSteps;              // 0x98, how far ahead of its body it's held
    float maxStickAmount;         // 0x9C, the most of its top speed the stick asks for
    float speedScaleBefore;       // 0xA0, the body's speedScale from before
    int16_t bandCount;      // 0xA4, how many of bands it has
    uint16_t bandIndex;     // 0xA6, the one it's in, 0xFFFF before the first
    Band bands[kWalkBands]; // 0xA8
    AssetId fastSound;            // 0x108, a sound, 0 for callout 224
    float fastSoundDelay;         // 0x10C, how long until it plays
    float minFastSoundDelay;      // 0x110, the least time between them
    float maxFastSoundDelay;      // 0x114, and the most
    uint8_t loopSoundPlaying;     // 0x118, set, its slot sound 4 plays
    uint8_t keepsAnimationSpeeds; // 0x119, set, its animations go by their own speeds
    uint8_t goesForward;          // 0x11A, set, it goes the way it faces past forwardStickAmount
    float forwardStickAmount;     // 0x11C
    uint32_t activeFlag;          // 0x120, a flag it sets
    StateButtons pressState;         // 0x124
    int32_t tightropeState;          // 0x12C, the tightrope's state
    int32_t slideState;              // 0x130, a state
    StateFlagButtons flagPressState; // 0x134
    StateButtons boltHeadState;      // 0x140
    int32_t fallState;               // 0x148, the state over a drop
    StateCallout waterState;         // 0x14C
    StateInteractions interactions;  // 0x158
    int32_t touchedState;            // 0x184, a state
    uint8_t unk188[8];
    Vec4 startRotation;      // 0x190, the way it faced as it started
    Vec4 lastTargetVelocity; // 0x1A0, the velocity it headed for a step before
    float startGroundHeight; // 0x1B0, how high the ground was as it started
    int32_t stepsOffGround;  // 0x1B4, how many steps it has been off the ground
};
struct EntityStateWalkParams : ActorStateParams
{
    struct Band
    {
        char animation[0x40];     // 0x00
        float fastAnimationSpeed; // 0x40
        float slowAnimationSpeed; // 0x44
        float fastestSpeed;       // 0x48
    };
    Band bands[kWalkBands];  // 0xA8
    AssetId loopSound;       // 0x270
    AssetId fastSound;       // 0x274
    float fastSoundDelay;    // 0x278
    float minFastSoundDelay; // 0x27C
    float maxFastSoundDelay; // 0x280
    char stopState[0x40];    // 0x284
    uint8_t unk2C4[0x44];
    char pushState[0x40];                  // 0x308
    char fastStopState[0x40];              // 0x348
    float fastStopSpeed;                   // 0x388
    char turnRoundState[0x40];             // 0x38C
    int32_t hasSteadyState;                // 0x3CC
    char steadyState[0x40];                // 0x3D0
    int32_t steadyNeedsTarget;             // 0x410
    float steadySpeedMargin;               // 0x414
    float steadyTime;                      // 0x418
    float steadyTargetDistance;            // 0x41C
    char activeFlag[0x40];                 // 0x420
    int32_t tiltsWithGround;               // 0x460
    int32_t stopsAtAnySpeed;               // 0x464
    float maxStickAmount;                  // 0x468
    float speedScale;                      // 0x46C, the body's
    float leadSteps;                       // 0x470
    int32_t goesForward;                   // 0x474
    float forwardStickAmount;              // 0x478
    int32_t keepsAnimationSpeeds;          // 0x47C
    float turnScale;                       // 0x480, how much its turn records are scaled
    char pressState[0x40];                 // 0x484
    uint32_t pressButtons;                 // 0x4C4
    char tightropeState[0x40];             // 0x4C8
    char slideState[0x40];                 // 0x508
    StateFlagButtonsParams flagPressState; // 0x548
    char boltHeadState[0x40];              // 0x5CC
    uint32_t boltHeadButtons;              // 0x60C
    char fallState[0x40];                  // 0x610
    StateCalloutParams waterState;         // 0x650
    StateInteractionsParams interactions;  // 0x6D4
    uint8_t unk7E0[4];
    char touchedState[0x40]; // 0x7E4
};
static_assert(sizeof(EntityStateWalkParams) == 0x824);
} // namespace

// 0x824786F0. The Xbox gives its own 448 bytes.
void entityStateWalk_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateWalk);
    sizes->paramsSize = sizeof(EntityStateWalkParams);
}

// 0x824797A8
void entityStateWalk_UpdateAnimSpeed(ActorState* state, ActorBody* body, float speed)
{
    const auto* const self = static_cast<const EntityStateWalk*>(state);
    float rate;
    if (!actorBody_GetAnimDurationForSpeed(body, speed, &rate))
    {
        const EntityStateWalk::Band& band = self->bands[self->bandIndex];
        const float slowest = self->bandIndex ? self->bands[self->bandIndex - 1].fastestSpeed : 0.0f;
        const float fastest = std::min(band.fastestSpeed, TopSpeed(body));
        rate = Math_Remap(speed, slowest, fastest, band.slowAnimationSpeed, band.fastAnimationSpeed);
        rate *= self->keepsAnimationSpeeds ? 1.0f : body->baseRunSpeed / TopSpeed(body);
    }
    Actor_SetAnimSlotDuration(body->entity, 0, rate);
}

// 0x82479A10. Whether it has kept to the speed it heads for long enough to go on to its next state.
bool entityStateWalk_HasKeptSteadySpeed(ActorState* state, ActorBody* body, float speed, float wanted)
{
    auto* const self = static_cast<EntityStateWalk*>(state);
    const Entity* const entity = body->entity;
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    if (!self->hasSteadyState)
        return false;
    if (self->steadyNeedsTarget && !target && (!entity->targetShape || LevelShape_ContainsPoint(&entity->position, entity->targetShape)))
        return false;
    if (Flag(body, kActorBodyFlagIsRetreating) || speed < wanted - self->steadySpeedMargin || speed > self->steadySpeedMargin + wanted)
        return false;
    self->steadyTimeLeft -= self->body->entity->frameTime;
    if (self->steadyTimeLeft >= 0.0f)
        return false;
    if (!target)
        return true;
    const Vec4 away = Minus(target->shape.base, entity->position);
    return Dot(away, away) >= self->steadyTargetDistanceSq;
}

// 0x824798C0. Plays the animation of the band its speed is in, at the speed it goes.
void entityStateWalk_UpdateSpeedBandAnim(ActorState* state, ActorBody* body, const Vec4* velocity, int32_t first)
{
    auto* const self = static_cast<EntityStateWalk*>(state);
    const float speed = LengthXZ(*velocity);
    const float wanted = LengthXZ(TargetVelocity(body));
    int band = 0;
    while (band < self->bandCount && (speed < 0.0f || speed >= self->bands[band].fastestSpeed))
        ++band;
    if (band >= self->bandCount)
        band = self->bandCount - 1;
    if (band != self->bandIndex)
    {
        if (!first)
            body->entity->keepsAnimTime = 1;
        Entity_PlayAnimEntry(body->entity, self->bands[band].animation);
        self->bandIndex = static_cast<uint16_t>(band);
        if (body->buddy)
            body->buddy->wantedWalkIndex = self->bandIndex;
    }
    entityStateWalk_UpdateAnimSpeed(self, body, speed);
    if (entityStateWalk_HasKeptSteadySpeed(self, body, speed, wanted))
        self->nextState = self->steadyState;
}

// 0x82478708
int32_t entityStateWalk_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateWalk*>(object);
    const auto* const own = static_cast<const EntityStateWalkParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const bool local = IsLocal(entity);
    int16_t count = 0;
    while (count < kWalkBands && own->bands[count].animation[0])
        ++count;
    self->bandCount = count;
    for (int i = 0; i < count; ++i)
    {
        const EntityStateWalkParams::Band& band = own->bands[i];
        self->bands[i] = {FindAnimation(body, band.animation), band.slowAnimationSpeed, band.fastAnimationSpeed, band.fastestSpeed};
    }
    self->bandIndex = 0xFFFF;
    self->stopState = StateByName(own->stopState);
    self->pushState = StateByName(own->pushState);
    self->fastStopState = StateByName(own->fastStopState);
    self->fastStopSpeedSq = own->fastStopSpeed * own->fastStopSpeed;
    self->turnRoundState = StateByName(own->turnRoundState);
    self->leadSteps = own->leadSteps;
    self->hasSteadyState = own->hasSteadyState;
    self->steadyState = StateByName(own->steadyState);
    self->steadyNeedsTarget = own->steadyNeedsTarget;
    self->steadySpeedMargin = own->steadySpeedMargin;
    self->steadyTime = own->steadyTime;
    self->steadyTimeLeft = own->steadyTime;
    self->steadyTargetDistanceSq = own->steadyTargetDistance * own->steadyTargetDistance;
    self->tiltsWithGround = own->tiltsWithGround;
    self->stopsAtAnySpeed = local && (own->stopsAtAnySpeed || self->fastStopState);
    self->maxStickAmount = own->maxStickAmount;
    self->goesForward = static_cast<uint8_t>(own->goesForward);
    self->forwardStickAmount = own->forwardStickAmount;
    self->keepsAnimationSpeeds = static_cast<uint8_t>(own->keepsAnimationSpeeds);
    self->activeFlag = FlagByName(own->activeFlag);
    PushTurnRecords(body);
    actorBody_ScaleTurnRecords(body, own->turnScale);
    self->speedScaleBefore = body->speedScale;
    body->speedScale = own->speedScale;
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->tightropeState = StateByName(own->tightropeState);
    self->slideState = StateByName(own->slideState);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->boltHeadState = {StateByName(own->boltHeadState), own->boltHeadButtons};
    self->fallState = StateByName(own->fallState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    self->touchedState = StateByName(own->touchedState);
    SetFlag(body, kActorBodyFlagIsWalking);
    if (own->loopSound)
    {
        avatar_PlaySlotSound(entity, 4, &own->loopSound, nullptr, nullptr, 0);
        self->loopSoundPlaying = 1;
    }
    self->fastSound = own->fastSound;
    self->fastSoundDelay = own->fastSoundDelay;
    self->minFastSoundDelay = own->minFastSoundDelay;
    self->maxFastSoundDelay = own->maxFastSoundDelay;
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    if (body->physicsKind == 1)
    {
        const float angles[3] = {0.0f, Facing(entity), 0.0f};
        self->startRotation = Quat_Normalize(Quat_FromEuler(angles));
        HoldRotation(body, self->startRotation);
        self->stepsOffGround = 0;
        ++entity->collisionInfo.sounds.holdCount;
        ++entity->collisionInfo.effects.holdCount;
    }
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    const Vec4 velocity = entity->velocity;
    entityStateWalk_UpdateSpeedBandAnim(self, body, &velocity, 1);
    PutStepAssist(body, true);
    self->startGroundHeight = Flag(body, kActorBodyFlagIsOnTheFloor) ? body->contacts[0].position.y : entity->position.y;
    return 1;
}

// 0x824791A0
void entityStateWalk_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateWalk*>(object);
    ActorBody* const body = self->body;
    PopTurnRecords(body);
    if (self->loopSoundPlaying)
        AudioEmitter_Release(&body->entity->soundSlots[4].handle, true, 0);
    ClearStepAssist(body);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (body->physicsKind == 1)
    {
        ReleaseRotation(body);
        RestoreCollisions(body);
    }
    ClearFlag(body, kActorBodyFlagIsWalking);
    body->speedScale = self->speedScaleBefore;
    body->ignoresRootMotion = 0;
}

// 0x82479B58
void entityStateWalk_UpdateNextState(ActorState* state, const WorldPad* pad, const Vec4* velocity)
{
    auto* const self = static_cast<EntityStateWalk*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    int32_t found = 0;
    if (actorState_ChangeOnTouchingVehicle(self, &self->touchedState) || actorState_UpdateInteractions(entity, self, pad, &self->interactions) ||
        actorState_ChangeOnEnteringWater(self, &self->waterState) || actorState_ChangeOnSliding(self, &self->slideState, 0) ||
        actorState_ChangeOnRecentPress(self, pad, &self->pressState, 0, 1) ||
        actorState_ChangeOnTouchingTightrope(self, &self->tightropeState, 0) ||
        actorState_ChangeOnBoltHeadPress(self, pad, &self->boltHeadState, &found) ||
        (!found && actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState)))
        return;
    if (!self->fallState)
        body->ignoresRootMotion = actorBody_IsOverDrop(body, 1.0f);
    else if (actorState_ChangeOverDrop(self, &self->fallState, pad, 1, 1.0f))
        return;

    const Vec4 wanted = TargetVelocity(body);
    if (self->turnRoundState && (wanted.x != 0.0f || wanted.z != 0.0f) && self->runTime > 0.5f &&
        Length3(*velocity) >= TopSpeed(body) * 0.3f)
    {
        float angles[3];
        Entity_GetWantedAngles(entity, angles);
        if (Dot(Vector3_MoveAlongYaw(Vec4{}, angles[1], 1.0f), Vec3_Normalize(*velocity)) < -0.5f)
        {
            actorBody_KeepFacing(body);
            self->nextState = self->turnRoundState;
            return;
        }
    }
    if (!self->stopState || !IsLocal(entity))
        return;
    const float speedSq = velocity->x * velocity->x + velocity->z * velocity->z;
    if (wanted.x * wanted.x + wanted.z * wanted.z != 0.0f || (speedSq > 0.25f && !self->stopsAtAnySpeed))
        return;
    const int32_t still = Flag(body, kActorBodyFlagForceWalkQueryStandState) ? actorState_GetStandState(body) : self->stopState;
    self->nextState = self->fastStopState && speedSq >= self->fastStopSpeedSq && self->runTime > 0.5f ? self->fastStopState : still;
}

// 0x824792D8
void entityStateWalk_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateWalk*>(object);
    if (body->physicsKind == 1)
        Actor_SetVelocity(body, &self->lastTargetVelocity, false);
    self->runTime += entity->frameTime;
    const Vec4 velocity = body->entity->velocity;
    actorBody_MoveByStick(body, pad, self->maxStickAmount, self->tiltsWithGround, 0, 1, 1, self->forwardStickAmount, self->goesForward);
    entityStateWalk_UpdateSpeedBandAnim(self, body, &velocity, 0);
    if (self->fastSoundDelay > 0.0f && LengthXZ(velocity) / TopSpeed(body) > 0.60000002f)
    {
        self->fastSoundDelay = CountDown(self->fastSoundDelay, entity->frameTime);
        if (self->fastSoundDelay == 0.0f)
        {
            self->fastSoundDelay = (self->maxFastSoundDelay - self->minFastSoundDelay) * Random() + self->minFastSoundDelay;
            if (self->fastSound)
                avatar_PlaySlotSound(entity, 1, &self->fastSound, nullptr, nullptr, 0);
            else
                Entity_RunCallouts(entity, 224, nullptr);
        }
    }
    entityStateWalk_UpdateNextState(self, pad, &velocity);
}

// 0x824794C0
void entityStateWalk_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateWalk*>(object);
    if (StepFlip(self, &self->interactions))
        return;
    if (self->pushState && actorState_IsRunningIntoWall(self, 0))
    {
        self->nextState = self->pushState;
        return;
    }
    if (body->physicsKind != 1)
        return;

    const Vec4 centre = HavokRigidBody_GetCurrentPosition(entity->rigidBody);
    const Vec4 wanted = TargetVelocity(body);
    self->lastTargetVelocity = wanted;
    const Vec4 ahead = Add(centre, Times(wanted, entity->frameTime));
    const Vec4 rotation = actorBody_GetRotationOnGround(body, &ahead);
    if (actorBody_IsNearFloor(body, 0.15000001f))
    {
        body->mover->goalRotation = rotation;
        body->mover->hasGoalRotation = 1;
        // It's only sent on once it faces within 80 degrees of the way it goes.
        if (Dot(Vec3_Normalize(wanted), Vec3_Normalize(entity->transform.r[2])) >= Math_PolynomialCos(1.3962634f))
            body->mover->goalPosition = Add(centre, Times(wanted, self->leadSteps * entity->frameTime));
        body->mover->hasGoalPosition = 1;
        self->stepsOffGround = 0;
        return;
    }
    if (body->mover)
        body->mover->hasGoalPosition = 0;
    if (self->stepsOffGround++ > 5 && self->stopState && IsLocal(entity))
        self->nextState = self->stopState;
}

// 0x821F38D0
const ObjectClass* EntityStateWalk_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateWalk_GetSize, entityStateWalk_Init, entityStateWalk_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateWalk_Step,
                                               entityStateWalk_LateStep};
    return &objectClass;
}

namespace
{
constexpr int32_t kActionMemoryClass = 41; // HK_MEMORY_CLASS_ACTION

struct EntityStateSpin : ActorState
{
    int32_t phase; // 0x60, 1 rising, 2 spinning in place, 3 still, 4 launched, 5 over
    uint8_t unk64[8];
    float spinTime;      // 0x6C, how long it spins
    float spinTimeLeft;  // 0x70, what's left of that
    float launchImpulse; // 0x74, the impulse it's launched with
    float riseImpulse;   // 0x78, and the one it rises with
    float unk7C;         // 0x7C
    float leadTime;      // 0x80, how far ahead it aims, in seconds
    uint8_t unk84[0xC];
    Vec4 spinPosition;      // 0x90, where it spins
    Vec4 launchVector;      // 0xA0, the way it's launched, then that impulse
    float spinAcceleration; // 0xB0, how fast its spin speeds up
    float unkB4;            // 0xB4
    float spinSpeed;        // 0xB8, how fast it spins
    float spinAngle;        // 0xBC, how far it has
    float aimTime;          // 0xC0, how long it aims
    float aimTimeLeft;      // 0xC4, what's left of that
    float aimYaw;           // 0xC8, the yaw it aims at
    int32_t riseSteps;        // 0xCC, how many steps it has risen
    float mass;               // 0xD0, the entity's mass
    int32_t stillSteps;       // 0xD4, how many steps it has been still
    AssetId launchSound;      // 0xD8, the sound of the launch
    AssetId spinSound;        // 0xDC, and of the spin
    int32_t spinSoundPlaying; // 0xE0, set while that plays
    int32_t usualDamageRow;   // 0xE4, the entity's row in the world's collision table
    int32_t launchDamageRow;  // 0xE8, the one while it's launched
};
struct EntityStateSpinParams : ActorStateParams
{
    struct Kind
    {
        float launchImpulse;    // 0x00
        float riseImpulse;      // 0x04
        float spinTime;         // 0x08
        float aimTime;          // 0x0C
        float leadTime;         // 0x10
        float spinAcceleration; // 0x14
        float unk18;
        char damageRow[0x40]; // 0x1C, the row's name
    };
    Kind kinds[5];       // 0xA8, by the body's sizeKind
    AssetId spinSound;   // 0x274
    AssetId launchSound; // 0x278
};
static_assert(sizeof(EntityStateSpinParams) == 0x27C);

const TargetBox* AimTarget(const Entity* entity)
{
    return entity->mind ? entity->mind->target : nullptr;
}
} // namespace

// 0x82470620. The Xbox gives its own 240 bytes.
void entityStateSpin_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateSpin);
    sizes->paramsSize = sizeof(EntityStateSpinParams);
}

// 0x82470638
int32_t entityStateSpin_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateSpin*>(object);
    const auto* const own = static_cast<const EntityStateSpinParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const int32_t row = actorBody_GetSizeIndex(body);
    if (body->physicsKind != 1)
        return 0;
    const EntityStateSpinParams::Kind& kind = own->kinds[row];
    self->mass = entity->mass;
    self->launchImpulse = kind.launchImpulse * entity->mass;
    self->riseImpulse = kind.riseImpulse * entity->mass;
    self->spinAcceleration = kind.spinAcceleration;
    self->unkB4 = kind.unk18;
    self->spinTime = kind.spinTime;
    self->aimTime = kind.aimTime;
    self->leadTime = kind.leadTime;
    self->unk7C = 0.0f;
    self->aimYaw = 0.0f;
    self->spinSound = own->spinSound;
    self->launchSound = own->launchSound;
    self->usualDamageRow = Entity_GetDamageRow(entity, nullptr, nullptr, nullptr);
    self->launchDamageRow = actorBody_FindDamageRowForSize(body, own->kinds[0].damageRow, own->kinds[1].damageRow, own->kinds[2].damageRow,
                                       own->kinds[3].damageRow, own->kinds[4].damageRow);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    self->phase = 0;
    return 1;
}

// 0x82470D08
void entityStateSpin_SetSwordTrailsActive(Entity* entity, int32_t active)
{
    GameWorld* const world = entity->world;
    if (!world->effectManager)
        return;
    auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
    for (const char* const name : {"swordTrail", "swordTrailElectric"})
    {
        EffectInstance* effect = LocatorList_FindInstanceByName(&model->effects, name);
        while (effect)
        {
            effect->SetParameter(active ? 7 : 13, 0);
            const Effect* const next = LocatorList_FindNextByName(&model->effects, name, effect->ownerEffect);
            effect = next ? next->instance : nullptr;
        }
    }
    if (active)
        ModelEffects_StartByName(world, model, "wrenchmagic1", 0.0f);
    else
        ModelEffects_StopByName(world, model, "wrenchmagic1");
}

// 0x82470E50. Launches it the way it aims.
void entityStateSpin_Launch(ActorState* state)
{
    auto* const self = static_cast<EntityStateSpin*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    LetGo(body);
    constexpr float kMostImpulse = 10000000.0f;
    self->launchVector = Times(Vec3_Normalize(self->launchVector), self->launchImpulse);
    if (Length3(self->launchVector) > kMostImpulse)
        self->launchVector = Times(Vec3_Normalize(self->launchVector), kMostImpulse);
    const Vec4 impulse = self->launchVector;
    hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
    const Vec4 torque = Times(Vec3_Normalize(Vec3_Cross(Vec4{0.0f, 1.0f, 0.0f, 0.0f}, self->launchVector)), self->launchImpulse);
    HavokRigidBody_ApplyTorque(entity->rigidBody, kXboxFrameTime, &torque);
    if (self->spinSoundPlaying)
    {
        AudioEmitter_Release(&entity->soundSlots[4].handle, true, 0);
        self->spinSoundPlaying = 0;
    }
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    Vector3_Store(params.position, entity->position);
    params.angles[0] = 0.0f;
    params.angles[1] = Facing(entity);
    params.angles[2] = 0.0f;
    params.flags = 5;
    Entity_RunCallouts(entity, 243, &params);
    if (entity->world->effectManager)
    {
        auto* const model = reinterpret_cast<ModelInstance*>(entity->model);
        if (EffectInstance* const effect = LocatorList_FindInstanceByName(&model->effects, "launchSparks"))
            effect->SetParameter(7, std::bit_cast<uint32_t>(2.0f));
    }
}

// 0x82470AE8
void entityStateSpin_SetPhase(ActorState* state, int32_t phase)
{
    auto* const self = static_cast<EntityStateSpin*>(state);
    if (self->phase == phase)
        return;
    self->phase = phase;
    ActorBody* const body = self->body->entity->body;
    Entity* const entity = body->entity;
    switch (phase)
    {
    case 1:
    {
        const Vec4 impulse{0.0f, self->riseImpulse, 0.0f, 0.0f};
        hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
        self->riseSteps = 0;
        Entity_RunCallouts(entity, 67, nullptr);
        break;
    }
    case 2:
    {
        self->aimTimeLeft = self->aimTime;
        self->spinTimeLeft = self->spinTime;
        self->spinPosition = entity->position;
        body->mover->goalPosition = entity->position;
        body->mover->hasGoalPosition = 1;
        entityStateSpin_SetSwordTrailsActive(entity, 1);
        void* const memory =
            hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(GravityModifierAction), kActionMemoryClass);
        auto* const action = new (memory) GravityModifierAction(entity->rigidBody, -1.0f);
        action->memSizeAndFlags = sizeof(GravityModifierAction);
        body->mover->action = action;
        body->mover->actionHoldCount = 1;
        break;
    }
    case 3:
        self->stillSteps = 0;
        entity->stopsActuator = 1;
        entity->holdsTarget = 0;
        entity->hasNewTarget = 0;
        body->mover->goalRotation = entity->rotation;
        body->mover->goalPosition = entity->position;
        body->mover->hasGoalRotation = 1;
        body->mover->hasGoalPosition = 1;
        break;
    case 4:
        entityStateSpin_Launch(self);
        ++body->attackingCount;
        entity->collisionInfo.effectRow = self->launchDamageRow;
        avatar_PlaySlotSound(entity, 1, &self->launchSound, nullptr, nullptr, 0);
        break;
    case 5:
        self->nextState = actorState_GetStandState(body);
        --body->attackingCount;
        entity->collisionInfo.effectRow = self->usualDamageRow;
        break;
    default:
        break;
    }
}

// 0x82470750
void entityStateSpin_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateSpin*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (body->physicsKind == 1)
    {
        entity->hasNewTarget = 0;
        entity->stopsActuator = 1;
        entity->holdsTarget = 0;
        LetGo(body);
    }
    if (self->spinSoundPlaying)
        AudioEmitter_Release(&entity->soundSlots[4].handle, true, 0);
    if (body->attackingCount)
        --body->attackingCount;
    entityStateSpin_SetSwordTrailsActive(entity, 0);
    ActorRigidMover* const mover = body->mover;
    if (mover->action)
    {
        if (mover->actionHoldCount)
            --mover->actionHoldCount;
        mover->deletesAction = 1;
    }
    entity->collisionInfo.effectRow = self->usualDamageRow;
}

// 0x82470840. Once launched it's over as it hits something, or passes or turns away from its target.
void entityStateSpin_Step(Object* object, ActorBody*, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateSpin*>(object);
    if (self->phase != 4)
        return;
    const TargetBox* const target = AimTarget(entity);
    if (entity->collisionInfo.contacts.count || !target)
    {
        entityStateSpin_SetPhase(self, 5);
        return;
    }
    const Vec4 way = Vec3_Normalize(Minus(target->shape.base, entity->position));
    if (Dot(way, Vec3_Normalize(self->launchVector)) < 0.0f || Dot(way, Vec3_Normalize(entity->velocity)) < 0.0f)
        entityStateSpin_SetPhase(self, 5);
}

// 0x82471390. Steps its times, and gives the way to where its target will be, or without one the way the stick points.
Vec4 entityStateSpin_StepAim(ActorState* state)
{
    auto* const self = static_cast<EntityStateSpin*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->spinTimeLeft != 0.0f)
        self->spinTimeLeft = CountDown(self->spinTimeLeft, entity->frameTime);
    if (self->aimTimeLeft != 0.0f)
        self->aimTimeLeft = CountDown(self->aimTimeLeft, entity->frameTime);
    actorBody_MoveByStick(body, entity->pad, 1.0f, 1, 0, 0, 0, 0.0f, 0);
    if (self->aimTimeLeft == 0.0f)
        return self->launchVector;
    const TargetBox* const target = AimTarget(entity);
    if (!target)
        return TargetVelocity(body);
    const Vec4 motion{target->velocity.x, 0.0f, target->velocity.z, target->velocity.w};
    Vec4 point = Add(target->shape.base, Times(motion, self->leadTime));
    point.y += target->shape.axis.y * 0.5f;
    return Minus(point, entity->position);
}

// 0x82471120. Holds it in place, spinning ever faster and turned to its target.
void entityStateSpin_HoldAndSpin(ActorState* state)
{
    auto* const self = static_cast<EntityStateSpin*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->spinSpeed += self->spinAcceleration * entity->frameTime;
    self->spinAngle += self->spinSpeed * entity->frameTime;
    float s;
    float c;
    Math_SinCos(self->spinAngle * 0.5f, &s, &c);
    const Vec4 spin{s, 0.0f, 0.0f, c};
    const TargetBox* const target = AimTarget(entity);
    if (self->aimTimeLeft != 0.0f && target)
        Vector3_ToYaw(&self->aimYaw, Minus(target->shape.base, entity->position));
    Math_SinCos(self->aimYaw * 0.5f, &s, &c);
    const Vec4 yaw{0.0f, s, 0.0f, c};
    ActorRigidMover* const mover = body->mover;
    mover->goalPosition = self->spinPosition;
    mover->hasGoalPosition = 1;
    mover->hasGoalRotation = 0;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
    entity->targetAngularPeriod = 0.0f;
    entity->hasNewTarget = 1;
    entity->movesToTarget = 0;
    entity->turnsToTarget = 1;
    entity->targetAngularDamping = 1.0f;
    entity->targetTorqueSmoothing = 0.69999999f;
    entity->targetRotation = Quat_Multiply(yaw, spin);
}

// 0x824709D0
void entityStateSpin_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateSpin*>(object);
    switch (self->phase)
    {
    case 0:
        entityStateSpin_SetPhase(self, 1);
        break;
    case 1:
        if (self->riseSteps++ >= 2 && HavokRigidBody_LinearVelocity(entity->rigidBody).y <= 0.0f)
            entityStateSpin_SetPhase(self, 2);
        break;
    case 2:
        if (!self->spinSoundPlaying)
        {
            avatar_PlaySlotSound(entity, 4, &self->spinSound, nullptr, nullptr, 0);
            self->spinSoundPlaying = 1;
        }
        self->launchVector = entityStateSpin_StepAim(self);
        if (self->spinTimeLeft > 0.0f)
            entityStateSpin_HoldAndSpin(self);
        else
            entityStateSpin_SetPhase(self, 3);
        break;
    case 3:
        if (++self->stillSteps >= 2)
            entityStateSpin_SetPhase(self, 4);
        break;
    default:
        break;
    }
}

// 0x82264C08
const ObjectClass* EntityStateSpin_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateSpin_GetSize, entityStateSpin_Init, entityStateSpin_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateSpin_Step,
                                               entityStateSpin_LateStep};
    return &objectClass;
}
