#include "game/state_push.h"

#include <algorithm>
#include <cmath>

#include "core/frame_timer.h"
#include "core/string_util.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/avatar_effects.h"
#include "game/avatar_projectiles.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_util.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"

using namespace actor_state;

namespace
{
struct EntityStatePush : ActorState
{
    int32_t stopState;        // 0x60, the state as it stops
    int32_t offWallState;     // 0x64, the state once it has left the wall
    int32_t tiltsWithGround;  // 0x68, set, it's tilted with the ground
    int32_t stopsAtAnySpeed;  // 0x6C, set, it stops however fast it goes
    float offWallTime;        // 0x70, how long it has been off the wall
    float maxStickAmount;     // 0x74, the most of its top speed the stick asks for
    float fixedSpeedScale;    // 0x78, the body's speedScale against what doesn't move
    float speedScaleBefore;   // 0x7C, and the one from before
    float pushStrength;       // 0x80, how hard it pushes, from 1
    float maxPushStrength;    // 0x84, up to this
    float unk88;              // 0x88
    float unk8C;              // 0x8C
    float lowMassSpeedScale;  // 0x90, the body's speedScale against a mass of lowMass
    float highMassSpeedScale; // 0x94, and against one of highMass on
    float lowMass;            // 0x98
    float highMass;           // 0x9C
    const EntityAnimEntry* pushAnimation; // 0xA0
    float slowAnimationSpeed; // 0xA4, its animation's speed standing
    float fastAnimationSpeed; // 0xA8, and at fastSpeed
    float fastSpeed;          // 0xAC
    uint32_t activeFlag;      // 0xB0, a flag it sets
    float gravityScaleBefore; // 0xB4, the body's gravityScale from before
    int32_t mediumBefore;     // 0xB8, and its medium
    int32_t isInWater;        // 0xBC, set, it's in the water
    int32_t startedStill;     // 0xC0, set, it started without going anywhere
    StateFlagButtons flagPressState; // 0xC4
    StateButtons pressState;         // 0xD0
    int32_t slideState;              // 0xD8, a state
    int32_t fallState;               // 0xDC, the state over a drop
    StateCallout waterState;         // 0xE0
    int32_t hasSteering;             // 0xEC, set, it's steered by steering
    uint8_t unkF0[4];
    StickSteering steering;         // 0xF4
    SteeredSpeed steeredSpeed;      // 0x12C
    StateButtons ceilingPressState; // 0x134
    int32_t waterTopState;          // 0x13C, a state
    StateOnFloor onFloorState;    // 0x140
    StateInteractions interactions; // 0x14C
};
struct EntityStatePushParams : ActorStateParams
{
    char pushAnimation[0x40]; // 0xA8
    float fastAnimationSpeed; // 0xE8
    float slowAnimationSpeed; // 0xEC
    float fastSpeed;          // 0xF0
    char stopState[0x40];     // 0xF4
    char offWallState[0x40];  // 0x134
    char activeFlag[0x40];    // 0x174
    int32_t tiltsWithGround;  // 0x1B4
    int32_t stopsAtAnySpeed;  // 0x1B8
    float maxStickAmount;     // 0x1BC
    float fixedSpeedScale;    // 0x1C0
    float turnScale;          // 0x1C4, how much its turn records are scaled
    float maxPushStrength;    // 0x1C8
    float unk1CC;
    float lowMassSpeedScale;               // 0x1D0
    float highMassSpeedScale;              // 0x1D4
    float lowMass;                         // 0x1D8
    float highMass;                        // 0x1DC
    float waterGravityScale;               // 0x1E0, the body's gravityScale in the water
    float bodyOffset;                      // 0x1E4, how far its body goes
    StateFlagButtonsParams flagPressState; // 0x1E8
    char pressState[0x40];                 // 0x26C
    uint32_t pressButtons;                 // 0x2AC
    char slideState[0x40];                 // 0x2B0
    char fallState[0x40];                  // 0x2F0
    StateCalloutParams waterState;         // 0x330
    AssetId steering;                      // 0x3B4
    char waterTopState[0x40];              // 0x3B8
    char ceilingPressState[0x40];          // 0x3F8
    uint32_t ceilingPressButtons;          // 0x438
    char onFloorState[0x40];              // 0x43C
    int32_t onFloorIgnoresMovable;        // 0x47C
    int32_t onFloorIgnoresTarget;         // 0x480
    StateInteractionsParams interactions;  // 0x484
    uint8_t unk590[4];
};
static_assert(sizeof(EntityStatePushParams) == 0x594);
} // namespace

// 0x8246B6A0. The Xbox gives its own 376 bytes.
void entityStatePush_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStatePush);
    sizes->paramsSize = sizeof(EntityStatePushParams);
}

