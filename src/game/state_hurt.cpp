#include "game/state_hurt.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/inline_array.h"
#include "game/actor_body_rigid.h"
#include "game/actor_mind.h"
#include "game/actor_net_states.h"
#include "game/actor_strategy.h"
#include "game/actuator.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/camera.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_misc.h"

using namespace actor_state;

extern ParticleSpawnParams g_attachedFxSpawnParams; // avatar_callouts.cpp

// Goes on from a knock-down: to its state after it, or once its health has run out to that one's, or out of the world.
void entityStateKnockDown_GoToAfterState(ActorState* state, Entity* entity, ActorBody* body); // 0x82469198
void entityStateKnockDown_SetPhase(ActorState* state, int32_t phase);                          // 0x82468E90

namespace
{
constexpr uint32_t kFaceButtons = 0xF000;
constexpr float kMaxDamped = 30.0f; // flt_821024E0

struct EntityStateDizzy : ActorState
{
    int32_t afterState;      // 0x60, the state after it, 0 for the drone's own
    int32_t unk64;           // 0x64
    float fastTimeLeft;      // 0x68, how long its animation yet plays fast for
    float fastTime;          // 0x6C, how long a press makes that
    float fastScale;         // 0x70, how many times as fast
    int32_t tiltsWithGround; // 0x74, set, it tilts with the ground
    float timeLeft;          // 0x7C, how long is left, from the body's dizzyTime
    Vec4 shiftBefore;        // 0x80, its entity's centerOfMassShift from before
    float unk90;             // 0x90, 0.3 of timeLeft
    int32_t restoresShift;   // 0x94, set, shiftBefore is put back
    int32_t unkA0;           // 0xA0
    LinkedWorldObject* effect; // 0xA4, an effect ended with it
    int32_t activeFlag;   // 0xA8, a flag it sets
    int32_t pullsDown;    // 0xAC, set, it's pulled down on the floor
    float downForce;      // 0xB0, how hard
    int32_t dampsMoving;  // 0xB4, set, its moving slows
    float moveDamping;    // 0xB8, how much
    int32_t dampsTurning; // 0xBC, set, its turning does
    float turnDamping;    // 0xC0, how much
};
struct EntityStateDizzyParams : ActorStateParams
{
    char afterState[0x40]; // 0xA8
    char unkE8[0x40];
    int32_t tiltsWithGround; // 0x128
    AssetId sound;           // 0x12C, a sound cue
    int32_t unk130;
    char buddyAnimation[0x40]; // 0x134, what its buddy plays
    float fastTime;            // 0x174
    float fastScale;           // 0x178
    char activeFlag[0x40];     // 0x17C
    int32_t dampsMoving;       // 0x1BC
    float moveDamping;         // 0x1C0
    int32_t dampsTurning;      // 0x1C4
    float turnDamping;         // 0x1C8
    int32_t pullsDown;         // 0x1CC
    float downForce;           // 0x1D0
};
static_assert(sizeof(EntityStateDizzyParams) == 0x1D4);

// Pushes the body against a velocity, held to 30, by its mass.
void Damp(void* havok, const Vec4& velocity, float scale, float time)
{
    Vec4 held = velocity;
    const float lengthSq = held.x * held.x + held.y * held.y + held.z * held.z;
    if (lengthSq > kMaxDamped * kMaxDamped)
    {
        const Vec4 way = Vec3_Normalize(held);
        held = Vec4{way.x * kMaxDamped, way.y * kMaxDamped, way.z * kMaxDamped, way.w * kMaxDamped};
    }
    const float by = -(scale * hkpRigidBody_getMass(HavokEntity_Motion(havok)));
    const Vec4 force{held.x * by, held.y * by, held.z * by, held.w * by};
    hkpEntity_Activate(havok);
    const Vec4 point = HavokEntity_Position(havok);
    HavokEntity_ApplyForceAt(havok, time, &force, &point);
}
} // namespace

// 0x823CC410
void banjoactorBody_HoldBuddy(ActorBody* body, uint8_t hidesForCarry, const char* name)
{
    BuddyCarryAnimSet* const held = body->buddy;
    if (!held)
        return;
    if (name)
    {
        std::strncpy(held->dizzyAnimation, name, sizeof(held->dizzyAnimation));
        held->dizzyAnimation[sizeof(held->dizzyAnimation) - 1] = 0;
    }
    if (!held->holdCount)
    {
        held->fadesAfterStart = 0;
        held->hidesForCarry = hidesForCarry;
    }
    ++held->holdCount;
}

// 0x823A2978
void actorState_ReturnToStand(ActorState* state, ActorBody* body)
{
    Entity* const entity = body->entity;
    const uint16_t kind = Entity_GetDroneActionKind(entity);
    if (kind == 6 || kind == 9 || kind == 11 || kind == 14)
    {
        int32_t changed;
        if (entity->droneKind)
            Entity_EnterDroneWaitState(entity, &changed);
        else
            Entity_EnterDroneActionState(entity, kind, &changed);
        if (changed)
            return;
    }
    body->hasRecoveredFromHit = 1;
    body->holdsRegeneration = 0;
    state->nextState = actorState_GetStandState(body);
}

// 0x82457738. The Xbox gives its own 208 bytes.
void entityStateDizzy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDizzy);
    sizes->paramsSize = sizeof(EntityStateDizzyParams);
}

// 0x824577C0
int32_t entityStateDizzy_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateDizzy*>(object);
    const auto* const own = static_cast<const EntityStateDizzyParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->timeLeft = body->dizzyTime;
    self->tiltsWithGround = own->tiltsWithGround;
    self->activeFlag = FlagByName(own->activeFlag);
    self->afterState = StateByName(own->afterState);
    self->unk64 = StateByName(own->unkE8);
    self->fastTime = own->fastTime;
    self->fastScale = own->fastScale;
    self->pullsDown = own->pullsDown;
    self->downForce = own->downForce;
    self->dampsMoving = own->dampsMoving;
    self->moveDamping = own->moveDamping;
    self->dampsTurning = own->dampsTurning;
    self->turnDamping = own->turnDamping;
    if (body->physicsKind == 1)
    {
        self->unk90 = self->timeLeft * 0.30000001f;
        if (entity->shiftsCenterOfMass)
        {
            self->shiftBefore = entity->centerOfMassShift;
        }
        else
        {
            self->restoresShift = 0;
            self->shiftBefore = Vec4{};
        }
    }
    self->unkA0 = own->unk130;
    body->leftStickByCamera = 1;
    ++body->stunnedCount;
    SetFlag(body, kActorBodyFlagIsDizzy);
    body->holdsRegeneration = 0;
    if (own->sound)
        avatar_PlaySlotSound(entity, 4, &own->sound, nullptr, nullptr, 0);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    banjoactorBody_HoldBuddy(body, 0, own->buddyAnimation);
    if (body->buddy)
        body->buddy->fadesAfterStart = 1;
    return 1;
}

// 0x824579C8
void entityStateDizzy_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateDizzy*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    ReleaseCarried(body);
    --body->stunnedCount;
    ClearFlag(body, kActorBodyFlagIsDizzy);
    if (self->effect)
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgEffectKill);
        self->effect->HandleMessage(&message);
        self->effect = nullptr;
    }
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (body->physicsKind == 1)
    {
        ClearCenterOfMassShift(entity);
        if (self->restoresShift)
            SetCenterOfMassShift(entity, self->shiftBefore);
    }
    AudioEmitter_Release(&entity->soundSlots[4].handle, true, 0);
}

// 0x82457AE8
void entityStateDizzy_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateDizzy*>(object);
    self->runTime += entity->frameTime;
    if (body->physicsKind != 1)
    {
        actorBody_StandUpright(body);
        if (self->tiltsWithGround)
            actorBody_TiltWithGround(body);
    }
    const float time = entity->frameTime;
    if (body->regeneratesHealth)
    {
        if (Sample(pad).pressed & kFaceButtons)
            self->fastTimeLeft = self->fastTime;
        const Animation* const animation = PrimaryAnimation(entity);
        float length = animation ? AnimClip_GetLength(&animation->clip) : 0.0f;
        if (self->fastTimeLeft > 0.0f)
        {
            body->regeneratesFaster = 1;
            length /= self->fastScale;
        }
        Actor_SetAnimSlotDuration(entity, 0, length);
        if (self->fastTimeLeft != 0.0f)
            self->fastTimeLeft = CountDown(self->fastTimeLeft, entity->frameTime);
        if (body->maxHealth != 0.0f && body->health / body->maxHealth != 1.0f)
            return;
    }
    else
    {
        if (self->body->entity->isHeld || Flag(body, kActorBodyFlagIsInContainer))
            return;
        if (self->timeLeft != 0.0f)
            self->timeLeft = CountDown(self->timeLeft, time);
        if (self->timeLeft != 0.0f)
            return;
    }
    if (!self->afterState)
    {
        actorState_ReturnToStand(self, body);
        return;
    }
    body->hasRecoveredFromHit = 1;
    body->holdsRegeneration = 0;
    self->nextState = self->afterState;
}