// 0x8246C0F8
void entityStatePush_UpdateAnimSpeed(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStatePush*>(state);
    Entity* const entity = body->entity;
    const Vec4 velocity = entity->velocity;
    const float speed = self->hasSteering ? Length3(velocity) : LengthXZ(velocity);
    float rate;
    if (!actorBody_GetAnimDurationForSpeed(body, speed, &rate))
    {
        const float scale = body->carrySpeedScale * body->speedLimitScale * body->speedScale;
        const float fastest = std::min(self->fastSpeed, scale * (self->hasSteering ? body->swimSpeed : body->runSpeed));
        rate = Math_Remap(speed, 0.0f, fastest, self->slowAnimationSpeed, self->fastAnimationSpeed) * (body->baseRunSpeed / TopSpeed(body));
    }
    Actor_SetAnimSlotDuration(entity, 0, rate);
}

// 0x8246B728
int32_t entityStatePush_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStatePush*>(object);
    const auto* const own = static_cast<const EntityStatePushParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const bool local = IsLocal(entity);
    self->pushAnimation = FindAnimation(body, own->pushAnimation);
    self->slowAnimationSpeed = own->slowAnimationSpeed;
    self->fastAnimationSpeed = own->fastAnimationSpeed;
    self->fastSpeed = own->fastSpeed;
    self->stopState = StateByName(own->stopState);
    self->offWallState = StateByName(own->offWallState);
    self->tiltsWithGround = own->tiltsWithGround;
    self->stopsAtAnySpeed = local && own->stopsAtAnySpeed;
    self->fixedSpeedScale = own->fixedSpeedScale;
    self->maxStickAmount = own->maxStickAmount;
    self->activeFlag = static_cast<uint32_t>(FlagByName(own->activeFlag));
    self->speedScaleBefore = body->speedScale;
    body->speedScale = own->fixedSpeedScale;
    PushTurnRecords(body);
    actorBody_ScaleTurnRecords(body, own->turnScale);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->slideState = StateByName(own->slideState);
    self->fallState = StateByName(own->fallState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->hasSteering = StickSteering_LoadAsset(&self->steering, &own->steering);
    SteeredSpeed_Init(&self->steeredSpeed, body);
    self->ceilingPressState = {StateByName(own->ceilingPressState), own->ceilingPressButtons};
    self->waterTopState = StateByName(own->waterTopState);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    SetFlag(body, kActorBodyFlagIsWalking);
    self->pushStrength = 1.0f;
    self->maxPushStrength = own->maxPushStrength;
    self->unk88 = own->unk1CC;
    self->unk8C = own->unk1CC;
    self->lowMassSpeedScale = own->lowMassSpeedScale;
    self->highMassSpeedScale = own->highMassSpeedScale;
    self->lowMass = own->lowMass;
    self->highMass = own->highMass;
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    self->isInWater = body->bodyMode >= 3 && body->bodyMode <= 4;
    self->gravityScaleBefore = body->gravityScale;
    if (self->isInWater)
        ClearStepAssist(body);
    else
        PutStepAssist(body, true);
    if (self->isInWater)
    {
        self->mediumBefore = body->medium;
        body->medium = 1;
        body->gravityScale = own->waterGravityScale;
        SetFlag(body, kActorBodyFlagIsWaterBased);
        if (body->capsule)
        {
            body->capsule->targetTurn = Vec4{0.70710701f, 0.0f, 0.0f, 0.70710701f};
            body->capsule->targetOffset = Vec4{0.0f, 0.0f, own->bodyOffset, 0.0f};
        }
    }
    else if (body->capsule)
    {
        body->capsule->targetOffset = Vec4{own->bodyOffset, 0.0f, 0.0f, 0.0f};
    }
    if (body->targetVelocity[0] == 0.0f && body->targetVelocity[1] == 0.0f && body->targetVelocity[2] == 0.0f)
        self->startedStill = 1;
    Entity_PlayAnimEntry(entity, self->pushAnimation);
    body->rightStickByCamera = 0;
    body->leftStickByCamera = self->hasSteering == 0;
    entityStatePush_UpdateAnimSpeed(self, body);
    return 1;
}

// 0x8246BC88
void entityStatePush_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStatePush*>(object);
    ActorBody* const body = self->body;
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsWalking);
    body->speedScale = self->speedScaleBefore;
    ClearStepAssist(body);
    --body->turnRecordIndex;
    if (body->capsule)
    {
        body->capsule->targetTurn = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
        body->capsule->targetOffset = Vec4{};
    }
    if (self->isInWater)
    {
        body->gravityScale = self->gravityScaleBefore;
        body->medium = self->mediumBefore;
        ClearFlag(body, kActorBodyFlagIsWaterBased);
    }
    if (body->capsule)
        body->capsule->pushForceScale = 1.0f;
}

// 0x8246BFE0. Steers it, turned to what pushes it when it started without going anywhere.
void entityStatePush_Steer(ActorState* state, ActorBody* body, WorldPad* pad)
{
    constexpr float kLeastPushSq = 0.36000001f;
    const auto* const self = static_cast<const EntityStatePush*>(state);
    if (self->startedStill)
    {
        const ActorCapsule* const physics = body->capsule;
        if (Dot(physics->decayingPush, physics->decayingPush) > kLeastPushSq)
        {
            float angles[3];
            Entity_GetWantedAngles(body->entity, angles);
            Vec4 from = physics->decayingPush;
            if (physics->decayingPusher)
            {
                from = Minus(body->entity->position, physics->decayingPusher->position);
                from.y = 0.0f;
            }
            float yaw;
            if (Vector3_ToYaw(&yaw, from))
                angles[1] = yaw + kPi;
            Entity_SetWantedAngles(body->entity, angles);
        }
    }
    actorBody_MoveByStick(body, pad, self->maxStickAmount, self->tiltsWithGround, 1, 0, 1, 0.0f, 0);
}