// 0x82457CC0
void entityStateDizzy_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateDizzy*>(object);
    if (body->physicsKind != 1)
        return;
    if (self->pullsDown)
    {
        ClearCenterOfMassShift(entity);
        if (!entity->isHeld && Flag(body, kActorBodyFlagIsOnTheFloor) && !entity->shiftsCenterOfMass)
            SetCenterOfMassShift(
                body->entity,
                Vec4{0.0f, -(entity->modelScale * entity->capsuleRadius * self->downForce * entity->scaleZ), 0.0f,
                     0.0f});
    }
    void* const havok = entity->rigidBody;
    if (self->dampsMoving)
    {
        const Vec4 at = HavokEntity_Position(havok);
        const Vec4 centre = HavokEntity_CenterOfMass(havok);
        const Vec4 turned = Vec3_Cross(HavokRigidBody_AngularVelocity(havok),
                                       Vec4{at.x - centre.x, at.y - centre.y, at.z - centre.z, 0.0f});
        const Vec4 moving = HavokRigidBody_LinearVelocity(havok);
        Damp(havok, Vec4{turned.x + moving.x, turned.y + moving.y, turned.z + moving.z, moving.w}, self->moveDamping,
             entity->frameTime);
    }
    if (self->dampsTurning)
        Damp(havok, HavokRigidBody_AngularVelocity(havok), self->turnDamping, entity->frameTime);
}

// 0x82457750
const ObjectClass* EntityStateDizzy_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDizzy_GetSize, entityStateDizzy_Init,
                                                entityStateDizzy_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateDizzy_Step,
                                               entityStateDizzy_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateFlipped : ActorState
{
    float pushImpulse;  // 0x60, how hard it's thrown off what flipped it
    float upImpulse;    // 0x64, and up
    float turnImpulse;  // 0x68, and how hard it's turned
    float minTime;      // 0x6C, how long before it can end
    float minTimeLeft;  // 0x70, how much of that is left
    int32_t needsThrow; // 0x74, set until it's thrown
    int32_t afterState; // 0x78, the state after it
};
struct EntityStateFlippedParams : ActorStateParams
{
    float lowMass;         // 0xA8, a mass and its pushImpulse, upImpulse and turnImpulse
    float lowMassPush;     // 0xAC
    float lowMassUp;       // 0xB0
    float lowMassTurn;     // 0xB4
    float highMass;        // 0xB8, another and its own
    float highMassPush;    // 0xBC
    float highMassUp;      // 0xC0
    float highMassTurn;    // 0xC4
    float minTime;         // 0xC8
    char afterState[0x40]; // 0xCC
};
static_assert(sizeof(EntityStateFlippedParams) == 0x10C);

constexpr int32_t kCalloutHit = 159; // avatarCalloutId_Incidental_Hit
constexpr uint32_t kContactUnmovable = 1;
constexpr uint32_t kRecordFromPhysics = 0x800000;
} // namespace

// 0x8245FCC0. The Xbox gives its own 124 bytes.
void entityStateFlipped_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFlipped);
    sizes->paramsSize = sizeof(EntityStateFlippedParams);
}

// 0x8245FD48
int32_t entityStateFlipped_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFlipped*>(object);
    const auto* const own = static_cast<const EntityStateFlippedParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->pushImpulse = Math_Remap(entity->mass, own->lowMass, own->highMass, own->lowMassPush, own->highMassPush);
    self->upImpulse = Math_Remap(entity->mass, own->lowMass, own->highMass, own->lowMassUp, own->highMassUp);
    self->turnImpulse = Math_Remap(entity->mass, own->lowMass, own->highMass, own->lowMassTurn, own->highMassTurn);
    self->minTime = own->minTime;
    self->minTimeLeft = own->minTime;
    self->needsThrow = 1;
    self->afterState = StateByName(own->afterState);
    SetFlag(body, kActorBodyFlagIsInKnockDown);
    if (body->physicsKind == 1)
        Entity_RunCallouts(entity, kCalloutHit, nullptr);
    return 1;
}

// 0x8245FE50
void entityStateFlipped_Destroy(Object* object)
{
    ClearFlag(static_cast<EntityStateFlipped*>(object)->body, kActorBodyFlagIsInKnockDown);
}

// 0x8245FE68
void entityStateFlipped_Step(Object* object, ActorBody*, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateFlipped*>(object);
    self->minTimeLeft -= entity->frameTime;
    if (self->minTimeLeft >= 0.0f)
        return;
    const InlineArray& contacts = entity->collisionInfo.records;
    for (const auto* contact = InlineArray_Begin<CollisionContactRecord>(contacts);
         contact != InlineArray_End<CollisionContactRecord>(contacts); ++contact)
    {
        if ((contact->flags & kContactUnmovable) && (contact->flags & kRecordFromPhysics))
        {
            self->nextState = self->afterState;
            return;
        }
    }
}

// 0x8245FEF0
void entityStateFlipped_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateFlipped*>(object);
    void* const havok = entity->rigidBody;
    hkpEntity_Activate(havok);
    const auto* const actuator = static_cast<const Actuator*>(entity->actuator);
    if (!self->needsThrow || (actuator && actuator->isActive) || !body->flipper)
        return;
    self->needsThrow = 0;
    const Vec4& from = body->flipper->position;
    const Vec4 way = Vec3_Normalize(Vec4{entity->position.x - from.x, 0.0f, entity->position.z - from.z, 0.0f});
    const Vec4 up{0.0f, self->upImpulse, 0.0f, 0.0f};
    hkpRigidBody_applyLinearImpulse(havok, &up);
    const Vec4 push{way.x * self->pushImpulse, way.y * self->pushImpulse, way.z * self->pushImpulse, way.w * self->pushImpulse};
    hkpRigidBody_applyLinearImpulse(havok, &push);
    const Vec4 axis = Vec3_Normalize(Vec3_Cross(push, Vec4{0.0f, -1.0f, 0.0f, 0.0f}));
    const Vec4 turn{axis.x * self->turnImpulse, axis.y * self->turnImpulse, axis.z * self->turnImpulse, axis.w * self->turnImpulse};
    HavokRigidBody_ApplyAngularImpulse(havok, &turn);
}

// 0x8245FCD8
const ObjectClass* EntityStateFlipped_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFlipped_GetSize, entityStateFlipped_Init,
                                                entityStateFlipped_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateFlipped_Step,
                                               entityStateFlipped_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateFlyback : ActorState
{
    int32_t afterState;       // 0x60, the state after it
    int32_t deadState;        // 0x64, and the one once its health has run out
    Vec4 flyDirection;        // 0x70, the way it flies
    float pushScale2;         // 0x80, how hard with the body's recentHitCount at 2
    float pushScale3;         // 0x84, at 3
    float pushScale4;         // 0x88, at 4
    float otherPushScale;     // 0x8C, and at anything else but 1
    float pushImpulse;        // 0x90, how hard it's thrown that way
    float upImpulse;          // 0x94, and up
    float turnImpulse;        // 0x98, and how hard it's turned
    float timeLeft;           // 0x9C, how long it lasts, 0 for ever
    int32_t isThrown;         // 0xA4, set once it's thrown
    int32_t stepsBeforeThrow; // 0xA8, the steps before that
    float fallingTimeLeft;    // 0xAC, how long it still lasts once it comes down
    float calloutDelay;       // 0xB8, how long before its callout
};
struct EntityStateFlybackParams : ActorStateParams
{
    char afterState[0x40]; // 0xA8
    char deadState[0x40];  // 0xE8
    float lowMass;         // 0x128, a mass and its pushImpulse, upImpulse and turnImpulse
    float lowMassPush;     // 0x12C
    float lowMassUp;       // 0x130
    float lowMassTurn;     // 0x134
    float highMass;        // 0x138, another and its own
    float highMassPush;    // 0x13C
    float highMassUp;      // 0x140
    float highMassTurn;    // 0x144
    float pushScale2;      // 0x148
    float pushScale3;      // 0x14C
    float pushScale4;      // 0x150
    float otherPushScale;  // 0x154
    float duration;        // 0x158
    float fallingTime;     // 0x15C
};
static_assert(sizeof(EntityStateFlybackParams) == 0x160);

constexpr float kNearZero = 0.001f; // flt_820FEFEC

bool NearZero(const Vec4& v)
{
    return std::fabs(v.x) <= kNearZero && std::fabs(v.y) <= kNearZero && std::fabs(v.z) <= kNearZero;
}

Effect* FlyBackTrail(const Entity* entity)
{
    if (!entity->model || !entity->world->effectManager)
        return nullptr;
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    return LocatorList_FindByName(&model->effects, "flyBackTrail");
}
} // namespace

// 0x82460E38. The Xbox gives its own 192 bytes.
void entityStateFlyback_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFlyback);
    sizes->paramsSize = sizeof(EntityStateFlybackParams);
}

// 0x82460EC0
int32_t entityStateFlyback_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFlyback*>(object);
    const auto* const own = static_cast<const EntityStateFlybackParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->afterState = StateByName(own->afterState);
    self->deadState = StateByName(own->deadState);
    self->pushScale2 = own->pushScale2;
    self->pushScale3 = own->pushScale3;
    self->pushScale4 = own->pushScale4;
    self->otherPushScale = own->otherPushScale;
    self->pushImpulse = Math_Remap(entity->mass, own->lowMass, own->highMass, own->lowMassPush, own->highMassPush);
    self->upImpulse = Math_Remap(entity->mass, own->lowMass, own->highMass, own->lowMassUp, own->highMassUp);
    self->turnImpulse = Math_Remap(entity->mass, own->lowMass, own->highMass, own->lowMassTurn, own->highMassTurn);
    self->isThrown = 0;
    self->timeLeft = own->duration;
    self->fallingTimeLeft = own->fallingTime;
    body->leftStickByCamera = 1;
    ++body->stunnedCount;
    ++body->noInputCount;
    SetFlag(body, kActorBodyFlagIsInKnockDown);

    // What hit it may be gone by now, and then it flies back from where it faces.
    // The Xbox reads through the null pointer.
    const Entity* const attacker = body->attacker;
    Vec4 way{-entity->transform.r[2].x, 0.0f, -entity->transform.r[2].z, 0.0f};
    if (attacker)
    {
        way = Vec4{entity->position.x - attacker->position.x, 0.0f, entity->position.z - attacker->position.z, 0.0f};
        if (NearZero(way))
            way = Vec3_Normalize(entity->transform.r[2]);
        const Vec4 heading = Vec3_Normalize(attacker->velocity);
        if (heading.x * way.x + heading.y * way.y + heading.z * way.z < 0.0f)
            way = Vec4{-way.x, -way.y, -way.z, -way.w};
    }
    if (!NearZero(body->hitPush))
    {
        const float strength = Length3(body->hitPush);
        const Vec4 direction = Vec3_Normalize(way);
        way = Vec4{direction.x * strength, direction.y * strength, direction.z * strength, direction.w * strength};
    }
    self->flyDirection = way;

    body->wantsDamageEffects = 1;
    if (const Effect* const trail = FlyBackTrail(entity))
        trail->instance->SetParameter(5, 0);
    ++body->mover->playsImpactCallout;
    self->calloutDelay = 0.2f;
    return 1;
}

// 0x82461278
void entityStateFlyback_Destroy(Object* object)
{
    ActorBody* const body = static_cast<EntityStateFlyback*>(object)->body;
    --body->noInputCount;
    --body->stunnedCount;
    ClearFlag(body, kActorBodyFlagIsInKnockDown);
    body->wantsDamageEffects = 0;
    if (Effect* const trail = FlyBackTrail(body->entity))
        trail->isActive = 0;
    --body->mover->playsImpactCallout;
}

// 0x82461328
void entityStateFlyback_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateFlyback*>(object);
    self->runTime += entity->frameTime;
    if (entity->velocity.y <= 0.0f && self->fallingTimeLeft != 0.0f)
    {
        self->fallingTimeLeft = CountDown(self->fallingTimeLeft, entity->frameTime);
        if (self->fallingTimeLeft == 0.0f)
            actorState_ChangeToDyingOrNext(self, body, self->afterState, self->deadState);
    }
    if (entity->entityKind == 1 && self->calloutDelay != 0.0f)
    {
        self->calloutDelay = CountDown(self->calloutDelay, entity->frameTime);
        if (self->calloutDelay == 0.0f)
            Entity_RunCallouts(entity, kCalloutHit, nullptr);
    }
    if (self->timeLeft != 0.0f)
    {
        self->timeLeft = CountDown(self->timeLeft, entity->frameTime);
        if (self->timeLeft == 0.0f)
            actorState_ChangeToDyingOrNext(self, body, self->afterState, self->deadState);
    }
}

// 0x82461448
void entityStateFlyback_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateFlyback*>(object);
    if (self->isThrown || ++self->stepsBeforeThrow < 2)
        return;
    if (ActorRigidMover* const mover = body->mover)
    {
        mover->hasGoalRotation = 0;
        if (mover->rotationDashpot)
            actorBody_ReleaseStabiliserAngularDashpot(body, body->entity->world);
        mover->hasGoalPosition = 0;
        if (mover->positionSpring)
            actorBody_ReleaseStabiliserMouseSpring(body, body->entity->world);
    }
    float scale = self->otherPushScale;
    switch (body->recentHitCount)
    {
    case 1:
        scale = 1.0f;
        break;
    case 2:
        scale = self->pushScale2;
        break;
    case 3:
        scale = self->pushScale3;
        break;
    case 4:
        scale = self->pushScale4;
        break;
    }
    void* const havok = entity->rigidBody;
    const float strength = self->pushImpulse * scale;
    const Vec4 way = Vec3_Normalize(self->flyDirection);
    const Vec4 push{way.x * strength, way.y * strength, way.z * strength, way.w * strength};
    Vec4 axis;
    Entity_GetUpAxis(entity, &axis);
    axis = Vec3_Normalize(axis);
    hkpRigidBody_applyLinearImpulse(havok, &push);
    const Vec4 up{0.0f, self->upImpulse, 0.0f, 0.0f};
    hkpRigidBody_applyLinearImpulse(havok, &up);
    const Vec4 turn{axis.x * self->turnImpulse, axis.y * self->turnImpulse, axis.z * self->turnImpulse, axis.w * self->turnImpulse};
    HavokRigidBody_ApplyAngularImpulse(havok, &turn);
    self->isThrown = 1;
}

// 0x82461650
void entityStateFlyback_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgActorStateCreateNetSyncData)
        static_cast<WorldMessageStateNetSync*>(message)->syncData = BanjoactorNetObjVDTStateLastHitBy_Create();
    else
        actorState_HandleMessage(object, message);
}

// 0x82460E50
const ObjectClass* EntityStateFlyback_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFlyback_GetSize, entityStateFlyback_Init,
                                                entityStateFlyback_Destroy, entityStateFlyback_HandleMessage, nullptr},
                                               entityStateFlyback_Step,
                                               entityStateFlyback_LateStep};
    return &objectClass;
}

namespace
{
// How the stick is shaken to break out of the ice.
struct FrozenShake
{
    float lastStick[2];   // 0x00, where the stick was
    float shakeAmount;    // 0x08, 1 once it's shaken hard enough
    float breakOutAmount; // 0x0C, 20 likewise, which breaks it out
    float switchDelay;    // 0x10, how long before shakeWay changes
    int32_t shakeWay;     // 0x14, 1 or 2
};
struct EntityStateFrozen : ActorState
{
    int32_t afterState;          // 0x60, the state after it, 0 for its class's own
    StateCallout waterState;     // 0x64
    int32_t waterTopState;       // 0x70, the state at the water's top
    StateOnFloor onFloorState; // 0x74
    float thawSpeed;             // 0x80, the body's
    AssetId breakCue;            // 0x84, a cue as it breaks; nothing sets it or freezeCue
    AssetId freezeCue;           // 0x88, and as it freezes
    int32_t breakCuePlayed;      // 0x8C, set once breakCue has played
    float riseAcceleration;      // 0x90, how fast it's to rise in the water
    float startSticks[4];        // 0x94, the sticks as it froze
    FrozenShake shake;           // 0xA4
    float gravityScaleBefore;    // 0xBC, the body's gravityScale and medium from before
    int32_t mediumBefore;        // 0xC0
};
struct EntityStateFrozenParams : ActorStateParams
{
    char afterState[0x40]; // 0xA8
    uint8_t unkE8[0x40];
    float thawSpeed; // 0x128
    uint8_t unk12C[0xC];
    float riseAcceleration;         // 0x138
    float waterGravityScale;        // 0x13C
    StateCalloutParams waterState;  // 0x140
    char onFloorState[0x40];       // 0x1C4
    int32_t onFloorIgnoresMovable; // 0x204
    int32_t onFloorIgnoresTarget;  // 0x208
    char waterTopState[0x40];       // 0x20C
};
static_assert(sizeof(EntityStateFrozenParams) == 0x24C);

struct FrozenHitByFireMessage : WorldMessage
{
    float thawTime; // 0x04, how much sooner it thaws
};

constexpr float kShakenOut = 20.0f;

bool InAir(const ActorBody* body)
{
    return body->bodyMode >= 3 && body->bodyMode <= 4;
}
} // namespace

// 0x8236D9B8
void FrozenShake_Step(FrozenShake* shake, const float* stick, float time)
{
    const float x = shake->lastStick[0] - stick[0];
    const float y = shake->lastStick[1] - stick[1];
    shake->lastStick[0] = stick[0];
    shake->lastStick[1] = stick[1];
    if (std::sqrt(x * x + y * y) <= 0.30000001f)
    {
        if (shake->shakeAmount != 0.0f)
            shake->shakeAmount = CountDown(shake->shakeAmount, 0.1f);
        if (shake->breakOutAmount != 0.0f)
            shake->breakOutAmount = CountDown(shake->breakOutAmount, 0.1f);
    }
    else
    {
        if (shake->shakeAmount < 1.0f)
            shake->shakeAmount = std::min(shake->shakeAmount + 0.5f, 1.0f);
        if (shake->breakOutAmount < kShakenOut)
            shake->breakOutAmount = std::min(shake->breakOutAmount + 0.5f, kShakenOut);
    }
    if ((shake->shakeWay == 1 && shake->shakeAmount == 1.0f) || (shake->shakeWay == 2 && shake->shakeAmount == 0.0f))
    {
        shake->switchDelay = CountDown(shake->switchDelay, time);
        if (shake->switchDelay == 0.0f)
            shake->shakeWay = shake->shakeWay == 2 ? 1 : 2;
    }
    else
    {
        shake->switchDelay = 0.067000002f;
    }
}