// 0x8246C450. Pushes harder while it goes slower than it heads for, over a third of a second.
void entityStatePush_UpdatePushStrength(ActorState* state, ActorBody* body)
{
    constexpr int32_t kSteps = 25;
    auto* const self = static_cast<EntityStatePush*>(state);
    const float wanted = LengthXZ(TargetVelocity(body));
    const float speed = LengthXZ(VelocityHistory_GetAverage(&body->velocityHistory, kSteps));
    const float step = (self->maxPushStrength - 1.0f) * 0.33333334f * body->entity->frameTime;
    float push = self->pushStrength + (wanted - speed > wanted * 0.15000001f ? step : -step);
    push = std::min(std::max(push, 1.0f), self->maxPushStrength);
    self->pushStrength = push;
    if (body->capsule)
        body->capsule->pushForceScale = push;
}

// 0x8246C240
void entityStatePush_ChooseNextState(ActorState* state, WorldPad* pad)
{
    auto* const self = static_cast<EntityStatePush*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (actorState_ChangeOnSliding(self, &self->slideState, 0) || actorState_UpdateInteractions(entity, self, pad, &self->interactions) ||
        actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState))
        return;
    if (self->isInWater)
    {
        if (actorState_ChangeAtWaterTop(self, &self->waterTopState) || actorState_ChangeOnPressOrCeilingHit(self, pad, &self->ceilingPressState) ||
            (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState)))
            return;
    }
    else
    {
        if (actorState_ChangeOnEnteringWater(self, &self->waterState))
            return;
        if (self->fallState && actorBody_IsOverDrop(body, 1.0f))
        {
            self->nextState = self->fallState;
            return;
        }
    }
    if (actorState_ChangeOnRecentPress(self, pad, &self->pressState, self->isInWater, 1) || !self->stopState || self->startedStill)
        return;
    const auto lengthSq = [&](const Vec4& v)
    {
        return v.x * v.x + v.z * v.z + (self->hasSteering ? v.y * v.y : 0.0f);
    };
    const float still = self->isInWater ? 1.0f : 0.5f;
    if (lengthSq(TargetVelocity(body)) == 0.0f && (lengthSq(entity->velocity) <= still * still || self->stopsAtAnySpeed))
        self->nextState = self->stopState;
}

// 0x8246BD78
void entityStatePush_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStatePush*>(object);
    const float time = self->runTime;
    self->runTime += entity->frameTime;
    if (self->hasSteering)
    {
        actorBody_StandUpright(body);
        float stick[2];
        Entity_GetStick(body->entity, pad, stick, 0);
        actorBody_SteerYawAndRoll(body, stick, &self->steering);
        actorBody_SteerPitch(body, stick, &self->steering);
        SteeredSpeed_Step(&self->steeredSpeed, body, pad, self->steering.boostButtons);
    }
    else
    {
        entityStatePush_Steer(self, body, pad);
    }
    if (time >= 1.0f)
        entityStatePush_UpdatePushStrength(self, body);
    entityStatePush_UpdateAnimSpeed(self, body);
    entityStatePush_ChooseNextState(self, pad);
}

// 0x8246BE58
void entityStatePush_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    constexpr float kOffTheWall = 0.30000001f;
    auto* const self = static_cast<EntityStatePush*>(object);
    if (Flag(body, kActorBodyFlagIsContactingWall))
    {
        const CastHit& ground = body->contacts[0];
        const CastHit& wall = body->contacts[1];
        float scale = self->fixedSpeedScale;
        if (wall.body)
        {
            const float mass = hkpRigidBody_getMass(HavokEntity_Motion(wall.body));
            if (mass > self->highMass)
                scale = self->highMassSpeedScale;
            else if (mass > self->lowMass)
                scale = Math_Remap(mass, self->lowMass, self->highMass, self->lowMassSpeedScale, self->highMassSpeedScale);
        }
        auto* const pushed = wall.isHit ? static_cast<Entity*>(wall.entity) : nullptr;
        const void* const stoodOn = ground.isHit ? ground.entity : nullptr;
        if (pushed && pushed != stoodOn)
        {
            StateEntityMessage message;
            WorldMessage_Init(&message, kVehicleMsgAvatarBeingPushed);
            message.entity = body->entity;
            Send(pushed, &message);
        }
        body->speedScale = scale;
    }
    if (StepFlip(self, &self->interactions) || self->runTime < 0.0f)
        return;
    if (actorState_IsRunningIntoWall(self, self->startedStill))
    {
        self->offWallTime = 0.0f;
        return;
    }
    self->offWallTime += entity->frameTime;
    if (self->offWallTime >= kOffTheWall)
        self->nextState = self->offWallState;
}