// 0x82461A60. The Xbox gives its own 196 bytes.
void entityStateFrozen_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFrozen);
    sizes->paramsSize = sizeof(EntityStateFrozenParams);
}

// 0x82461AE8
int32_t entityStateFrozen_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFrozen*>(object);
    const auto* const own = static_cast<const EntityStateFrozenParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const WorldPad* const pad = entity->pad;
    self->thawSpeed = own->thawSpeed;
    self->riseAcceleration = own->riseAcceleration;
    self->afterState = StateByName(own->afterState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->waterTopState = StateByName(own->waterTopState);
    self->onFloorState.state = StateByName(own->onFloorState);
    self->onFloorState.ignoresMovable = own->onFloorIgnoresMovable;
    self->onFloorState.ignoresTarget = own->onFloorIgnoresTarget;
    body->thawSpeed = self->thawSpeed;
    const PadSample& sample = Sample(pad);
    self->startSticks[0] = sample.leftX;
    self->startSticks[1] = sample.leftY;
    self->startSticks[2] = sample.rightX;
    self->startSticks[3] = sample.rightY;
    self->shake = FrozenShake{{0.0f, 0.0f}, 0.0f, 0.0f, 0.0f, 1};
    body->leftStickByCamera = 1;
    ++body->stunnedCount;
    PutStepAssist(body);
    SetFlag(body, kActorBodyFlagIsFrozen);
    if (self->freezeCue)
        World_PlayCue(entity->world, &self->freezeCue, &entity->position, nullptr, 1.0f);
    if (body->physicsKind == 0 && InAir(body))
    {
        self->gravityScaleBefore = body->gravityScale;
        body->gravityScale = own->waterGravityScale;
        self->mediumBefore = body->medium;
        body->medium = 1;
    }
    return 1;
}

// 0x82461D38
void entityStateFrozen_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateFrozen*>(object);
    ActorBody* const body = self->body;
    body->thawSpeed = 1.0f;
    --body->stunnedCount;
    ClearStepAssist(body);
    ClearFlag(body, kActorBodyFlagIsFrozen);
    if (body->physicsKind == 0 && InAir(body))
    {
        body->gravityScale = self->gravityScaleBefore;
        body->medium = self->mediumBefore;
    }
    if (body->buddyRestartsAfterThaw)
        actorBody_RestartBuddy(body);
}

// 0x82461DC8
void entityStateFrozen_Step(Object* object, ActorBody* body, Entity* entity, GameWorld* world, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateFrozen*>(object);
    self->runTime += entity->frameTime;
    const float left = body->frozenTimeLeft;
    actorBody_StandUpright(body);
    if (InAir(body))
    {
        if (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState))
            return;
        if (body->bodyMode == 4 && actorState_ChangeAtWaterTop(self, &self->waterTopState))
            return;
    }
    else if (actorState_ChangeAtWaterTop(self, &self->waterTopState) || actorState_ChangeOnEnteringWater(self, &self->waterState))
    {
        return;
    }
    body->thawSpeed = self->thawSpeed;
    if (body->freezePhase == 3 && !self->breakCuePlayed)
    {
        self->breakCuePlayed = 1;
        if (self->breakCue)
            World_PlayCue(world, &self->breakCue, &entity->position, nullptr, 1.0f);
    }
    if (left <= 0.0f)
        self->nextState = self->afterState ? self->afterState : actorState_GetStandState(body);
    FrozenShake_Step(&self->shake, &Sample(pad).leftX, body->entity->frameTime);
    if (self->shake.breakOutAmount == kShakenOut)
        body->frozenTimeLeft = 0.0f;
}

// 0x82461F98
void entityStateFrozen_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    const auto* const self = static_cast<EntityStateFrozen*>(object);
    if (body->physicsKind != 1 || !entity->isProbeInWater || entity->isPartlySubmerged)
        return;
    void* const havok = entity->rigidBody;
    const Vec4 force{0.0f, self->riseAcceleration * hkpRigidBody_getMass(HavokEntity_Motion(havok)), 0.0f, 0.0f};
    HavokRigidBody_ApplyForce(havok, entity->frameTime, &force);
}

// 0x82462030
void entityStateFrozen_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kMsgBanjoAvatarHitByFire)
        static_cast<EntityStateFrozen*>(object)->body->frozenTimeLeft -=
            static_cast<const FrozenHitByFireMessage*>(message)->thawTime;
    actorState_HandleMessage(object, message);
}

// 0x82461A78
const ObjectClass* EntityStateFrozen_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFrozen_GetSize, entityStateFrozen_Init,
                                                entityStateFrozen_Destroy, entityStateFrozen_HandleMessage, nullptr},
                                               entityStateFrozen_Step,
                                               entityStateFrozen_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateGetUp : ActorState
{
    float steerTime;         // 0x60, when in its animation it can be steered again
    float offFloorTime;      // 0x64, and when it's off the floor
    int32_t isLocked;        // 0x68, set until steerTime
    int32_t holdsCounters;   // 0x6C, set, the counters are held up
    int32_t activeFlag;      // 0x70, a flag it sets
    StateCallout waterState; // 0x74
    int32_t slideState;      // 0x80, the state the stick changes to
    int32_t fallState;       // 0x84, and the one for a drop
};
struct EntityStateGetUpParams : ActorStateParams
{
    float steerTime;               // 0xA8
    float offFloorTime;            // 0xAC
    int32_t holdsCounters;         // 0xB0
    char activeFlag[0x40];         // 0xB4
    StateCalloutParams waterState; // 0xF4
    char slideState[0x40];         // 0x178
    char fallState[0x40];          // 0x1B8
};
static_assert(sizeof(EntityStateGetUpParams) == 0x1F8);
} // namespace

// 0x82462058. The Xbox gives its own 136 bytes.
void entityStateGetUp_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateGetUp);
    sizes->paramsSize = sizeof(EntityStateGetUpParams);
}

// 0x824620E0
int32_t entityStateGetUp_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateGetUp*>(object);
    const auto* const own = static_cast<const EntityStateGetUpParams*>(params);
    ActorBody* const body = self->body;
    self->steerTime = own->steerTime;
    self->offFloorTime = own->offFloorTime;
    self->holdsCounters = own->holdsCounters;
    self->activeFlag = FlagByName(own->activeFlag);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->slideState = StateByName(own->slideState);
    self->fallState = StateByName(own->fallState);
    ++body->noInputCount;
    if (body->entity->targetBox)
        ++body->entity->targetBox->untargetableCount;
    body->leftStickByCamera = 1;
    ++body->unk6F;
    SetFlag(body, kActorBodyFlagIsLyingOnTheFloor);
    SetFlag(body, kActorBodyFlagIsGettingUp);
    self->isLocked = 1;
    PutStepAssist(body, true);
    if (self->holdsCounters)
        HoldCounters(body);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    return 1;
}

// 0x824622C8
void entityStateGetUp_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateGetUp*>(object);
    ActorBody* const body = self->body;
    if (self->isLocked)
    {
        --body->noInputCount;
        self->isLocked = 0;
    }
    if (body->entity->targetBox)
        --body->entity->targetBox->untargetableCount;
    --body->unk6F;
    ClearFlag(body, kActorBodyFlagIsLyingOnTheFloor);
    ClearFlag(body, kActorBodyFlagIsGettingUp);
    ClearStepAssist(body);
    if (self->holdsCounters)
        --body->counterHoldCount;
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
}

// 0x82462398
void entityStateGetUp_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateGetUp*>(object);
    self->runTime += entity->frameTime;
    if (actorState_ChangeOnEnteringWater(self, &self->waterState) || actorState_ChangeOnSliding(self, &self->slideState, 0))
        return;
    if (self->fallState && actorBody_IsOverDrop(self->body, 1.0f))
    {
        self->nextState = self->fallState;
        return;
    }
    actorBody_StandUpright(body);
    if (PrimaryCrossed(entity, self->offFloorTime))
        ClearFlag(body, kActorBodyFlagIsLyingOnTheFloor);
    const PadSample& sample = Sample(entity->pad);
    const bool moved = sample.leftX * sample.leftX + sample.leftY * sample.leftY >= kStickIdleSq ||
                       sample.rightX * sample.rightX + sample.rightY * sample.rightY >= kStickIdleSq;
    if (PrimaryCrossed(entity, self->steerTime) && self->isLocked)
    {
        --body->noInputCount;
        self->isLocked = 0;
    }
    const Animation* const animation = PrimaryAnimation(entity);
    if (!animation || Animation_IsFinished(animation) || (moved && !self->isLocked))
        actorState_ReturnToStand(self, body);
}

// 0x82462070
const ObjectClass* EntityStateGetUp_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateGetUp_GetSize, entityStateGetUp_Init,
                                                entityStateGetUp_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateGetUp_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
struct EntityStateHit : ActorState
{
    int32_t afterState;          // 0x60, the state after it
    int32_t deadState;           // 0x64, and the one once its health has run out
    StateCallout waterState;     // 0x68
    int32_t wasPushed;           // 0x74, set once its body has been pushed
    float pushScale;             // 0x78, how hard
    int32_t locksTargetCylinder; // 0x7C, set, it locks the target cylinder
    float stickEndTime;          // 0x80, when in its animation the local player's stick ends it
};
struct EntityStateHitParams : ActorStateParams
{
    char afterState[0x40];         // 0xA8
    char deadState[0x40];          // 0xE8
    int32_t locksTargetCylinder;   // 0x128
    float stickEndTime;            // 0x12C
    float pushScale;               // 0x130
    StateCalloutParams waterState; // 0x134
};
static_assert(sizeof(EntityStateHitParams) == 0x1B8);

constexpr int32_t kCalloutBreakOff = 250; // avatarCalloutId_Vehicle_ComponentBreakOff
} // namespace

// 0x82462780. The Xbox gives its own 176 bytes.
void entityStateHit_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateHit);
    sizes->paramsSize = sizeof(EntityStateHitParams);
}

// 0x82462808
int32_t entityStateHit_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateHit*>(object);
    const auto* const own = static_cast<const EntityStateHitParams*>(params);
    ActorBody* const body = self->body;
    self->afterState = StateByName(own->afterState);
    self->deadState = StateByName(own->deadState);
    self->locksTargetCylinder = own->locksTargetCylinder;
    self->stickEndTime = own->stickEndTime;
    self->pushScale = own->pushScale;
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->wasPushed = body->physicsKind != 1;
    ++body->stunnedCount;
    ++body->noInputCount;
    body->leftStickByCamera = 1;
    PutStepAssist(body);
    SetFlag(body, kActorBodyFlagIsBeingHit);
    if (self->locksTargetCylinder)
        SetFlag(body, kActorBodyFlagLockTargetCylinder);
    return 1;
}

// 0x82462970
void entityStateHit_Destroy(Object* object)
{
    const auto* const self = static_cast<EntityStateHit*>(object);
    ActorBody* const body = self->body;
    --body->noInputCount;
    --body->stunnedCount;
    ClearStepAssist(body);
    ClearFlag(body, kActorBodyFlagIsBeingHit);
    if (body->physicsKind == 1 && body->mover)
    {
        body->mover->hasGoalRotation = 0;
        body->mover->hasGoalPosition = 0;
    }
    if (self->locksTargetCylinder)
        ClearFlag(body, kActorBodyFlagLockTargetCylinder);
}

// 0x82462A08
void entityStateHit_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateHit*>(object);
    self->runTime += entity->frameTime;
    actorBody_StandUpright(body);
    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    const bool steered = Entity_IsLocalHumanPlayer(entity) && !StickIdle(entity->pad, entity) &&
                         Actor_GetPrimaryAnimTime(entity) >= self->stickEndTime;
    if (steered || Avatar_IsBaseAnimFinished(entity))
        actorState_ChangeToDyingOrNext(self, body, self->afterState, self->deadState);
}

// 0x82462AF8
void entityStateHit_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateHit*>(object);
    if (body->physicsKind != 1 || self->wasPushed)
        return;
    self->wasPushed = 1;
    Entity_RunCallouts(entity, kCalloutBreakOff, nullptr);
    const Vec4& hit = body->hitPush;
    const Vec4 impulse{hit.x * self->pushScale, hit.y * self->pushScale, hit.z * self->pushScale, hit.w * self->pushScale};
    hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
}

// 0x82462798
const ObjectClass* EntityStateHit_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateHit_GetSize, entityStateHit_Init, entityStateHit_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateHit_Step,
                                               entityStateHit_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateHitFreeze : ActorState
{
    int32_t afterState;      // 0x60, the state after it
    int32_t unk64;           // 0x64
    float duration;          // 0x6C, how long it lasts
    float timeLeft;          // 0x70, how long is left
    Vec4 awayFromAttacker;   // 0x80, the way to it from its attacker
    int32_t followsAttacker; // 0xA8, set, it's held attackerOffset from its attacker
    Vec4 attackerOffset;     // 0xB0
    float scaleBefore;       // 0xC0, its entity's scale
    float shrinkScale;       // 0xC4, how much smaller it gets
    float shrinkTime;        // 0xC8, how long that takes, and back
    float shrinkTimeLeft;    // 0xCC, how much of it is left
    int32_t isShrinking;     // 0xD0, set while it shrinks
    Entity* attacker;        // 0xD4, its attacker
    const EntityAnimEntry* animation; // 0xD8, the animation it plays
    int32_t facesCamera; // 0xDC, set, it faces the camera
};
struct EntityStateHitFreezeParams : ActorStateParams
{
    char afterState[0x40]; // 0xA8
    char unkE8[0x40];
    struct
    {
        float shrinkScale;    // 0x00, the state's
        float shrinkDuration; // 0x04, twice shrinkTime
        float duration;       // 0x08, the state's
    } kinds[5];          // 0x128, by the body's sizeKind
    int32_t facesCamera; // 0x164
    char animations[5][0x40]; // 0x168, animations, one picked at random
    int32_t picksByHitLevel;  // 0x2A8, set, the body's recentHitCount picks it
};
static_assert(sizeof(EntityStateHitFreezeParams) == 0x2AC);
} // namespace

// 0x82462B78. The Xbox gives its own 224 bytes.
void entityStateHitFreeze_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateHitFreeze);
    sizes->paramsSize = sizeof(EntityStateHitFreezeParams);
}

// 0x82462C00. The Xbox reads through a null attacker; none leaves it as it is here.
int32_t entityStateHitFreeze_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateHitFreeze*>(object);
    const auto* const own = static_cast<const EntityStateHitFreezeParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const auto& level = own->kinds[actorBody_GetSizeIndex(body)];
    self->afterState = StateByName(own->afterState);
    self->unk64 = StateByName(own->unkE8);
    self->shrinkScale = level.shrinkScale;
    self->shrinkTime = level.shrinkDuration * 0.5f;
    self->shrinkTimeLeft = self->shrinkTime;
    self->isShrinking = 1;
    self->scaleBefore = entity->scaleZ;
    self->facesCamera = own->facesCamera;
    self->duration = entity->entityKind == 5 ? Actor_GetAnimSlotDuration(entity, 0) : level.duration;
    self->timeLeft = self->duration;
    ++body->noInputCount;
    body->leftStickByCamera = 1;
    ++body->stunnedCount;
    SetFlag(body, kActorBodyFlagIsBeingHit);
    const Entity* const attacker = body->attacker;
    self->attacker = body->attacker;
    const Vec4 position = entity->position;
    if (attacker)
        self->awayFromAttacker = Vec4{position.x - attacker->position.x, 0.0f, position.z - attacker->position.z, 0.0f};

    int32_t count = 0;
    while (count < 5 && own->animations[count][0])
        ++count;
    if (count)
    {
        const int32_t index = own->picksByHitLevel ? body->recentHitCount - 1
                                          : static_cast<int32_t>(Random() * static_cast<float>(count));
        self->animation = Entity_PickAnim(entity, own->animations[index], body->hasAnimationSuffix ? body->animationSuffix : nullptr);
    }

    Vec4 toward{};
    if (self->facesCamera)
    {
        const Vec4 eye = g_currentCamera ? g_currentCamera->position : Vec4{};
        toward = Vec4{eye.x - position.x, eye.y - position.y, eye.z - position.z, 0.0f};
    }
    else if (attacker)
    {
        toward = Vec4{attacker->position.x - position.x, attacker->position.y - position.y,
                      attacker->position.z - position.z, 0.0f};
    }
    float yaw = 0.0f;
    Vector3_ToYaw(&yaw, toward);
    float sine;
    float cosine;
    Math_SinCos(yaw * 0.5f, &sine, &cosine);
    const Vec4 rotation{0.0f, sine, 0.0f, cosine};
    PlaceAt(entity, position);
    entity->hasTransform = 0;
    entity->rotation = Quat_Normalize(rotation);
    entity->wantedRotation = entity->rotation;
    Entity_UpdateTransform(entity);
    entity->bodyFlags |= 4;
    ActorRigidMover* const mover = body->mover;
    mover->goalRotation = rotation;
    mover->hasGoalRotation = 1;
    mover->goalPosition = position;
    mover->hasGoalPosition = 1;
    if (self->animation)
        Entity_PlayAnimEntry(entity, self->animation);
    if (attacker)
    {
        const Vec4 heading = Vec3_Normalize(attacker->velocity);
        const float x = position.x - attacker->position.x;
        const float z = position.z - attacker->position.z;
        if (heading.x * x + heading.z * z > 0.70710677f)
        {
            self->followsAttacker = 1;
            self->attackerOffset = Vec4{x, position.y - attacker->position.y, z, 0.0f};
        }
    }
    body->wantsDamageEffects = 1;
    return 1;
}

// 0x82463100
void entityStateHitFreeze_Destroy(Object* object)
{
    const auto* const self = static_cast<EntityStateHitFreeze*>(object);
    ActorBody* const body = self->body;
    --body->stunnedCount;
    --body->noInputCount;
    ClearFlag(body, kActorBodyFlagIsBeingHit);
    if (body->physicsKind == 1 && body->mover)
    {
        body->mover->hasGoalRotation = 0;
        body->mover->hasGoalPosition = 0;
    }
    Entity_SetScale(body->entity, self->scaleBefore, 0);
    body->wantsDamageEffects = 0;
}