// 0x8246B6B8
const ObjectClass* EntityStatePush_GetClass()
{
    static const ActorPartClass objectClass = {{entityStatePush_GetSize, entityStatePush_Init, entityStatePush_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStatePush_Step,
                                               entityStatePush_LateStep};
    return &objectClass;
}

namespace
{
constexpr int32_t kStateCoast = 20;
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};
constexpr Vec4 kDown{0.0f, -1.0f, 0.0f, 0.0f};

struct EntityStateRolling : ActorState
{
    int32_t phase; // 0x60, 1 starting, 2 rolling, 3 stopping
    const EntityAnimEntry* intoAnimation;  // 0x64, "into"
    const EntityAnimEntry* rollAnimation;  // 0x68
    const EntityAnimEntry* outOfAnimation; // 0x6C, "outof"
    int32_t afterState;            // 0x70, the state after it
    float moveForce;               // 0x74, the force that moves it, as are the ones to stopForce times its mass
    float rollTorque;              // 0x78, the torque that rolls it
    float downForce;               // 0x7C, a force down
    float reverseForce;            // 0x80, the force against its going back
    float swingForce;              // 0x84, the one that swings it round
    float stopForce;               // 0x88, the one that stops it, 0 to coast after half a second
    float maxSpin;                 // 0x8C, how fast it may spin, 0 for any
    int32_t unk90;                 // 0x90
    int32_t rollsInAir;            // 0x94, set, it's rolled in the air too
    int32_t lagAddsTorque;         // 0x98, set, speedLag adds to rollTorque
    int32_t swingsInAir;           // 0x9C, set, it's swung round in the air too
    int32_t noDownForceOnFloor;    // 0xA0, set, nothing holds it down on the floor
    int32_t swingsOnlyWhenHeading; // 0xA4, set, it's only swung round while it heads somewhere
    float hopImpulse;              // 0xA8, the impulse of a hop
    int32_t hopOdds;               // 0xAC, one step in this many and one hops, 0 for none
    uint8_t unkB0[4];
    float offFloorGrace;     // 0xB4, how long off the floor counts as on it
    float offFloorGraceLeft; // 0xB8, what's left of that
    float coastDelay;        // 0xBC, how long until it coasts
    uint8_t unkC0[4];
    float speedLag;    // 0xC4, how far it has been behind its top speed, added up
    uint8_t unkC8[8];
    float turnTorque;  // 0xD0, the torque that turns it over
    float levelTorque; // 0xD4, and the one that lays it level
    StateCallout waterState; // 0xD8
};
struct EntityStateRollingParams : ActorStateParams
{
    float hopImpulse; // 0xA8
    int32_t hopOdds;  // 0xAC
    float moveForce;  // 0xB0
    float rollTorque; // 0xB4
    int32_t unkB8;
    int32_t rollsInAir;            // 0xBC
    int32_t lagAddsTorque;         // 0xC0
    float maxSpin;                 // 0xC4
    float downForce;               // 0xC8
    int32_t noDownForceOnFloor;    // 0xCC
    float offFloorGrace;           // 0xD0
    float turnTorque;              // 0xD4
    float levelTorque;             // 0xD8
    float reverseForce;            // 0xDC
    float swingForce;              // 0xE0
    int32_t swingsInAir;           // 0xE4
    int32_t swingsOnlyWhenHeading; // 0xE8
    float stopForce;               // 0xEC
    StateCalloutParams waterState; // 0xF0
};
static_assert(sizeof(EntityStateRollingParams) == 0x174);

// No longer than the most a force or torque may be.
Vec4 Capped(const Vec4& v)
{
    constexpr float kMost = 10000000.0f; // flt_82109D14
    return Length3(v) > kMost ? Times(Vec3_Normalize(v), kMost) : v;
}
Vec4 Flat(const Vec4& v)
{
    return Vec4{v.x, 0.0f, v.z, v.w};
}
} // namespace

// 0x8246CA58. The Xbox gives its own 228 bytes.
void entityStateRolling_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateRolling);
    sizes->paramsSize = sizeof(EntityStateRollingParams);
}

// 0x8246CAE0
int32_t entityStateRolling_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateRolling*>(object);
    const auto* const own = static_cast<const EntityStateRollingParams*>(params);
    ActorBody* const body = self->body;
    const Entity* const entity = body->entity;
    if (body->physicsKind != 1)
        return 0;
    const float mass = entity->mass;
    self->moveForce = own->moveForce * mass;
    self->rollTorque = own->rollTorque * mass;
    self->downForce = own->downForce * mass;
    self->reverseForce = own->reverseForce * mass;
    self->swingForce = own->swingForce * mass;
    self->stopForce = own->stopForce * mass;
    self->hopImpulse = own->hopImpulse * mass;
    self->hopOdds = own->hopOdds;
    self->offFloorGrace = own->offFloorGrace;
    self->offFloorGraceLeft = 0.0f;
    self->speedLag = 0.0f;
    self->maxSpin = own->maxSpin;
    self->turnTorque = own->turnTorque;
    self->levelTorque = own->levelTorque;
    self->rollsInAir = own->rollsInAir;
    self->unk90 = own->unkB8;
    self->lagAddsTorque = own->lagAddsTorque;
    self->swingsInAir = own->swingsInAir;
    self->noDownForceOnFloor = own->noDownForceOnFloor;
    self->swingsOnlyWhenHeading = own->swingsOnlyWhenHeading;
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->afterState = 0;
    self->coastDelay = 0.5f;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    const char* const name = body->stateEntry->animationName;
    if (name[0])
    {
        char whole[0x40];
        self->rollAnimation = FindAnimation(body, name);
        String_Printf(whole, sizeof(whole), "%sinto", name);
        self->intoAnimation = FindAnimation(body, whole);
        String_Printf(whole, sizeof(whole), "%soutof", name);
        self->outOfAnimation = FindAnimation(body, whole);
    }
    self->phase = 2;
    SetFlag(body, kActorBodyFlagPushAgainstContactAvatars);
    SetFlag(body, kActorBodyFlagIsRolling);
    return 1;
}