// 0x824631A0
void entityStateHitFreeze_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateHitFreeze*>(object);
    self->runTime += entity->frameTime;
    self->timeLeft -= entity->frameTime;
    const Entity* const other = body->attackingActor;
    if (self->timeLeft < 0.0f || (other && !Flag(other->body, kActorBodyFlagIsAttacking)))
    {
        self->nextState = self->afterState;
        return;
    }
    if (self->followsAttacker && self->attacker)
    {
        const Vec4& at = self->attacker->position;
        body->mover->goalPosition = Vec4{at.x + self->attackerOffset.x, at.y + self->attackerOffset.y, at.z + self->attackerOffset.z,
                                   at.w + self->attackerOffset.w};
    }
    if (self->shrinkTimeLeft != 0.0f)
        self->shrinkTimeLeft = CountDown(self->shrinkTimeLeft, entity->frameTime);
    float scale;
    if (self->isShrinking)
    {
        scale = Math_Remap(self->shrinkTimeLeft, 0.0f, self->shrinkTime, self->shrinkScale * self->scaleBefore, self->scaleBefore);
        if (self->shrinkTimeLeft <= 0.0f)
        {
            self->shrinkTimeLeft = self->shrinkTime;
            self->isShrinking = 0;
        }
    }
    else
    {
        scale = Math_Remap(self->shrinkTimeLeft, 0.0f, self->shrinkTime, self->scaleBefore, self->shrinkScale * self->scaleBefore);
    }
    Entity_SetScale(entity, scale, 0);
}

// 0x82463300
void entityStateHitFreeze_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateHitFreeze*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgActorStateCreateNetSyncData:
        static_cast<WorldMessageStateNetSync*>(message)->syncData = BanjoactorNetObjVDTStateLastHitBy_Create();
        break;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == self->attacker)
            self->attacker = nullptr;
        break;
    default:
        actorState_HandleMessage(object, message);
        break;
    }
}

// 0x82462B90
const ObjectClass* EntityStateHitFreeze_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateHitFreeze_GetSize, entityStateHitFreeze_Init,
                                                entityStateHitFreeze_Destroy, entityStateHitFreeze_HandleMessage,
                                                nullptr},
                                               entityStateHitFreeze_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
// Where a knock-down has got to.
enum KnockDownPhase : int32_t
{
    kPhaseFlying = 1,
    kPhaseLanded = 2,
    kPhaseHitWall = 3,
    kPhaseOffWall = 4,
    kPhaseWallLanded = 5,
    kPhaseFalling = 6,
    kPhaseFallLanded = 7,
    kPhaseLying = 8
};

struct EntityStateKnockDown : ActorState
{
    Vec4 startPosition;    // 0x60, where it was hit
    Vec4 impactPosition;   // 0x70, and where it hits the ground or a wall
    int32_t phase;         // 0x80, a KnockDownPhase
    float phaseTime;       // 0x84, how long it has been at that
    float lieTimeLeft;     // 0x88, how long it still lies
    float lieTime;         // 0x8C, out of how long
    uint8_t calloutPlayed; // 0x94, set once its callout has played
    uint8_t wasPushed;     // 0x96, set once its body has been pushed
    float pushScale;       // 0x98, how hard, times the hit's strength
    const EntityAnimEntry* flyAnimation;          // 0x9C, the animations: flying
    const EntityAnimEntry* landAnimation;         // 0xA0, landing
    const EntityAnimEntry* hitWallAnimation;      // 0xA4, hitting a wall
    const EntityAnimEntry* otherHitWallAnimation; // 0xA8, hitting it instead of that one, when set
    const EntityAnimEntry* offWallAnimation;      // 0xAC, coming off it
    const EntityAnimEntry* wallLandAnimation;     // 0xB0, landing under it
    const EntityAnimEntry* fallLandAnimation;     // 0xB4, landing after a fall
    int32_t afterState;      // 0xB8, the state after it
    int32_t deadState;       // 0xBC, and the one once its health has run out
    StateCallout waterState; // 0xC0
    StateSplash splash;      // 0xE0
    CalloutEffects calloutEffects; // 0xE4, what its flying callout started
    float gravityScaleBefore; // 0x14C, the body's gravityScale from before
    uint8_t unk150;           // 0x150
    float targetYaw;          // 0x154, the yaw it faces
    float flyPitch;           // 0x158, the pitch it leans to as it flies
    float pitchTime;          // 0x15C, how long that takes
    float landAnimationTime;  // 0x160, how far its landing animation was as it started
    float landPitch;          // 0x164, and its pitch
    float landYaw;            // 0x168, and yaw
    float fallEndHeight;      // 0x16C, how near the ground a fall ends
    float unk170;             // 0x170
    Entity* attackingActor;           // 0x174, the body's attackingActor
    int32_t hasLoweredCount;  // 0x17C, set once it has lowered the body's knockedDownCount again
    int32_t holdsCounters;    // 0x180, set, the counters are held up
    float deadLieTime;        // 0x184, how long it lies once its health has run out, negative for a second
    int32_t activeFlag;       // 0x188, a flag it sets
    int32_t callout;          // 0x18C, its callout, 0 for 187
};
struct EntityStateKnockDownParams : ActorStateParams
{
    char animations[7][0x40];      // 0xA8
    char afterState[0x40];         // 0x268
    char deadState[0x40];          // 0x2A8
    StateCalloutParams waterState; // 0x2E8
    float pushScale;               // 0x36C
    int32_t facesAttacker;         // 0x370
    float flyPitch;                // 0x374
    float deadLieTime;             // 0x378
    float fallEndHeight;           // 0x37C
    float unk380;
    int32_t counterHold;   // 0x384, 0 no, 1 yes, 2 once its health has run out
    char activeFlag[0x40]; // 0x388
    char callout[0x40];    // 0x3C8
};
static_assert(sizeof(EntityStateKnockDownParams) == 0x408);

constexpr float kBlendTime = 0.2f;
constexpr int32_t kCalloutFlying = 196;
constexpr int32_t kCalloutKnockDown = 187;
constexpr int32_t kCalloutHitWall = 189;
constexpr Vec4 kUpright{0.0f, 0.0f, 0.0f, 1.0f};               // kDefaultRotation
constexpr Vec4 kOnItsFront{0.70710677f, 0.0f, 0.0f, -0.70710677f}; // unk_82105F50

// The angle turned a part of the way to the target, the short way round.
float TurnToward(float angle, float target, float part)
{
    return WrapAngle(angle + WrapAngle(target - angle) * part);
}

// Leaves the state, or has it lie there once its health has run out.
void EndOrLie(EntityStateKnockDown* self)
{
    ActorBody* const body = self->body;
    if (LifeSpent(body))
        entityStateKnockDown_SetPhase(self, kPhaseLying);
    else
        entityStateKnockDown_GoToAfterState(self, body->entity, body);
}

bool PrimaryDone(const Entity* entity)
{
    const Animation* const animation = PrimaryAnimation(entity);
    return !animation || Animation_IsFinished(animation);
}

void SendImpact(Entity* entity)
{
    WorldMessage message;
    WorldMessage_Init(&message, kMsgActorKnockBackImpact);
    Send(entity, &message);
}
} // namespace

// 0x82469198
void entityStateKnockDown_GoToAfterState(ActorState* state, Entity* entity, ActorBody* body)
{
    auto* const self = static_cast<EntityStateKnockDown*>(state);
    if (body->health != 0.0f || body->maxHealth == 0.0f)
    {
        if (body->states.states && actorBody_FindState(&body->states, self->afterState))
            self->nextState = self->afterState;
    }
    else if (self->deadState)
    {
        self->nextState = self->deadState;
    }
    else
    {
        Entity_Die(entity);
    }
}

// 0x82469230. Slows it along the ground.
void entityStateKnockDown_SlowOnGround(Entity* entity, ActorBody* body)
{
    Vec4 velocity = body->entity->velocity;
    const float y = velocity.y;
    const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f}; // flt_82E2B730
    Vector3_AccelerateToward(&velocity, &still, 3.5f, 99999.898f, entity->world);
    velocity.y = y;
    Actor_SetVelocity(body, &velocity, false);
}

// 0x824692C8
void entityStateKnockDown_LandOnFloor(ActorState* state, ActorBody* body)
{
    auto* const self = static_cast<EntityStateKnockDown*>(state);
    actorBody_PlayLandingCallout(body);
    if (!self->hasLoweredCount && !LifeSpent(body))
    {
        --body->knockedDownCount;
        self->hasLoweredCount = 1;
    }
    SetFlag(body, kActorBodyFlagIsLyingOnTheFloor);
}

// 0x823A3D18
void Entity_RunBodyImpactCallout(Entity* entity, uint8_t surface, const Vec4* position, const Vec4* direction)
{
    static constexpr int32_t kBodyImpactCallouts[25] = {37, 41, 49, 55, 36, 50, 42, 59, 38, 60, 57, 58, 44, // 0x82D98FD0
                                                   45, 40, 43, 56, 51, 52, 39, 46, 47, 54, 53, 48};
    ParticleSpawnParams& params = g_attachedFxSpawnParams;
    Vector3_Store(params.position, *position);
    Vector3_Store(params.direction, *direction);
    params.flags = 0x21;
    const int32_t callout = kBodyImpactCallouts[std::min<size_t>(surface, std::size(kBodyImpactCallouts) - 1)];
    if (!Entity_RunCallouts(entity, callout, &params))
        Entity_RunCallouts(entity, kBodyImpactCallouts[0], &params);
}