// 0x8246CD20
void entityStateRolling_Destroy(Object* object)
{
    ActorBody* const body = static_cast<ActorState*>(object)->body;
    ClearFlag(body, kActorBodyFlagPushAgainstContactAvatars);
    ClearFlag(body, kActorBodyFlagIsRolling);
}

// 0x8246CD48
void entityStateRolling_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateRolling*>(object);
    self->runTime += entity->frameTime;
    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    if (self->phase == 1)
    {
        if (AnimationDone(entity))
        {
            Entity_PlayAnimEntry(body->entity, self->rollAnimation);
            self->phase = 2;
        }
    }
    else if (self->phase == 3 && AnimationDone(entity))
    {
        self->nextState = self->afterState;
        return;
    }
    if (self->coastDelay != 0.0f)
        self->coastDelay = CountDown(self->coastDelay, entity->frameTime);
    if (self->offFloorGraceLeft != 0.0f)
        self->offFloorGraceLeft = CountDown(self->offFloorGraceLeft, entity->frameTime);
    if (self->stopForce == 0.0f)
    {
        if (!StickIdle(pad, entity))
        {
            self->coastDelay = 0.5f;
        }
        else if (self->coastDelay == 0.0f)
        {
            self->nextState = kStateCoast;
            return;
        }
    }
    actorBody_MoveByStick(body, pad, 1.0f, 0, 0, 0, 1, 0.0f, 0);
}

// 0x8246D0F8. Moves it the way it heads, with a hop now and then.
void entityStateRolling_MoveAndHop(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    if (!entity->rigidBody)
        return;
    const Vec4 force = Capped(Times(Vec3_Normalize(TargetVelocity(body)), self->moveForce));
    HavokRigidBody_ApplyForce(entity->rigidBody, entity->frameTime, &force);
    const float hopChance = 1.0f / static_cast<float>(self->hopOdds + 1);
    if (self->hopOdds && Random() < Frame_ShareOver(hopChance, entity->frameTime))
    {
        const Vec4 impulse = Times(kUp, self->hopImpulse);
        hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
    }
}

// 0x8246D310. Rolls it that way.
void entityStateRolling_ApplyRollTorque(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    if (!entity->rigidBody)
        return;
    Vec4 torque = Times(Vec3_Cross(Vec3_Normalize(TargetVelocity(body)), kDown), self->rollTorque);
    if (self->lagAddsTorque)
        torque = Times(torque, self->speedLag * 0.25f + 1.0f);
    torque = Capped(torque);
    HavokRigidBody_ApplyTorque(entity->rigidBody, entity->frameTime, &torque);
}

// 0x8246D4B8. Holds it down.
void entityStateRolling_ApplyDownForce(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    if (!entity->rigidBody)
        return;
    const Vec4 force = Capped(Times(kDown, self->downForce));
    HavokRigidBody_ApplyForce(entity->rigidBody, entity->frameTime, &force);
}

// 0x8246D590. Slows it while it goes the other way.
void entityStateRolling_ApplyReverseForce(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    const Vec4 velocity = Flat(HavokRigidBody_LinearVelocity(entity->rigidBody));
    const float cosine = Dot(Vec3_Normalize(velocity), Vec3_Normalize(Flat(TargetVelocity(body))));
    if (cosine >= 0.0f)
        return;
    Vec4 force = Times(velocity, Math_PolynomialSin(Math_Acos(cosine)));
    if (Dot(force, velocity) > 0.0f)
        force = Times(force, -1.0f);
    force = Capped(Times(force, self->reverseForce));
    HavokRigidBody_ApplyForce(entity->rigidBody, entity->frameTime, &force);
}

// 0x8246D7A0. Swings the way it goes round to the way it heads, harder the further off that is.
void entityStateRolling_ApplySwingForce(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    const Vec4 target = TargetVelocity(body);
    if (self->swingsOnlyWhenHeading && target.x == 0.0f && target.y == 0.0f && target.z == 0.0f)
        return;
    const Vec4 velocity = Flat(HavokRigidBody_LinearVelocity(entity->rigidBody));
    const Vec4 wanted = Vec3_Normalize(Flat(target));
    const float angle = Math_Acos(Dot(wanted, Vec3_Normalize(velocity)));
    const Vec4 axis = Dot(wanted, Vec3_Cross(velocity, kUp)) <= 0.0f ? kDown : kUp;
    const float amount = Math_Remap(angle, 0.0f, kPi, 0.0f, 2.0f) * self->swingForce;
    const Vec4 force = Capped(Times(Vec3_Cross(velocity, axis), amount));
    HavokRigidBody_ApplyForce(entity->rigidBody, entity->frameTime, &force);
}

// 0x8246D9E8. Keeps its spin down, and stops it while it heads nowhere.
void entityStateRolling_LimitSpinAndStop(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    void* const havok = entity->rigidBody;
    if (!havok)
        return;
    if (self->maxSpin != 0.0f)
    {
        const Vec4 spin = HavokRigidBody_AngularVelocity(havok);
        if (Length3(spin) > self->maxSpin)
        {
            const Vec4 slower = Times(Vec3_Normalize(spin), self->maxSpin);
            hkpRigidBody_setAngularVelocity(havok, &slower);
        }
    }
    if (self->stopForce != 0.0f && body->targetVelocity[0] == 0.0f && body->targetVelocity[1] == 0.0f && body->targetVelocity[2] == 0.0f)
    {
        const Vec4 force = Capped(Times(HavokRigidBody_LinearVelocity(havok), -self->stopForce));
        HavokRigidBody_ApplyForce(havok, entity->frameTime, &force);
    }
}

// 0x8246DBD0. Turns its axle square to the way it heads, and level.
void entityStateRolling_AlignAxle(ActorState* state, ActorBody* body)
{
    const auto* const self = static_cast<const EntityStateRolling*>(state);
    Entity* const entity = body->entity;
    void* const havok = entity->rigidBody;
    Vec4 axle;
    Entity_GetSideAxis(entity, &axle);
    const Vec4 way = Vec3_Normalize(HavokRigidBody_LinearVelocity(havok));
    const Vec4 wanted = Vec3_Normalize(TargetVelocity(body));
    const Vec4 level = Vec3_Normalize(Flat(wanted));
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(havok));

    const float turn = self->turnTorque * mass * Dot(wanted, way);
    const Vec4 turning = Capped(Times(kUp, Dot(axle, way) >= 0.0f ? -turn : turn));
    const float lay = self->levelTorque * mass * Dot(Vec3_Cross(kUp, level), axle);
    const Vec4 laying = Capped(Times(level, Dot(kUp, axle) >= 0.0f ? -lay : lay));
    HavokRigidBody_ApplyTorque(havok, entity->frameTime, &turning);
    HavokRigidBody_ApplyTorque(havok, entity->frameTime, &laying);
}

// 0x8246CF00
void entityStateRolling_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateRolling*>(object);
    const bool onFloor = Flag(body, kActorBodyFlagIsOnTheFloor);
    const bool forced = entity->isProbeInWater != 0;
    if (Flag(entity->body, kActorBodyFlagHitByBootInBox))
        return;
    if (onFloor)
        self->offFloorGraceLeft = self->offFloorGrace;
    else if (entity->rigidBody && !hkpEntity_IsActive(entity->rigidBody))
        hkpEntity_Activate(entity->rigidBody);
    if (self->lagAddsTorque)
    {
        const float behind = TopSpeed(body) - Length3(entity->velocity);
        self->speedLag = behind > 0.0f ? self->speedLag + behind * entity->frameTime : 0.0f;
    }
    if (onFloor || self->offFloorGraceLeft != 0.0f || forced)
    {
        entityStateRolling_MoveAndHop(self, body);
        entityStateRolling_ApplyRollTorque(self, body);
        entityStateRolling_ApplyReverseForce(self, body);
        entityStateRolling_ApplySwingForce(self, body);
        Entity_LimitBodySpeed(entity);
        if (!self->noDownForceOnFloor && !forced)
            entityStateRolling_ApplyDownForce(self, body);
    }
    else
    {
        if (self->rollsInAir)
            entityStateRolling_ApplyRollTorque(self, body);
        if (self->swingsInAir)
            entityStateRolling_ApplySwingForce(self, body);
    }
    if (!onFloor && !forced)
        entityStateRolling_ApplyDownForce(self, body);
    entityStateRolling_LimitSpinAndStop(self, body);
    entityStateRolling_AlignAxle(self, body);
}

// 0x8246CA70
const ObjectClass* EntityStateRolling_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateRolling_GetSize, entityStateRolling_Init,
                                                entityStateRolling_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateRolling_Step,
                                               entityStateRolling_LateStep};
    return &objectClass;
}