// 0x82469360
void entityStateKnockDown_RunBodyImpact(Entity* entity, const Vec4* position, float pitch, float yaw)
{
    const float angles[3] = {pitch, yaw, 0.0f};
    const Vec4 direction = Vector3_RotateByEuler(angles, Vec4{0.0f, 0.0f, 1.0f, 0.0f});
    Entity_RunBodyImpactCallout(entity, static_cast<uint8_t>(entity->body->impactSurface), position, &direction);
}

// 0x824693D8
void entityStateKnockDown_Launch(ActorState* state, ActorBody* body, const Vec4* velocity, float pitch)
{
    auto* const self = static_cast<EntityStateKnockDown*>(state);
    self->pitchTime = 2.0f;
    if (body->physicsKind == 1)
        return;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale *= 0.60000002f;
    self->flyPitch = pitch;
    Actor_SetVelocity(body, velocity, false);
    Vector3_Store(body->targetVelocity, *velocity);
}

// 0x82468E90
void entityStateKnockDown_SetPhase(ActorState* state, int32_t phase)
{
    auto* const self = static_cast<EntityStateKnockDown*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->phase == kPhaseFlying)
        CalloutEffects_Stop(entity, &self->calloutEffects);
    self->phase = phase;
    self->phaseTime = 0.0f;
    float angles[3];
    switch (phase)
    {
    case kPhaseFlying:
        Entity_PlayAnimEntry(entity, self->flyAnimation);
        Avatar_SetAnimLayerPlayFade(entity, 0, self->pitchTime, 1);
        if (entity->world)
            AvatarCallout_RunWithId(entity->callouts, kCalloutFlying, AvatarCallout_RunKeepingEffects, nullptr, entity,
                                 &self->calloutEffects);
        break;
    case kPhaseLanded:
    {
        entityStateKnockDown_LandOnFloor(self, body);
        Vec4 velocity = entity->velocity;
        velocity.x *= 0.69999999f;
        velocity.z *= 0.69999999f;
        Actor_SetVelocity(body, &velocity, false);
        Entity_PlayAnimEntry(entity, self->landAnimation);
        Entity_GetWorldAngles(entity, angles);
        self->landPitch = angles[0];
        self->landAnimationTime = Actor_GetPrimaryAnimTime(entity);
        SendImpact(entity);
        entityStateKnockDown_RunBodyImpact(entity, &self->impactPosition, kHalfPi, 0.0f);
        break;
    }
    case kPhaseHitWall:
    {
        const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f};
        Actor_SetVelocity(body, &still, false);
        body->gravityScale = 0.0f;
        Entity_PlayAnimEntry(entity, self->otherHitWallAnimation ? self->otherHitWallAnimation : self->hitWallAnimation);
        Entity_GetWorldAngles(entity, angles);
        self->landPitch = angles[0];
        self->landYaw = angles[1];
        self->landAnimationTime = Actor_GetPrimaryAnimTime(entity);
        SendImpact(entity);
        entityStateKnockDown_RunBodyImpact(entity, &self->impactPosition, 0.0f, self->targetYaw);
        break;
    }
    case kPhaseOffWall:
        Entity_PlayAnimEntry(entity, self->offWallAnimation);
        entityStateKnockDown_RunBodyImpact(entity, &self->impactPosition, 0.0f, self->targetYaw);
        break;
    case kPhaseWallLanded:
        entityStateKnockDown_LandOnFloor(self, body);
        Entity_PlayAnimEntry(entity, self->wallLandAnimation);
        entityStateKnockDown_RunBodyImpact(entity, &self->impactPosition, kHalfPi, 0.0f);
        break;
    case kPhaseFalling:
        body->gravityScale = self->gravityScaleBefore;
        break;
    case kPhaseFallLanded:
        entityStateKnockDown_LandOnFloor(self, body);
        Entity_PlayAnimEntry(entity, self->fallLandAnimation);
        SendImpact(entity);
        self->impactPosition = body->contacts[0].position;
        break;
    case kPhaseLying:
        self->lieTimeLeft = body->lieTime;
        if (LifeSpent(body))
            self->lieTimeLeft = self->deadLieTime >= 0.0f ? self->deadLieTime : 1.0f;
        self->lieTime = self->lieTimeLeft;
        break;
    }
}

// 0x82469708. Whether the velocity runs it into the hit's wall.
bool entityStateKnockDown_IsRunningIntoWall(const CastHit* hit, const Vec4* velocity)
{
    if (velocity->x == 0.0f && velocity->z == 0.0f)
        return false;
    const Vec4 way = Vec3_Normalize(Vec4{velocity->x, 0.0f, velocity->z, 0.0f});
    if (hit->normal.y < -0.80000001f || (hit->normal.x == 0.0f && hit->normal.z == 0.0f))
        return false;
    const Vec4 normal = Vec3_Normalize(Vec4{hit->normal.x, 0.0f, hit->normal.z, 0.0f});
    return -(normal.x * way.x + normal.z * way.z) > 0.69999999f;
}

// 0x824695A0. It has hit the wall.
void entityStateKnockDown_OnHitWall(ActorState* state, ActorBody* body, const CastHit* hit)
{
    auto* const self = static_cast<EntityStateKnockDown*>(state);
    Entity* const entity = body->entity;
    self->impactPosition = hit->position;
    body->impactSurface = hit->surface;
    const bool spent = body->health == 0.0f && body->maxHealth != 0.0f;
    const ActorHitReactions* const hitReactions = body->hitReactions;
    if (hitReactions && hitReactions->deathWallAction && Random() <= hitReactions->deathWallChance && spent)
    {
        actorBody_SendDying(body);
        if (hitReactions->deathWallAction == 1 || hitReactions->deathWallAction == 2)
        {
            Entity_SendDied(entity);
            if (!Entity_IsLocalHumanPlayer(entity))
                Entity_RemoveWithChildren(entity, 0);
        }
    }
    else
    {
        float yaw;
        if (Vector3_ToYaw(&yaw, hit->normal))
            self->targetYaw = yaw;
        entityStateKnockDown_SetPhase(self, kPhaseHitWall);
    }
    Entity_RunCallouts(entity, kCalloutHitWall, nullptr);
}

// 0x82469488. Whether it has come down or run into a wall, time being how long the state had run.
void entityStateKnockDown_CheckImpact(ActorState* state, Entity* entity, ActorBody* body, float time)
{
    auto* const self = static_cast<EntityStateKnockDown*>(state);
    const Vec4 velocity = body->entity->velocity;
    if (time == 0.0f)
        return;
    if (Flag(body, kActorBodyFlagIsOnTheFloor) && velocity.y <= 0.0f)
    {
        body->impactSurface = static_cast<uint8_t>(body->floorSurface);
        if (self->landAnimation)
        {
            entityStateKnockDown_SetPhase(self, kPhaseLanded);
            return;
        }
        EndOrLie(self);
        entityStateKnockDown_GoToAfterState(self, entity, body);
    }
    else if (self->hitWallAnimation && Flag(body, kActorBodyFlagIsContactingWall) &&
             entityStateKnockDown_IsRunningIntoWall(&body->contacts[1], &velocity))
    {
        entityStateKnockDown_OnHitWall(self, body, &body->contacts[1]);
    }
}

// 0x82469830. Turns it as its phase has it.
void entityStateKnockDown_UpdateAngles(ActorState* state, Entity* entity, ActorBody* body, float time)
{
    const auto* const self = static_cast<EntityStateKnockDown*>(state);
    float angles[3];
    switch (self->phase)
    {
    case kPhaseFlying:
        angles[0] = WrapAngle(WrapAngle(self->flyPitch) * Math_Remap(time, 0.0f, self->pitchTime, 0.0f, 1.0f));
        angles[1] = self->targetYaw;
        angles[2] = 0.0f;
        break;
    case kPhaseLanded:
    case kPhaseHitWall:
    {
        const float part =
            Math_Remap(Actor_GetPrimaryAnimTime(entity), self->landAnimationTime, self->landAnimationTime + kBlendTime, 0.0f, 1.0f);
        Entity_GetWorldAngles(entity, angles);
        angles[0] = TurnToward(self->landPitch, 0.0f, part);
        if (self->phase == kPhaseHitWall)
            angles[1] = TurnToward(self->landYaw, self->targetYaw, part);
        Entity_SetAngles(entity, angles, 0);
        return;
    }
    default:
        if (Flag(body, kActorBodyFlagIsOnTheFloor))
            return;
        angles[0] = 0.0f;
        angles[1] = self->targetYaw;
        angles[2] = 0.0f;
        break;
    }
    Entity_SetWantedAngles(body->entity, angles);
}

// 0x82467C50. The Xbox gives its own 400 bytes.
void entityStateKnockDown_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateKnockDown);
    sizes->paramsSize = sizeof(EntityStateKnockDownParams);
}