namespace
{
constexpr int32_t kPinballCharges = 1;
constexpr int32_t kPinballBumps = 2;
constexpr int32_t kPinballEnds = 3;
constexpr float kPinballDegrees = 0.017453292f;

struct EntityStatePinballBumper : ActorState
{
    AssetId bumpCue;      // 0x60, the cue as it bumps something
    InlineArray contacts; // 0x64, copies of the CollisionContacts its entity had while bumping
    float minBumpAngle;   // 0x78, the least angle something is bumped off at, in degrees
    float maxBumpAngle;   // 0x7C, and the most
    float chargeTime;     // 0x80, how long it charges
    float chargeTimeLeft; // 0x84, what's left of that
    float bumpTime;       // 0x88, how long it bumps
    float bumpTimeLeft;   // 0x8C, what's left of that
    float bumpStrength;   // 0x90, how hard it bumps
    float unk94;          // 0x94
    ChargeUpEffect* chargeEffect; // 0x98, the effect it charges with
    float chargeEffectScale;      // 0x9C, that one's scale
    int32_t phase;                // 0xA0, the phase
    int32_t bumpAnimationPlayed;  // 0xA4, set once bumpAnimation has been played
    const EntityAnimEntry* chargeAnimation; // 0xA8, its animation as it charges
    const EntityAnimEntry* bumpAnimation;   // 0xAC, as it bumps
    const EntityAnimEntry* afterAnimation;  // 0xB0, and after
};
struct EntityStatePinballBumperParams : ActorStateParams
{
    struct Kind
    {
        float minBumpAngle;           // 0x00
        float maxBumpAngle;           // 0x04
        float chargeTime;             // 0x08
        float chargeEffectExtraScale; // 0x0C
        float bumpTime;               // 0x10
        float bumpStrength;           // 0x14
        float unk18;
    };
    Kind kinds[5];              // 0xA8, per kind of body
    AssetId bumpCue;            // 0x134
    char chargeAnimation[0x40]; // 0x138
    char bumpAnimation[0x40];   // 0x178
    char afterAnimation[0x40];  // 0x1B8
};
static_assert(sizeof(EntityStatePinballBumperParams) == 0x1F8);
} // namespace

// 0x8246A7F0. The Xbox gives its own 180 bytes.
void entityStatePinballBumper_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStatePinballBumper);
    sizes->paramsSize = sizeof(EntityStatePinballBumperParams);
}

// 0x8246B5B0
void entityStatePinballBumper_SetPhase(EntityStatePinballBumper* self, int32_t phase)
{
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->phase = phase;
    const EntityAnimEntry* animation = nullptr;
    if (phase == kPinballCharges)
    {
        self->chargeEffect = new ChargeUpEffect(entity->world, entity, self->chargeEffectScale);
        self->chargeTimeLeft = self->chargeTime;
        animation = self->chargeAnimation;
    }
    else if (phase == kPinballBumps)
    {
        if (self->chargeEffect)
        {
            self->chargeEffect->isStopped = 1;
            self->chargeEffect = nullptr;
        }
        ++entity->keyframedCount;
        self->bumpTimeLeft = self->bumpTime;
        if (self->bumpAnimation && !self->bumpAnimationPlayed)
        {
            animation = self->bumpAnimation;
            self->bumpAnimationPlayed = 1;
        }
    }
    else if (phase == kPinballEnds)
    {
        animation = self->afterAnimation;
    }
    if (animation)
        Entity_PlayAnimEntry(entity, animation);
}

// 0x8246A878
int32_t entityStatePinballBumper_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStatePinballBumper*>(object);
    const auto* const own = static_cast<const EntityStatePinballBumperParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    constexpr uint32_t kContacts = 16;

    const EntityStatePinballBumperParams::Kind& kind = own->kinds[actorBody_GetSizeIndex(body)];
    self->minBumpAngle = kind.minBumpAngle;
    self->maxBumpAngle = kind.maxBumpAngle;
    self->chargeTime = kind.chargeTime;
    self->chargeEffectScale = entity->modelScale * body->radius * entity->scaleZ + kind.chargeEffectExtraScale;
    self->bumpTime = kind.bumpTime;
    self->bumpStrength = kind.bumpStrength;
    self->unk94 = kind.unk18;
    self->bumpCue = own->bumpCue;
    self->chargeAnimation = FindAnimation(body, own->chargeAnimation);
    self->bumpAnimation = FindAnimation(body, own->bumpAnimation);
    self->afterAnimation = FindAnimation(body, own->afterAnimation);
    self->bumpAnimationPlayed = 0;
    InlineArray_Init(&self->contacts, sizeof(CollisionContact), kContacts, 0);

    float angles[3] = {0.0f, Facing(entity), 0.0f};
    body->mover->goalRotation = Quat_Normalize(Quat_FromEuler(angles));
    body->mover->hasGoalRotation = 1;
    entityStatePinballBumper_SetPhase(self, kPinballCharges);
    return 1;
}

// 0x8246AE48
void entityStatePinballBumper_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStatePinballBumper*>(object);
    Entity* const entity = self->body->entity;
    if (entity->keyframedCount)
        --entity->keyframedCount;
    if (self->chargeEffect)
    {
        self->chargeEffect->isStopped = 1;
        self->chargeEffect = nullptr;
    }
    InlineArray_Free(&self->contacts);
    if (entity->body->mover)
        entity->body->mover->hasGoalRotation = 0;
}