// 0x82467CD8
int32_t entityStateKnockDown_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateKnockDown*>(object);
    const auto* const own = static_cast<const EntityStateKnockDownParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    body->ignoresRootMotion = 1;
    body->leftStickByCamera = 1;
    ++body->noInputCount;
    if (entity->targetBox)
        ++entity->targetBox->untargetableCount;
    ++body->unk6F;
    SetFlag(body, kActorBodyFlagIsInKnockDown);
    ++body->knockedDownCount;
    const EntityAnimEntry** const animations[] = {&self->flyAnimation, &self->landAnimation, &self->hitWallAnimation, &self->otherHitWallAnimation,
                                                  &self->offWallAnimation, &self->wallLandAnimation, &self->fallLandAnimation};
    for (size_t i = 0; i < std::size(animations); ++i)
        *animations[i] = Entity_PickAnim(entity, own->animations[i], body->hasAnimationSuffix ? body->animationSuffix : nullptr);
    self->afterState = StateByName(own->afterState);
    self->deadState = StateByName(own->deadState);
    self->wasPushed = 0;
    self->pushScale = own->pushScale;
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->unk150 = 1;
    self->attackingActor = body->attackingActor;
    self->fallEndHeight = own->fallEndHeight * entity->scaleY;
    self->unk170 = own->unk380;
    self->deadLieTime = own->deadLieTime;
    self->activeFlag = FlagByName(own->activeFlag);
    self->callout = AvatarCallout_FindId(own->callout);
    self->startPosition = entity->position;

    const Entity* const attacker = body->attacker;
    const Vec4 from = Vec3_Normalize(body->knockDownVelocity);
    if (Vector3_ToYaw(&self->targetYaw, Vec4{-from.x, -from.y, -from.z, -from.w}))
    {
        self->targetYaw = Random() * 0.34906587f + self->targetYaw - 0.17453294f;
    }
    else if (attacker)
    {
        float yaw = 0.0f;
        Vector3_ToYaw(&yaw, Vec4{attacker->position.x - entity->position.x, attacker->position.y - entity->position.y,
                                 attacker->position.z - entity->position.z, 0.0f});
        self->targetYaw = yaw;
    }

    if (body->physicsKind == 1)
    {
        entityStateKnockDown_SetPhase(self, kPhaseLying);
        if (own->facesAttacker && attacker)
        {
            float angles[3] = {0.0f, 0.0f, 0.0f};
            const Vec4& at = body->entity->position;
            Vector3_ToYaw(&angles[1], Vec4{attacker->position.x - at.x, attacker->position.y - at.y,
                                           attacker->position.z - at.z, 0.0f});
            body->mover->goalRotation = Quat_Normalize(Quat_FromEuler(angles));
            body->mover->hasGoalRotation = 1;
        }
    }
    else
    {
        const Vec4& hit = body->knockDownVelocity;
        Vec4 velocity{hit.x * 0.69999999f, hit.y * 0.69999999f, hit.z * 0.69999999f, hit.w * 0.69999999f};
        if (Length3(velocity) > kMaxDamped)
        {
            const Vec4 way = Vec3_Normalize(velocity);
            velocity = Vec4{way.x * kMaxDamped, way.y * kMaxDamped, way.z * kMaxDamped, way.w * kMaxDamped};
        }
        velocity.y = std::max(velocity.y, LengthXZ(velocity) * 0.5f);
        entityStateKnockDown_Launch(self, body, &velocity, own->flyPitch);
        body->capsule->targetTurn = kOnItsFront;
        body->capsule->flags |= 0x100u;
        entityStateKnockDown_SetPhase(self, kPhaseFlying);
    }

    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    if (LifeSpent(body) && IsLocal(entity))
    {
        SetFlag(body, kActorBodyFlagIsDying);
        actorBody_SendDying(body);
    }
    if (!self->waterState.state || (!body->checksDeepWater && !body->waterWatchCount))
    {
        WatchWater(body);
        self->splash.watchesWater = 1;
    }
    if (own->counterHold == 0)
        self->holdsCounters = 0;
    else if (own->counterHold == 1)
        self->holdsCounters = 1;
    else if (own->counterHold == 2)
        self->holdsCounters = LifeSpent(body);
    if (self->holdsCounters)
        HoldCounters(body);
    body->wantsDamageEffects = 1;
    return 1;
}

// 0x824687A0
void entityStateKnockDown_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateKnockDown*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    body->gravityScale = self->gravityScaleBefore;
    body->ignoresRootMotion = 0;
    --body->noInputCount;
    if (entity->targetBox)
        --entity->targetBox->untargetableCount;
    --body->unk6F;
    ClearFlag(body, kActorBodyFlagIsInKnockDown);
    ClearFlag(body, kActorBodyFlagIsLyingOnTheFloor);
    CalloutEffects_Stop(entity, &self->calloutEffects);
    if (!self->hasLoweredCount)
    {
        --body->knockedDownCount;
        self->hasLoweredCount = 1;
    }
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (self->splash.watchesWater)
    {
        UnwatchWater(body);
        self->splash.watchesWater = 0;
    }
    if (self->holdsCounters)
        --body->counterHoldCount;
    if (body->physicsKind == 1)
    {
        entity->hasNewTarget = 0;
        entity->stopsActuator = 1;
        entity->holdsTarget = 0;
        if (body->mover)
            body->mover->hasGoalRotation = 0;
        ClearCenterOfMassShift(entity);
    }
    else
    {
        body->capsule->targetTurn = kUpright;
        body->capsule->flags &= ~0x100u;
    }
    body->wantsDamageEffects = 0;
}

// 0x82468958
void entityStateKnockDown_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateKnockDown*>(object);
    const float time = self->runTime;
    self->phaseTime += entity->frameTime;
    self->runTime = time + entity->frameTime;
    if (!self->calloutPlayed && entity->frameTime > 0.0f)
    {
        Entity_RunCallouts(entity, self->callout > 0 ? self->callout : kCalloutKnockDown, nullptr);
        self->calloutPlayed = 1;
    }
    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    StateSplash_Step(body, &self->splash);
    switch (self->phase)
    {
    case kPhaseFlying:
        entityStateKnockDown_CheckImpact(self, entity, body, time);
        break;
    case kPhaseLanded:
    case kPhaseWallLanded:
    case kPhaseFallLanded:
        entityStateKnockDown_SlowOnGround(entity, body);
        if (PrimaryDone(entity))
            EndOrLie(self);
        break;
    case kPhaseHitWall:
        if (PrimaryDone(entity))
            entityStateKnockDown_SetPhase(self, kPhaseFalling);
        break;
    case kPhaseOffWall:
        if (Flag(body, kActorBodyFlagIsOnTheFloor))
            entityStateKnockDown_SetPhase(self, kPhaseWallLanded);
        break;
    case kPhaseFalling:
    {
        const CastHit& ground = body->contacts[0];
        const bool low = ground.isHit && body->entity->position.y - ground.position.y < self->fallEndHeight;
        if (!low && !Flag(body, kActorBodyFlagIsOnTheFloor))
            break;
        if (self->fallLandAnimation)
        {
            entityStateKnockDown_SetPhase(self, kPhaseFallLanded);
            break;
        }
        EndOrLie(self);
        entityStateKnockDown_GoToAfterState(self, entity, body);
        break;
    }
    case kPhaseLying:
        entityStateKnockDown_SlowOnGround(entity, body);
        if (self->lieTimeLeft != 0.0f)
        {
            self->lieTimeLeft = CountDown(self->lieTimeLeft, entity->frameTime);
            if (self->lieTimeLeft == 0.0f)
            {
                entityStateKnockDown_GoToAfterState(self, entity, body);
                break;
            }
        }
        if (body->physicsKind == 1)
        {
            const float part = 1.0f - self->lieTimeLeft / self->lieTime;
            const float reach = entity->modelScale * entity->capsuleRadius * entity->scaleZ * -0.30000001f;
            ClearCenterOfMassShift(body->entity);
            const float up = Flag(body, kActorBodyFlagIsOnTheFloor) ? -(reach * part) : 0.0f;
            SetCenterOfMassShift(body->entity, Vec4{0.0f, up, 0.0f, 0.0f});
        }
        break;
    }
    entityStateKnockDown_UpdateAngles(self, entity, body, time);
}

// 0x82468D10
void entityStateKnockDown_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateKnockDown*>(object);
    if (body->physicsKind != 1 || self->wasPushed)
        return;
    self->wasPushed = 1;
    const float strength = self->pushScale * Length3(body->hitPush);
    const Vec4 way = Vec3_Normalize(body->knockDownVelocity);
    const Vec4 impulse{way.x * strength, way.y * strength, way.z * strength, way.w * strength};
    hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
}

// 0x82468DF0
void entityStateKnockDown_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgActorStateCreateNetSyncData)
        static_cast<WorldMessageStateNetSync*>(message)->syncData = BanjoactorNetObjVDTStateKnockDown_Create();
    else
        actorState_HandleMessage(object, message);
}

// 0x82467C68
const ObjectClass* EntityStateKnockDown_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateKnockDown_GetSize, entityStateKnockDown_Init,
                                                entityStateKnockDown_Destroy, entityStateKnockDown_HandleMessage,
                                                nullptr},
                                               entityStateKnockDown_Step,
                                               entityStateKnockDown_LateStep};
    return &objectClass;
}