// 0x8246B1B0
void entityStatePinballBumper_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStatePinballBumper*>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kMsgActorFindAttackReaction)
    {
        auto* const ask = static_cast<AttackReactionMessage*>(message);
        if (self->phase == kPinballBumps && self->body->entity == ask->asker && !ask->source->isThrowContact)
        {
            ask->isAnswered = 1;
            ask->reaction = 0;
        }
    }
    else if (type == kObjMsgSceneAvatarRemoved)
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        auto* contact = InlineArray_Begin<CollisionContact>(self->contacts);
        while (contact != InlineArray_End<CollisionContact>(self->contacts))
        {
            if (contact->otherEntity == removed)
                InlineArray_RemoveUnordered(&self->contacts, contact);
            else
                ++contact;
        }
    }
    actorState_HandleMessage(object, message);
}

// 0x8246AEC8
void entityStatePinballBumper_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStatePinballBumper*>(object);
    Entity* const own = body->entity;
    if (self->phase == kPinballCharges)
    {
        if ((!self->chargeAnimation || AnimationDone(entity)) && self->bumpAnimation && !self->bumpAnimationPlayed)
        {
            Entity_PlayAnimEntry(own, self->bumpAnimation);
            self->bumpAnimationPlayed = 1;
        }
        if (self->chargeTimeLeft != 0.0f)
        {
            self->chargeTimeLeft = CountDown(self->chargeTimeLeft, own->frameTime);
            if (self->chargeTimeLeft == 0.0f)
                entityStatePinballBumper_SetPhase(self, kPinballBumps);
        }
    }
    else if (self->phase == kPinballBumps)
    {
        const InlineArray& contacts = own->collisionInfo.contacts;
        for (auto* it = InlineArray_Begin<CollisionContact>(contacts); it < InlineArray_End<CollisionContact>(contacts);
             ++it)
            *static_cast<CollisionContact*>(InlineArray_Push(&self->contacts)) = *it;
        if (self->bumpTimeLeft != 0.0f)
        {
            self->bumpTimeLeft = CountDown(self->bumpTimeLeft, own->frameTime);
            if (self->bumpTimeLeft == 0.0f)
                entityStatePinballBumper_SetPhase(self, kPinballEnds);
        }
    }
    else if (self->phase == kPinballEnds && self->afterAnimation && AnimationDone(entity))
    {
        self->nextState = actorState_GetStandState(body);
    }
}

// 0x8246B270. Bumps the other away from the normal, turned up by the angle when it has a body.
void entityStatePinballBumper_BumpEntity(EntityStatePinballBumper* self, ActorBody* body, Entity* other,
                                           const Vec4* normal, float speed, float strength, float angle)
{
    if (void* const havok = other->rigidBody)
    {
        constexpr uint8_t kMotionKeyframed = 6;
        constexpr uint8_t kMotionFixed = 7;
        const uint8_t motion = HavokEntity_MotionType(havok);
        if (motion == kMotionFixed || motion == kMotionKeyframed)
            return;
        const Vec4 away = Vec3_Normalize(Times(*normal, -1.0f));
        const Vec4 axis = Vec3_Normalize(Vec3_Cross(away, kUp));
        float s;
        float c;
        Math_SinCos(angle * 0.5f, &s, &c);
        const Vec4 up = Quat_Rotate(Vec4{axis.x * s, axis.y * s, axis.z * s, c}, away);
        const float scale = Math_Remap(speed, 5.0f, 40.0f, 0.35f, 1.0f) * other->mass * strength;
        const Vec4 impulse = Times(up, scale);
        hkpRigidBody_applyLinearImpulse(havok, &impulse);
    }
    else
    {
        WorldMessageApplyVelocity message;
        WorldMessage_Init(&message, kObjMsgBanjoActorApplyVelocityAccumulator);
        message.velocity = Times(Vec3_Normalize(Flat(Times(*normal, -1.0f))), strength);
        message.wearsOff = 1;
        message.source = body->entity;
        message.wasTaken = 0;
        Send(other, &message);
    }
    if (self->bumpCue)
        avatar_PlaySlotSound(body->entity, 1, &self->bumpCue, nullptr, nullptr, 0);
}

// 0x8246B0D8
void entityStatePinballBumper_LateStep(Object* object, ActorBody* body, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStatePinballBumper*>(object);
    while (InlineArray_Begin<CollisionContact>(self->contacts) != InlineArray_End<CollisionContact>(self->contacts))
    {
        auto* const contact = InlineArray_Begin<CollisionContact>(self->contacts);
        const float angle = (self->minBumpAngle + (self->maxBumpAngle - self->minBumpAngle) * Random()) * kPinballDegrees;
        entityStatePinballBumper_BumpEntity(self, body, static_cast<Entity*>(contact->otherEntity), &contact->normal,
                                              contact->impulse, self->bumpStrength, angle);
        InlineArray_RemoveUnordered(&self->contacts, contact);
    }
}

// 0x8246A808
const ObjectClass* EntityStatePinballBumper_GetClass()
{
    static const ActorPartClass objectClass = {{entityStatePinballBumper_GetSize, entityStatePinballBumper_Init,
                                                entityStatePinballBumper_Destroy,
                                                entityStatePinballBumper_HandleMessage, nullptr},
                                               entityStatePinballBumper_Step,
                                               entityStatePinballBumper_LateStep};
    return &objectClass;
}
