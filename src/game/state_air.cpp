#include "game/state_air.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <new>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/actor_body_rigid.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatar_queries.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/object_grid.h"
#include "game/player_stats.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_join.h"
#include "game/vehicle_placement.h"
#include "game/world_effects.h"

using namespace actor_state;

namespace
{
constexpr int32_t kActionMemoryClass = 41; // HK_MEMORY_CLASS_ACTION
constexpr int32_t kStateFly = 61;
constexpr int32_t kStateLedgeGrab = 92;

void SetTarget(ActorBody* body, const Vec4& velocity) // its targetVelocity
{
    body->targetVelocity[0] = velocity.x;
    body->targetVelocity[1] = velocity.y;
    body->targetVelocity[2] = velocity.z;
}

// Plays its first slot's animation the slower the more the world's gravity is scaled.
void SlowByGravity(Entity* entity)
{
    const float gravity = entity->world->gravityScale;
    if (gravity != 1.0f && gravity != 0.0f)
        Actor_SetAnimSlotDuration(entity, 0, Actor_GetAnimSlotDuration(entity, 0) / gravity);
}

struct EntityStateFall : ActorState
{
    float minVelocityYBefore;        // 0x60, the body's minVelocityY from before
    float speedScaleBefore;          // 0x64, and its speedScale
    int32_t landState;               // 0x68, the state landing changes to
    int32_t aliveLandState;          // 0x6C, and the one while its health lasts
    int32_t bounceState;             // 0x70, the one it bounces with
    StateCallout waterState;         // 0x74
    int32_t slideState;              // 0x80, the one the stick changes to as it lands
    StateFlagButtons flagPressState; // 0x84
    int32_t climbsPoles;             // 0x90, the climb pole's
    int32_t grabsLedges;             // 0x94, set, it grabs ledges
    StateInteractions interactions;  // 0x98
};
struct EntityStateFallParams : ActorStateParams
{
    char landState[0x40];                  // 0xA8
    char aliveLandState[0x40];             // 0xE8
    char callout[0x40];                    // 0x128, a callout
    float accelerationScale;               // 0x168, how much its acceleration is scaled
    float speedFactor;                     // 0x16C, how much of stat 1 its speed is
    float minVelocityY;                    // 0x170, below 0, the body's
    int32_t ignoresLedges;                 // 0x174, set, it grabs no ledges
    char bounceState[0x40];                // 0x178
    int32_t climbsPoles;                   // 0x1B8
    StateCalloutParams waterState;         // 0x1BC
    char slideState[0x40];                 // 0x240
    StateFlagButtonsParams flagPressState; // 0x280
    StateInteractionsParams interactions;  // 0x304
    uint8_t unk410[4];
};
static_assert(sizeof(EntityStateFallParams) == 0x414);
} // namespace

// 0x8245EF28. The Xbox gives its own 196 bytes.
void entityStateFall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFall);
    sizes->paramsSize = sizeof(EntityStateFallParams);
}

// 0x8245EFB0
int32_t entityStateFall_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFall*>(object);
    const auto* const own = static_cast<const EntityStateFallParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->landState = StateByName(own->landState);
    self->aliveLandState = StateByName(own->aliveLandState);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->bounceState = StateByName(own->bounceState);
    self->slideState = StateByName(own->slideState);
    StateFlagButtons_ReadParams(&self->flagPressState, &own->flagPressState);
    self->climbsPoles = own->climbsPoles;
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    if (!own->ignoresLedges)
        self->grabsLedges = body->states.states && actorBody_FindState(&body->states, kStateLedgeGrab);
    SetFlag(body, kActorBodyFlagIsFalling);
    if (body->capsule)
        body->capsule->flags |= 0x10u;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PushAcceleration(body, own->accelerationScale);
    self->speedScaleBefore = body->speedScale;
    body->speedScale = Entity_GetStat(entity, 1) / TopSpeed(body) * own->speedFactor;
    self->minVelocityYBefore = body->minVelocityY;
    if (own->minVelocityY < 0.0f)
        body->minVelocityY = own->minVelocityY;
    if (const int32_t callout = AvatarCallout_FindId(own->callout))
        Entity_RunCallouts(entity, callout, nullptr);
    SlowByGravity(entity);
    return 1;
}

// 0x8245F230
void entityStateFall_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateFall*>(object);
    ActorBody* const body = self->body;
    AudioEmitter_Release(&body->entity->soundSlots[1].handle, true, 0);
    ClearFlag(body, kActorBodyFlagIsFalling);
    if (body->capsule)
        body->capsule->flags &= ~0x10u;
    body->speedScale = self->speedScaleBefore;
    body->minVelocityY = self->minVelocityYBefore;
    PopAcceleration(body);
}

// 0x8245F2D0
void entityStateFall_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateFall*>(object);
    self->runTime += entity->frameTime;
    float angle;
    float amount;
    actorBody_GetStickAngleAndAmount(body, pad, &angle, &amount);
    Vec4 velocity{};
    if (amount > 0.0f)
    {
        body->rootMotionAngles[1] = angle;
        velocity = Vector3_MoveAlongAngles(Vec4{}, 0.0f, angle, body->entity->scaleZ * (TopSpeed(body) * amount));
    }
    SetTarget(body, velocity);
    actorBody_StandUpright(body);
    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    if (!Flag(body, kActorBodyFlagIsOnTheFloor))
    {
        if (actorState_UpdateInteractions(entity, self, pad, &self->interactions) || actorState_ChangeOnReachingClimbPole(self, &self->climbsPoles))
            return;
        if (actorState_ChangeOnPressUnlessFlagged(self, pad, &self->flagPressState) && body->buddy && body->buddy->phase)
            actorBody_StopBuddy(body);
        return;
    }

    const float from = body->fallStartPosition[1];
    const Vec4& position = body->entity->position;
    body->fallStartPosition[0] = position.x;
    body->fallStartPosition[1] = position.y;
    body->fallStartPosition[2] = position.z;
    if (actorState_ChangeOnSliding(self, &self->slideState, 0) || actorState_BounceOffFloor(self, &self->bounceState))
        return;
    const Vec4 still{};
    Actor_SetVelocity(body, &still, false);
    SetTarget(body, still);
    if (!self->landState)
    {
        self->nextState = actorState_GetStandState(body);
        return;
    }
    const float damage =
        Math_Remap(from - entity->position.y, Entity_GetStat(entity, 26), Entity_GetStat(entity, 27),
                   Entity_GetStat(entity, 28), Entity_GetStat(entity, 29));
    if (damage > 0.0f)
        actorBody_TakeDamage(body, damage);
    WorldMessage message{};
    WorldMessage_Init(&message, kMsgActorFallCrashLand);
    Send(entity, &message);
    self->nextState = self->aliveLandState && body->health > 0.0f ? self->aliveLandState : self->landState;
}

// 0x8245F610
void entityStateFall_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateFall*>(object);
    if (!StepFlip(self, &self->interactions) && self->grabsLedges)
        actorState_ChangeOnReachingLedge(self);
}

// 0x8245EF40
const ObjectClass* EntityStateFall_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFall_GetSize, entityStateFall_Init,
                                                entityStateFall_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateFall_Step,
                                               entityStateFall_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateFlip : ActorState
{
    int32_t afterState;             // 0x60, the state after it
    int32_t activeFlag;             // 0x64, a flag it sets
    float breakOutTime;             // 0x68, when in its animation the stick ends it
    float flipTime;                 // 0x6C, when it flips what's in reach
    float flipDistance;             // 0x70, how far ahead that is looked for
    float flipHeight;               // 0x74, how high up
    float flipRadius;               // 0x78, how far round there
    float maxStickAmount;           // 0x7C, the most the stick steers it
    StateCallout waterState;        // 0x80
    StateOnFloor onFloorState;    // 0x8C
    StateInteractions interactions; // 0x98
    GravityGunBeam* beam;           // 0xC4, the beam to what it flips
    void* flippedBody;              // 0xC8, that's body
    Vec4 beamEnd;                   // 0xD0, where the beam ends
    float beamTimeLeft;             // 0xE0, how long it yet lasts
};
struct EntityStateFlipParams : ActorStateParams
{
    char afterState[0x40];                // 0xA8
    char activeFlag[0x40];                // 0xE8
    float flipTime;                       // 0x128
    float breakOutTime;                   // 0x12C
    float flipDistance;                   // 0x130
    float flipHeight;                     // 0x134
    float flipRadius;                     // 0x138
    float turnScale;                      // 0x13C, how much its turning is scaled
    float maxStickAmount;                 // 0x140
    StateCalloutParams waterState;        // 0x144
    char onFloorState[0x40];             // 0x1C8
    int32_t onFloorIgnoresMovable;       // 0x208
    int32_t onFloorIgnoresTarget;        // 0x20C
    StateInteractionsParams interactions; // 0x210
    uint8_t unk31C[4];
};
static_assert(sizeof(EntityStateFlipParams) == 0x320);

void EndBeam(EntityStateFlip* self)
{
    GravityGunBeam_Stop(self->beam);
    self->beam = nullptr;
}

void AimBeam(const EntityStateFlip* self)
{
    self->beam->hasFixedEnd = 1;
    self->beam->fixedEnd = self->beamEnd;
}
} // namespace

// 0x8245F680. The Xbox gives its own 240 bytes.
void entityStateFlip_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFlip);
    sizes->paramsSize = sizeof(EntityStateFlipParams);
}

// 0x8245F708
int32_t entityStateFlip_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFlip*>(object);
    const auto* const own = static_cast<const EntityStateFlipParams*>(params);
    ActorBody* const body = self->body;
    self->afterState = StateByName(own->afterState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->flipTime = own->flipTime;
    self->breakOutTime = own->breakOutTime;
    self->flipDistance = own->flipDistance;
    self->flipHeight = own->flipHeight;
    self->flipRadius = own->flipRadius;
    self->maxStickAmount = own->maxStickAmount;
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    PushTurnRecords(body);
    actorBody_ScaleTurnRecords(body, own->turnScale);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    return 1;
}

// 0x8245F8B0
void entityStateFlip_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateFlip*>(object);
    ActorBody* const body = self->body;
    PopTurnRecords(body);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (self->beam)
        EndBeam(self);
}

// 0x8245F938
void entityStateFlip_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateFlip*>(object);
    self->runTime += entity->frameTime;
    actorBody_MoveByStick(body, pad, self->maxStickAmount, 0, 0, 0, 0, 0.0f, 0);
    if (self->beam)
    {
        if (self->beamTimeLeft != 0.0f)
            self->beamTimeLeft = CountDown(self->beamTimeLeft, entity->frameTime);
        if (self->beamTimeLeft == 0.0f)
            EndBeam(self);
        else
            AimBeam(self);
    }
    if (!self->noGravity)
    {
        if (actorState_ChangeOnEnteringWater(self, &self->waterState))
            return;
    }
    else if (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState))
    {
        return;
    }
    if (actorState_UpdateInteractions(entity, self, pad, &self->interactions))
        return;
    const Animation* const animation = PrimaryAnimation(entity);
    if ((Actor_GetPrimaryAnimTime(entity) >= self->breakOutTime && !StickIdle(pad, entity)) || !animation ||
        Animation_IsFinished(animation))
        self->nextState = self->afterState;
}

// 0x8245FAF0
void entityStateFlip_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateFlip*>(object);
    if (PrimaryCrossed(entity, self->flipTime))
        Entity_FlipInReach(entity, self->flipDistance, self->flipHeight, self->flipRadius, 0);
    const bool over = Actor_GetPrimaryAnimTime(entity) >= self->breakOutTime;
    StepFlip(self, &self->interactions);
    if (!over && self->flippedBody)
        self->beamEnd = HavokEntity_CenterOfMass(self->flippedBody);
}

// 0x8245FBB8
void entityStateFlip_HandleMessage(Object* object, void* message)
{
    struct FlippingMessage : WorldMessage // objMsgId_Avatar_Flipping
    {
        void* body; // 0x04, the body
    };
    struct RemovedMessage : WorldMessage // objMsgId_Scene_RigidBodyRemoved
    {
        void* unk04;
        void* body; // 0x08, the body, or null for any
    };
    auto* const self = static_cast<EntityStateFlip*>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kMsgAvatarFlipping)
    {
        if (!self->beam)
        {
            self->flippedBody = static_cast<const FlippingMessage*>(message)->body;
            self->beamEnd = HavokEntity_CenterOfMass(self->flippedBody);
            Entity* const entity = self->body->entity;
            self->beam = new GravityGunBeam(entity->world, entity, nullptr, 0, 1, 0, true, nullptr, false);
            AimBeam(self);
            self->beamTimeLeft = 0.40000001f;
        }
    }
    else if (type == kObjMsgSceneRigidBodyRemoved && self->flippedBody)
    {
        const void* const removed = static_cast<const RemovedMessage*>(message)->body;
        if (!removed || removed == self->flippedBody)
            self->flippedBody = nullptr;
    }
    actorState_HandleMessage(object, message);
}

// 0x8245F698
const ObjectClass* EntityStateFlip_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFlip_GetSize, entityStateFlip_Init,
                                                entityStateFlip_Destroy, entityStateFlip_HandleMessage, nullptr},
                                               entityStateFlip_Step,
                                               entityStateFlip_LateStep};
    return &objectClass;
}

namespace
{
constexpr int32_t kFlyLevel = 32;
constexpr int32_t kFlyLow = 33;
constexpr int32_t kFlySteep = 34;

struct EntityStateFly : ActorState
{
    int32_t phase;                         // 0x60, which of the three it plays, by the constants above
    const EntityAnimEntry* levelAnimation; // 0x64, level
    const EntityAnimEntry* steepAnimation; // 0x68, steep
    const EntityAnimEntry* lowAnimation;   // 0x6C, near the ground
    float lowHeight;                       // 0x70, how near that is
    int32_t unk74;                         // 0x74, a state
    int32_t activeFlag;                    // 0x78, a flag it sets
    float unk7C;                           // 0x7C
    float animationSpeed;                  // 0x80, how fast its animation plays
    float unk84;                           // 0x84
    float unk88;                           // 0x88
    float flightSettings[24];              // 0x8C, how it flies: 2 is its roll, 9 to 17 for 8253E5A8
    StateFlagButtons flagPressStates[2];   // 0xEC
    StateOnFloor onFloorState;           // 0x104
    StateCallout waterState;               // 0x110
    int32_t climbsPoles;                   // 0x11C, the climb pole's
    int32_t mediumBefore;                  // 0x120, the body's medium from before
    float gravityScaleBefore;              // 0x124, its gravityScale
    float minVelocityYBefore;              // 0x128, and its minVelocityY
};
struct EntityStateFlyParams : ActorStateParams
{
    char levelAnimation[0x40]; // 0xA8
    char steepAnimation[0x40]; // 0xE8
    char lowAnimation[0x40];   // 0x128
    float lowHeight;           // 0x168
    char unk16C[0x40];
    float unk1AC;
    float animationSpeed;    // 0x1B0
    char activeFlag[0x40];   // 0x1B4
    float accelerationScale; // 0x1F4, how much its acceleration is scaled
    float unk1F8;
    float unk1FC;
    float flightSettings[24];                  // 0x200
    char onFloorState[0x40];                  // 0x260
    int32_t onFloorIgnoresMovable;            // 0x2A0
    int32_t onFloorIgnoresTarget;             // 0x2A4
    StateCalloutParams waterState;             // 0x2A8
    int32_t climbsPoles;                       // 0x32C
    StateFlagButtonsParams flagPressStates[2]; // 0x330
};
static_assert(sizeof(EntityStateFlyParams) == 0x438);

void PlayNext(EntityStateFly* self, const EntityAnimEntry* animation, int32_t phase)
{
    Entity* const entity = self->body->entity;
    entity->keepsAnimTime = 1;
    Entity_PlayAnimEntry(entity, animation);
    self->phase = phase;
}
} // namespace

// 0x82279B98
void actorBody_SetAvoidsObstacles(ActorBody* body, int32_t on)
{
    body->mover->avoidsObstacles = on;
    if (on)
        body->mover->avoidStepsLeft = static_cast<int32_t>(Random() * 2.0f);
    else
        body->mover->avoidPush = Vec4{};
}

// 0x82460878. While it's in water, has its mover turn it to its target, or on ahead, a step at a time. Out of water
// the mover's goal rotation is dropped.
void entityStateFly_FaceTargetInWater(Entity* entity)
{
    ActorBody* const body = entity->body;
    if (body->physicsKind != 1)
        return;
    if (!entity->isPartlySubmerged && !entity->isProbeInWater)
    {
        if (body->mover)
            body->mover->hasGoalRotation = 0;
        return;
    }
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const Vec4 ahead = Vector3_MoveAlongYaw(Vec4{}, angles[1], 1.0f);
    const Vec4 toward = target ? Vec4{target->shape.base.x - entity->position.x, target->shape.base.y - entity->position.y,
                                      target->shape.base.z - entity->position.z, 0.0f}
                               : ahead;
    float yaw;
    Vector3_ToYaw(&yaw, toward);
    float turn = yaw - angles[1];
    if (std::fabs(turn) > kPi)
        turn += turn > 0.0f ? -2.0f * kPi : 2.0f * kPi;
    const float most = entity->frameTime * 4.712389f;
    turn = std::min(std::max(turn, -most), most);
    const float facing[3] = {0.0f, angles[1] + turn, 0.0f};
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(facing));
    if (ActorRigidMover* const vehicle = body->mover)
    {
        vehicle->goalRotation = rotation;
        vehicle->hasGoalRotation = 1;
    }
}

// 0x82460678. Plays its level, low or steep animation as it comes to it.
void entityStateFly_UpdateAnimation(ActorState* state, ActorBody* body)
{
    auto* const self = static_cast<EntityStateFly*>(state);
    const Entity* const entity = body->entity;
    const bool steep = Vec3_Normalize(entity->transform.r[2]).y < Math_PolynomialCos(1.9198622f);
    const CastHit& ground = body->contacts[0];
    const bool high = !ground.isHit || entity->position.y - ground.position.y > self->lowHeight;
    switch (self->phase)
    {
    case kFlyLevel:
        if (!high && self->lowAnimation)
            PlayNext(self, self->lowAnimation, kFlyLow);
        else if (steep && self->steepAnimation)
            PlayNext(self, self->steepAnimation, kFlySteep);
        break;
    case kFlyLow:
        if (high && self->levelAnimation)
            PlayNext(self, self->levelAnimation, kFlyLevel);
        break;
    case kFlySteep:
        if (!steep && self->levelAnimation)
            PlayNext(self, self->levelAnimation, kFlyLevel);
        break;
    default:
        break;
    }
}

// 0x82460088. The Xbox gives its own 300 bytes.
void entityStateFly_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFly);
    sizes->paramsSize = sizeof(EntityStateFlyParams);
}

// 0x82460110
int32_t entityStateFly_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFly*>(object);
    const auto* const own = static_cast<const EntityStateFlyParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const char* const suffix = body->hasAnimationSuffix ? body->animationSuffix : nullptr;
    self->levelAnimation = Entity_PickAnim(entity, own->levelAnimation, suffix);
    self->steepAnimation = Entity_PickAnim(entity, own->steepAnimation, suffix);
    self->lowAnimation = Entity_PickAnim(entity, own->lowAnimation, suffix);
    self->lowHeight = own->lowHeight;
    self->unk74 = StateByName(own->unk16C);
    self->unk7C = own->unk1AC;
    self->animationSpeed = own->animationSpeed;
    self->activeFlag = FlagByName(own->activeFlag);
    self->unk84 = own->unk1F8;
    self->unk88 = own->unk1FC;
    std::memcpy(self->flightSettings, own->flightSettings, sizeof(self->flightSettings));
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->climbsPoles = own->climbsPoles;
    for (int i = 0; i < 2; ++i)
        StateFlagButtons_ReadParams(&self->flagPressStates[i], &own->flagPressStates[i]);
    self->mediumBefore = body->medium;
    body->medium = 2;
    self->gravityScaleBefore = body->gravityScale;
    self->minVelocityYBefore = body->minVelocityY;
    SetFlag(body, kActorBodyFlagIsFlying);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    body->rightStickByCamera = 0;
    body->leftStickByCamera = 0;
    PushAcceleration(body, own->accelerationScale);
    PushTurnRecords(body);
    self->phase = kFlyLevel;
    if (self->levelAnimation)
        Entity_PlayAnimEntry(entity, self->levelAnimation);
    Actor_SetAnimSlotDuration(entity, 0, self->animationSpeed);
    if (body->physicsKind == 1)
    {
        SetFlag(body, kActorBodyFlagPushAgainstContactAvatars);
        if (entity->mind && entity->mind->target)
            actorBody_SetAvoidsObstacles(body, 1);
    }
    return 1;
}

// 0x82460420
void entityStateFly_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateFly*>(object);
    ActorBody* const body = self->body;
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    ClearFlag(body, kActorBodyFlagIsFlying);
    body->gravityScale = self->gravityScaleBefore;
    body->minVelocityY = self->minVelocityYBefore;
    body->medium = self->mediumBefore;
    PopTurnRecords(body);
    PopAcceleration(body);
    if (body->physicsKind == 1)
    {
        ClearFlag(body, kActorBodyFlagPushAgainstContactAvatars);
        actorBody_SetAvoidsObstacles(body, 0);
        body->mover->hasGoalRotation = 0;
    }
}

// 0x824604F0
void entityStateFly_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateFly*>(object);
    if (body->mover && (!entity->mind || !entity->mind->target))
        actorBody_SetAvoidsObstacles(body, Flag(body, kActorBodyFlagIsFlocking) || Flag(body, kActorBodyFlagIsFlockLeader));
    entityStateFly_FaceTargetInWater(entity);
    self->runTime += entity->frameTime;
    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    if (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState))
        return;
    for (const StateFlagButtons& record : self->flagPressStates)
    {
        if (actorState_ChangeOnPressUnlessFlagged(self, pad, &record))
            return;
    }
    if (actorState_ChangeOnReachingClimbPole(self, &self->climbsPoles))
        return;
    if (Flag(body, kActorBodyFlagIsSwimming) && !body->entity->isProbeInWater)
    {
        self->nextState = kStateFly;
        return;
    }
    entityStateFly_UpdateAnimation(self, body);
    const float* const how = self->flightSettings;
    actorBody_TurnWithBothSticks(body, pad, how[2]);
    actorBody_FlyByPitch(body, pad, how[15], how[9], how[10], how[13], how[14], how[11], how[12],
                                        how[17], how[16]);
}

// 0x824600A0
const ObjectClass* EntityStateFly_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFly_GetSize, entityStateFly_Init,
                                                entityStateFly_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateFly_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
struct EntityStateFlyStill : ActorState
{
    int32_t moveState;           // 0x60, the state the stick changes to
    int32_t activeFlag;          // 0x64, a flag it sets
    StateOnFloor onFloorState; // 0x68
    StateCallout waterState;     // 0x74
    int32_t mediumBefore;        // 0x80, the body's medium from before
    float gravityScaleBefore;    // 0x84, and its gravityScale
};
struct EntityStateFlyStillParams : ActorStateParams
{
    char moveState[0x40];           // 0xA8
    char activeFlag[0x40];          // 0xE8
    char onFloorState[0x40];       // 0x128
    int32_t onFloorIgnoresMovable; // 0x168
    int32_t onFloorIgnoresTarget;  // 0x16C
    StateCalloutParams waterState;  // 0x170
};
static_assert(sizeof(EntityStateFlyStillParams) == 0x1F4);
} // namespace

// 0x824616F0. The Xbox gives its own 136 bytes.
void entityStateFlyStill_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateFlyStill);
    sizes->paramsSize = sizeof(EntityStateFlyStillParams);
}

// 0x82461778
int32_t entityStateFlyStill_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateFlyStill*>(object);
    const auto* const own = static_cast<const EntityStateFlyStillParams*>(params);
    ActorBody* const body = self->body;
    self->moveState = StateByName(own->moveState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->onFloorState = {StateByName(own->onFloorState), own->onFloorIgnoresMovable, own->onFloorIgnoresTarget};
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->mediumBefore = body->medium;
    body->medium = 2;
    self->gravityScaleBefore = body->gravityScale;
    body->gravityScale = 0.0f;
    SetFlag(body, kActorBodyFlagIsFlying);
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    return 1;
}

// 0x824618B0
void entityStateFlyStill_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateFlyStill*>(object);
    ActorBody* const body = self->body;
    ClearFlag(body, kActorBodyFlagIsFlying);
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    body->gravityScale = self->gravityScaleBefore;
    body->medium = self->mediumBefore;
}

// 0x82461908
void entityStateFlyStill_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateFlyStill*>(object);
    self->runTime += entity->frameTime;
    actorBody_StandUpright(body);
    const Vec4 still{};
    Actor_SetVelocity(body, &still, false);
    SetTarget(body, still);
    actorState_PlayAnimOnLoopEnd(self, nullptr);
    if (self->onFloorState.state && actorState_ChangeOnDryFloor(self, &self->onFloorState))
        return;
    if (actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    if (self->moveState && !StickIdle(pad, entity))
        self->nextState = self->moveState;
}

// 0x82461708
const ObjectClass* EntityStateFlyStill_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateFlyStill_GetSize, entityStateFlyStill_Init,
                                                entityStateFlyStill_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateFlyStill_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

namespace
{
struct EntityStateJump : ActorState
{
    int32_t phase;                        // 0x60, its phase: 0 before it leaves the ground, 1 rising, 2 falling
    int32_t turnsOnFirstStep;             // 0x64, set, the stick turns it at once on its first step
    int32_t hasJumped;                    // 0x68, set once it has jumped
    float timeSinceJump;                  // 0x6C, how long ago
    const EntityAnimEntry* riseAnimation; // 0x70, rising
    const EntityAnimEntry* fallAnimation; // 0x74, falling
    float jumpDuration;                   // 0x78, how long the jump lasts
    float jumpHeight;                     // 0x7C, how high it goes
    int32_t landState;                    // 0x80, the state landing changes to, 0 for the class's
    int32_t earlyLandState;               // 0x84, and that before it falls
    int32_t activeFlag;                   // 0x88, a flag it sets
    int32_t movingLandState;              // 0x8C, landing with the stick held
    float minVelocityY;                   // 0x90, below 0, the body's
    int32_t startsInAir;                  // 0x94, set, it's in the air already
    int32_t animationValueIndex;          // 0x98, an animation value it sets, negative for none
    uint32_t holdButtons;                 // 0x9C, the buttons that hold it up
    int32_t stopsOnLanding;               // 0xA0, set, it stops as it lands
    StateButtons pressState;              // 0xA4
    int32_t bounceState;                  // 0xAC, the state it bounces with
    int32_t climbsPoles;                  // 0xB0, the climb pole's
    int32_t tightropeState;               // 0xB4, and the tightrope's
    StateFlagButtons flagPressStates[2];  // 0xB8
    StateCallout waterState;              // 0xD0
    int32_t dropState;                    // 0xDC, what a drop changes to
    int32_t slideState;                   // 0xE0, the one the stick changes to as it lands
    int32_t grabsLedges;                  // 0xE4, set, it grabs ledges
    StateInteractions interactions;       // 0xE8
    StateSplash splash;                   // 0x114
    int32_t buttonsReleased;              // 0x118, set once holdButtons is let go
    int32_t gravityRestored;              // 0x11C, set once the body has its gravityScale back
    float gravityScaleBefore;             // 0x120, the body's gravityScale from before
    float speedScaleBefore;               // 0x124, its speedScale
    float minVelocityYBefore;             // 0x128, and its minVelocityY
    float yaw;                            // 0x12C, the yaw it faces
    float riseDuration;                   // 0x130, how long it takes to rise
    CalloutEffects calloutEffects;        // 0x134, what its callout started
};
struct EntityStateJumpParams : ActorStateParams
{
    float jumpDuration;         // 0xA8
    float jumpHeight;           // 0xAC
    char riseAnimation[0x40];   // 0xB0
    char fallAnimation[0x40];   // 0xF0
    char landState[0x40];       // 0x130
    char earlyLandState[0x40];  // 0x170
    char movingLandState[0x40]; // 0x1B0
    char activeFlag[0x40];      // 0x1F0
    char callout[0x40];         // 0x230, a callout
    char heldCallout[0x40];     // 0x270, and one that ends as the button is let go
    float accelerationScale;    // 0x2B0, how much its acceleration is scaled
    float speedScale;           // 0x2B4, the body's
    float minVelocityY;         // 0x2B8
    float maxTopSpeed;        // 0x2BC, over 0, a speed in place of speedScale
    int32_t turnsOnFirstStep; // 0x2C0
    int32_t stopsOnLanding;   // 0x2C4
    int32_t startsInAir;      // 0x2C8
    int32_t ignoresLedges;                     // 0x2CC, set, it grabs no ledges
    int32_t animationValueIndex;               // 0x2D0
    uint32_t holdButtons;                      // 0x2D4
    char pressState[0x40];                     // 0x2D8
    uint32_t pressButtons;                     // 0x318
    char bounceState[0x40];                    // 0x31C
    int32_t climbsPoles;                       // 0x35C
    char tightropeState[0x40];                 // 0x360
    StateFlagButtonsParams flagPressStates[2]; // 0x3A0
    StateCalloutParams waterState;             // 0x4A8
    char dropState[0x40];                      // 0x52C
    char slideState[0x40];                     // 0x56C
    StateInteractionsParams interactions;      // 0x5AC
    uint8_t unk6B8[4];
};
static_assert(sizeof(EntityStateJumpParams) == 0x6BC);

// Puts back the gravity the body had before it jumped.
void RestoreGravity(EntityStateJump* self, ActorBody* body)
{
    if (self->gravityRestored)
        return;
    body->gravityScale = self->gravityScaleBefore;
    self->gravityRestored = 1;
}
} // namespace

// 0x824649F0. The Xbox gives its own 412 bytes.
void entityStateJump_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateJump);
    sizes->paramsSize = sizeof(EntityStateJumpParams);
}

// 0x824657A8. Leaving the ground it weighs what makes it rise to its height in half its time.
void entityStateJump_SetPhase(ActorState* state, Entity* entity, int32_t phase)
{
    auto* const self = static_cast<EntityStateJump*>(state);
    ActorBody* const body = self->body;
    self->phase = phase;
    if (phase == 0)
    {
        self->riseDuration = self->jumpDuration;
        const float half = self->jumpDuration * 0.5f;
        const float rise = self->jumpHeight * 2.0f;
        Vec4 velocity = entity->velocity;
        velocity.x += body->groundVelocity[0];
        velocity.y = rise / half;
        velocity.z += body->groundVelocity[2];
        self->gravityScaleBefore = body->gravityScale;
        body->gravityScale = -(velocity.y * velocity.y / rise);
        Actor_SetVelocity(body, &velocity, false);
        SetTarget(body, velocity);
        self->hasJumped = 1;
    }
    else if (phase == 1)
    {
        Entity_PlayAnimEntry(entity, self->riseAnimation);
        Actor_SetAnimSlotDuration(entity, 0, self->riseDuration - self->runTime);
    }
    else if (phase == 2)
    {
        Entity_PlayAnimEntry(entity, self->fallAnimation);
    }
    SlowByGravity(entity);
}

// 0x82464A78
int32_t entityStateJump_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateJump*>(object);
    const auto* const own = static_cast<const EntityStateJumpParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const char* const suffix = body->hasAnimationSuffix ? body->animationSuffix : nullptr;
    self->riseAnimation = Entity_PickAnim(entity, own->riseAnimation, suffix);
    self->fallAnimation = Entity_PickAnim(entity, own->fallAnimation, suffix);
    self->landState = StateByName(own->landState);
    self->earlyLandState = StateByName(own->earlyLandState);
    self->movingLandState = StateByName(own->movingLandState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->pressState = {StateByName(own->pressState), own->pressButtons};
    self->bounceState = StateByName(own->bounceState);
    self->climbsPoles = own->climbsPoles;
    self->tightropeState = StateByName(own->tightropeState);
    for (int i = 0; i < 2; ++i)
        StateFlagButtons_ReadParams(&self->flagPressStates[i], &own->flagPressStates[i]);
    StateCallout_ReadParams(&self->waterState, &own->waterState);
    self->dropState = StateByName(own->dropState);
    self->slideState = StateByName(own->slideState);
    StateInteractions_ReadParams(&self->interactions, &own->interactions);
    if (!self->waterState.state || (!body->checksDeepWater && !body->waterWatchCount))
    {
        WatchWater(body);
        self->splash.watchesWater = 1;
    }
    if (!own->ignoresLedges)
        self->grabsLedges = body->states.states && actorBody_FindState(&body->states, kStateLedgeGrab);

    self->jumpDuration = own->jumpDuration;
    self->jumpHeight = own->jumpHeight;
    self->startsInAir = own->startsInAir;
    self->animationValueIndex = own->animationValueIndex;
    self->holdButtons = own->holdButtons;
    self->stopsOnLanding = own->stopsOnLanding;
    self->minVelocityY = own->minVelocityY;
    self->speedScaleBefore = body->speedScale;
    body->speedScale = own->maxTopSpeed > 0.0f ? std::min(own->maxTopSpeed / TopSpeed(body), 1.0f) : own->speedScale;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    PushAcceleration(body, own->accelerationScale);
    body->ignoresRootMotion = 1;
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    if (self->animationValueIndex >= 0)
        Entity_SetModelValue(entity, static_cast<uint8_t>(self->animationValueIndex), 1, false);
    self->turnsOnFirstStep = own->turnsOnFirstStep;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    self->yaw = angles[1];
    body->abilityDelays[2] = 0.0f;
    self->minVelocityYBefore = body->minVelocityY;
    if (self->minVelocityY < 0.0f)
        body->minVelocityY = self->minVelocityY;

    if (self->startsInAir)
    {
        if (self->riseAnimation)
        {
            self->phase = 1;
            Entity_PlayAnimEntry(entity, self->riseAnimation);
            Actor_SetAnimSlotDuration(entity, 0, self->riseDuration - self->runTime);
        }
        else
        {
            self->phase = 2;
            Entity_PlayAnimEntry(entity, self->fallAnimation);
        }
        SlowByGravity(entity);
        self->hasJumped = 1;
        self->gravityScaleBefore = body->gravityScale;
        self->riseDuration = 1.0f;
    }
    else
    {
        entityStateJump_SetPhase(self, entity, 0);
    }
    if (body->capsule)
        body->capsule->flags |= 0x10u;
    if (const int32_t callout = AvatarCallout_FindId(own->callout))
        Entity_RunCallouts(entity, callout, nullptr);
    const int32_t held = AvatarCallout_FindId(own->heldCallout);
    if (held && entity->world)
        AvatarCallout_RunWithId(entity->callouts, held, AvatarCallout_RunKeepingEffects, nullptr, entity, &self->calloutEffects);
    return 1;
}

// 0x82464FE8
void entityStateJump_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateJump*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->splash.watchesWater)
    {
        UnwatchWater(body);
        self->splash.watchesWater = 0;
    }
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
    if (self->animationValueIndex >= 0)
        Entity_SetModelValue(entity, static_cast<uint8_t>(self->animationValueIndex), 0, false);
    if (body->capsule)
        body->capsule->flags &= ~0x10u;
    RestoreGravity(self, body);
    body->minVelocityY = self->minVelocityYBefore;
    PopAcceleration(body);
    body->speedScale = self->speedScaleBefore;
    body->ignoresRootMotion = 0;
    CalloutEffects_Stop(entity, &self->calloutEffects);
    body->hasJumpGoal = 0;
}

// 0x82465938. Once the local player lets go of the button it falls again.
void entityStateJump_EndRiseOnRelease(ActorState* state, Entity* entity, ActorBody* body, const WorldPad* pad)
{
    auto* const self = static_cast<EntityStateJump*>(state);
    if (!IsLocal(entity) || self->startsInAir || self->buttonsReleased || !self->holdButtons || (Sample(pad).buttons & self->holdButtons))
        return;
    RestoreGravity(self, body);
    body->minVelocityY = self->minVelocityYBefore;
    CalloutEffects_Stop(entity, &self->calloutEffects);
    self->buttonsReleased = 1;
}

// 0x82540440. Changes to next, letting go of what it carries, once it's stat 26 below where it last landed.
bool entityStateJump_ChangeOnLongDrop(ActorState* state, const int32_t* next)
{
    ActorBody* const body = state->body;
    const Entity* const entity = body->entity;
    if (!*next || entity->carriedBody || !body->tracksFallStart)
        return false;
    if (body->fallStartPosition[1] - entity->position.y <= Entity_GetStat(entity, 26))
        return false;
    actorBody_LetGoOfCarried(body, 0);
    state->nextState = *next;
    return true;
}

// 0x82465588
bool entityStateJump_UpdatePhase(ActorState* state, Entity* entity, ActorBody* body, const WorldPad* pad,
                                  const Vec4* velocity)
{
    auto* const self = static_cast<EntityStateJump*>(state);
    if (!self->startsInAir && body->contacts[3].isHit && velocity->y > 0.0f)
    {
        const Vec4 level{velocity->x, 0.0f, velocity->z, 0.0f};
        Actor_SetVelocity(body, &level, false);
    }
    const Animation* const animation = PrimaryAnimation(entity);
    switch (self->phase)
    {
    case 0:
        entityStateJump_EndRiseOnRelease(self, entity, body, pad);
        if (!animation || Animation_IsFinished(animation))
            entityStateJump_SetPhase(self, entity, 1);
        return false;
    case 1:
        entityStateJump_EndRiseOnRelease(self, entity, body, pad);
        if (entityStateJump_ChangeOnLongDrop(self, &self->dropState))
            return true;
        if (!animation || Animation_IsFinished(animation))
            entityStateJump_SetPhase(self, entity, 2);
        return false;
    case 2:
        entityStateJump_EndRiseOnRelease(self, entity, body, pad);
        return entityStateJump_ChangeOnLongDrop(self, &self->dropState);
    default:
        return false;
    }
}

// 0x824659F8. What landing changes to.
bool entityStateJump_CheckLanding(ActorState* state, Entity* entity, ActorBody* body, const WorldPad* pad,
                                           float time)
{
    auto* const self = static_cast<EntityStateJump*>(state);
    if (time <= 0.1f || !Flag(body, kActorBodyFlagIsOnTheFloor) || body->entity->velocity.y > 0.0f)
        return false;
    if (actorState_ChangeOnSliding(self, &self->slideState, 0))
        return true;
    actorBody_PlayLandingCallout(body);
    Entity_RunCallouts(entity, 161, nullptr);
    if (actorState_BounceOffFloor(self, &self->bounceState))
        return true;
    body->timersRun = 1;
    body->abilityDelays[2] = 0.3f;
    if (StickIdle(pad, entity) || self->stopsOnLanding)
    {
        const Vec4 still{};
        Actor_SetVelocity(body, &still, false);
        SetTarget(body, still);
        if (self->landState && self->phase == 2)
            self->nextState = self->landState;
        else
            self->nextState = self->earlyLandState ? self->earlyLandState : actorState_GetStandState(body);
        return true;
    }
    body->entity->usesFirstMixFlag = 1;
    self->nextState = self->movingLandState ? self->movingLandState : actorState_GetWalkState(body);
    return false;
}

// 0x82316A10. Whether the sphere touches the tube, which hangs from joint to joint; along is how far along it that is.
bool TightropeEffect_TouchesSphere(const TightropeEffect* tube, const Vec4* point, float radius, float* along)
{
    const float x = tube->ropeEnd.x - tube->ropeStart.x;
    const float z = tube->ropeEnd.z - tube->ropeStart.z;
    const float t = ((point->x - tube->ropeStart.x) * x + (point->z - tube->ropeStart.z) * z) / (x * x + z * z);
    if (t < 0.0f || t > 1.0f)
        return false;
    int joint = 1;
    while (joint < 3 && t >= tube->joints[joint].along)
        ++joint;
    const TightropeEffect::Joint& from = tube->joints[joint - 1];
    const TightropeEffect::Joint& to = tube->joints[joint];
    const float sag = Math_Remap(t, from.along, to.along, from.height, to.height);
    const Vec4 away{tube->ropeStart.x + x * t - point->x,
                    tube->ropeStart.y + (tube->ropeEnd.y - tube->ropeStart.y) * t + sag - point->y,
                    tube->ropeStart.z + z * t - point->z, 0.0f};
    if (Length3(away) >= radius)
        return false;
    *along = t;
    return true;
}

// 0x825320F0. The first of the level's tightropes the sphere touches, or null.
LevelTube* LevelTubes_FindTouchingSphere(LevelTubes* block,
                                                                     const Vec4* point, float radius, float* along)
{
    for (auto* entry = InlineArray_Begin<LevelTube>(block->tubes);
         entry != InlineArray_End<LevelTube>(block->tubes); ++entry)
    {
        if (entry->tube)
        {
            if (TightropeEffect_TouchesSphere(entry->tube, point, radius, along))
                return entry;
            continue;
        }
        const Vec4 delta{entry->to.x - entry->from.x, entry->to.y - entry->from.y,
                         entry->to.z - entry->from.z, 0.0f};
        const Vec4 still{};
        if (!Math_IntersectRaySphere(&entry->from, &delta, point, radius, &still, 1.0f, along))
            continue;
        const Vec4 way = Vec3_Normalize(delta);
        *along = ((point->x - entry->from.x) * way.x + (point->y - entry->from.y) * way.y +
                  (point->z - entry->from.z) * way.z) /
                 Length3(delta);
        return entry;
    }
    return nullptr;
}

// 0x82249BB0. Changes to next with the tightrope it touches in the body's tightrope.
bool actorState_ChangeOnTouchingTightrope(ActorState* state, const int32_t* next, int32_t jumped)
{
    ActorBody* const body = state->body;
    Entity* const entity = body->entity;
    if (!*next || body->abilityDelays[5] > 0.0f)
        return false;
    float along;
    LevelTube* const entry =
        LevelTubes_FindTouchingSphere(&entity->world->level->vehicleParams, &entity->position,
                                             entity->modelScale * body->radius * entity->scaleZ, &along);
    if (!entry || along < 0.0f || along > 1.0f)
        return false;
    body->tightrope = entry;
    body->alongTightrope = along;
    body->jumpedOntoTightrope = jumped;
    state->nextState = *next;
    return true;
}

// 0x82465120
void entityStateJump_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    auto* const self = static_cast<EntityStateJump*>(object);
    Vec4 velocity = body->entity->velocity;
    self->runTime += entity->frameTime;
    float angle = 0.0f;
    float amount = 0.0f;
    if (body->hasJumpGoal)
    {
        const Vec4 to{body->jumpGoal[0] - entity->position.x, body->jumpGoal[1] - entity->position.y,
                      body->jumpGoal[2] - entity->position.z, 0.0f};
        Vector3_ToYaw(&angle, to);
        amount = Math_Remap(LengthXZ(to), 0.0f, 1.5f, 0.0f, 1.0f);
    }
    else
    {
        actorBody_GetStickAngleAndAmount(body, pad, &angle, &amount);
    }
    if (self->turnsOnFirstStep)
    {
        if (amount > 0.0f)
        {
            self->yaw = angle;
            const float up = velocity.y;
            velocity = Vector3_MoveAlongYaw(Vec4{}, angle, TopSpeed(body) * amount);
            velocity.y = up;
            Actor_SetVelocity(body, &velocity, false);
        }
        self->turnsOnFirstStep = 0;
    }
    if (actorState_UpdateInteractions(entity, self, pad, &self->interactions) ||
        entityStateJump_UpdatePhase(self, entity, body, pad, &velocity))
        return;
    actorBody_MoveTowardAngle(body, amount, angle, 1.0f, 0.0f, 0, 0, 0, 0, 0);
    if (const ActorMind* const mind = entity->mind; mind && mind->facesJumpPoint)
    {
        body->facedPosition = mind->jumpFacePoint;
        Vector3_ToYaw(&self->yaw, Vec4{body->facedPosition.x - entity->position.x, body->facedPosition.y - entity->position.y,
                                          body->facedPosition.z - entity->position.z, 0.0f});
    }
    const float angles[3] = {0.0f, self->yaw, 0.0f};
    Entity_SetWantedAngles(body->entity, angles);
    if ((self->startsInAir || entity->velocity.y <= 0.0f) && actorState_ChangeOnEnteringWater(self, &self->waterState))
        return;
    StateSplash_Step(body, &self->splash);
    if (!self->hasJumped)
        return;
    for (const StateFlagButtons& record : self->flagPressStates)
    {
        if (!actorState_ChangeOnPressUnlessFlagged(self, pad, &record))
            continue;
        if (body->buddy && body->buddy->phase)
            actorBody_StopBuddy(body);
        return;
    }
    if (actorState_ChangeOnRecentPress(self, pad, &self->pressState, 1, 1) ||
        entityStateJump_CheckLanding(self, entity, body, pad, self->timeSinceJump) ||
        actorState_ChangeOnReachingClimbPole(self, &self->climbsPoles) || actorState_ChangeOnTouchingTightrope(self, &self->tightropeState, 1))
        return;
    self->timeSinceJump += entity->frameTime;
}

// 0x82465508
void entityStateJump_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateJump*>(object);
    if (!StepFlip(self, &self->interactions) && self->hasJumped && self->grabsLedges)
        actorState_ChangeOnReachingLedge(self);
}

// 0x82464A08
const ObjectClass* EntityStateJump_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateJump_GetSize, entityStateJump_Init,
                                                entityStateJump_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateJump_Step,
                                               entityStateJump_LateStep};
    return &objectClass;
}

namespace
{
constexpr int32_t kStateFlybackAir = 64;
constexpr int32_t kStateRolling = 101;
constexpr int32_t kTypeVehicle = 267;

Vec4 Minus(const Vec4& a, const Vec4& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z, 0.0f};
}
Vec4 Times(const Vec4& v, float scale)
{
    return {v.x * scale, v.y * scale, v.z * scale, 0.0f};
}
float LengthSq(const Vec4& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

float Facing(Entity* entity)
{
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    return angles[1];
}
// Has the vehicle's body turn to the rotation.
void TurnTo(ActorBody* body, const Vec4& rotation)
{
    body->mover->goalRotation = rotation;
    body->mover->hasGoalRotation = 1;
}
void TurnTo(ActorBody* body, float yaw)
{
    const float angles[3] = {0.0f, yaw, 0.0f};
    TurnTo(body, Quat_Normalize(Quat_FromEuler(angles)));
}
// Has it hold the position.
void HoldAt(ActorBody* body, const Vec4& position)
{
    body->mover->goalPosition = position;
    body->mover->hasGoalPosition = 1;
}
// Lets go of its mover's action, for it to be taken away.
void DropAction(ActorBody* body)
{
    if (!body->mover->action)
        return;
    --body->mover->actionHoldCount;
    if (body->mover->action)
        body->mover->deletesAction = 1;
}

const TargetBox* Target(const Entity* entity)
{
    return entity->mind ? entity->mind->target : nullptr;
}

struct EntityStateJumpAtVehicle : ActorState
{
    int32_t caughtState;        // 0x60, the state once it's on
    int32_t unk64;              // 0x64, another state its params name
    float upForce;              // 0x68, the force up, as those below for each unit of its mass
    float launchForce;          // 0x6C, the one toward the vehicle
    float homingForce;          // 0x70, and the one that keeps it going there
    int32_t phase;              // 0x74, its phase
    Entity* vehicle;            // 0x78, the vehicle
    float launchFrames;         // 0x7C, the Xbox's frames in phase 1, an int there
    int32_t collisionRowBefore; // 0x80, its collision row from before
    float reachSquared;         // 0x84, how near it looks for the vehicle's blocks, squared
    float catchDistance;        // 0x88, how far past their radii it catches on
    float leadTime;             // 0x8C, how far ahead of the target it jumps
};
struct EntityStateJumpAtVehicleParams : ActorStateParams
{
    struct Kind
    {
        float leadTime;      // 0x00
        float catchDistance; // 0x04
        float upForce;       // 0x08
        float launchForce;   // 0x0C
        float homingForce;   // 0x10
    };

    char caughtState[0x40]; // 0xA8
    char unkE8[0x40];
    Kind kinds[5]; // 0x128
};
static_assert(sizeof(EntityStateJumpAtVehicleParams) == 0x18C);

// How near the two have to be, distance apart.
float Reach(const Entity* vehicle, const Entity* entity, float distance)
{
    return vehicle->modelScale * vehicle->sphereRadius * vehicle->scaleZ + entity->modelScale * entity->sphereRadius * entity->scaleZ +
           distance;
}
// Puts it on the vehicle, offset from its middle.
void CatchOn(EntityStateJumpAtVehicle* self, ActorBody* body, Entity* vehicle, const Vec4& offset)
{
    body->mover->followedEntity = vehicle;
    body->mover->followPoint = offset;
    self->nextState = self->caughtState;
}

struct NearestCell
{
    Vec4 point;                // 0x00, the point
    Vec4 cellPosition;         // 0x10, where the nearest cell is
    VehicleBlockGrid* grid;    // 0x20
    const VehicleBlock* unk24; // 0x24
    float distanceSquared;     // 0x28, how far that is, squared
    uint32_t cell;             // 0x2C, the cell
};
} // namespace

// 0x8260E848
int32_t entityStateJumpAtVehicle_KeepNearestCell(const uint32_t* cell, void* context)
{
    auto* const search = static_cast<NearestCell*>(context);
    Entity* const vehicle = VehicleBlockGrid_GetCell(search->grid, cell)->vehicle;
    Vec4 position;
    VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, cell, &position);
    position = Quat_Rotate(vehicle->rotation, position);
    position = {position.x + vehicle->position.x, position.y + vehicle->position.y, position.z + vehicle->position.z, 0.0f};
    const float distance = LengthSq(Minus(search->point, position));
    if (distance < search->distanceSquared || !search->cell)
    {
        search->distanceSquared = distance;
        search->cell = *cell;
        search->cellPosition = position;
    }
    return *cell != 0;
}

// 0x82465C18. The Xbox gives its own 144 bytes.
void entityStateJumpAtVehicle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateJumpAtVehicle);
    sizes->paramsSize = sizeof(EntityStateJumpAtVehicleParams);
}

// 0x82465CA0
int32_t entityStateJumpAtVehicle_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(object);
    const auto* const own = static_cast<const EntityStateJumpAtVehicleParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (body->physicsKind != 1)
        return 0;
    self->caughtState = StateByName(own->caughtState);
    self->unk64 = StateByName(own->unkE8);
    const EntityStateJumpAtVehicleParams::Kind& kind = own->kinds[actorBody_GetSizeIndex(body)];
    self->leadTime = kind.leadTime;
    self->catchDistance = kind.catchDistance;
    self->upForce = kind.upForce;
    self->launchForce = kind.launchForce;
    self->homingForce = kind.homingForce;
    self->phase = 0;
    SetFlag(body, kActorBodyFlagIsAttackingAttachAvatar);
    const TargetBox* const target = Target(entity);
    self->vehicle = target ? static_cast<Entity*>(target->entity) : nullptr;
    if (self->vehicle)
    {
        if (Entity* const parent = Entity_GetParent(self->vehicle))
            self->vehicle = parent;
        const float reach = Reach(self->vehicle, entity, self->catchDistance);
        self->reachSquared = reach * reach;
    }
    actorBody_AddInvulnerability(body, 63);
    self->collisionRowBefore = Entity_GetDamageRow(entity, nullptr, nullptr, nullptr);
    entity->collisionInfo.effectRow = -2;
    return 1;
}

// 0x82465E40
void entityStateJumpAtVehicle_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(object);
    ActorBody* const body = self->body;
    ClearFlag(body, kActorBodyFlagIsAttackingAttachAvatar);
    actorBody_RemoveInvulnerability(body, 63);
    body->entity->collisionInfo.effectRow = self->collisionRowBefore;
}

// 0x82466258. Catches on the nearest cell of a vehicle's nearest block, or gives up once it hits something else.
void entityStateJumpAtVehicle_CatchOnBlock(ActorState* state, ActorBody* body, Entity* entity,
                                           GameWorld* world)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(state);
    Entity* const vehicle = self->vehicle;
    if (vehicle->editorCount > 0 || vehicle->isPickedUp)
        return;
    if (LengthSq(Minus(entity->position, vehicle->position)) < self->reachSquared)
    {
        if (const VehicleBlock* const block = Vehicle_FindNearestBlock(vehicle, &entity->position))
        {
            NearestCell search{entity->position, Vec4{}, &block->vehicle->blockGrid, block, FLT_MAX, 0};
            vehicleBlock_VisitOwnCells(block, entityStateJumpAtVehicle_KeepNearestCell, &search);
            const float reach = entity->modelScale * entity->capsuleRadius * entity->scaleZ + self->catchDistance;
            if (search.cell && LengthSq(Minus(entity->position, search.cellPosition)) < reach * reach)
            {
                CatchOn(self, body, vehicle, Minus(search.cellPosition, vehicle->position));
                return;
            }
        }
    }
    const InlineArray& records = entity->collisionInfo.records;
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(records);
         record != InlineArray_End<CollisionContactRecord>(records); ++record)
    {
        if (record->otherEntity != world->background && !(record->flags & 1))
            continue;
        self->nextState = kStateFlybackAir;
        return;
    }
}

// 0x824663E8. Likewise with a vehicle of another type, caught as a whole or where it touches.
void entityStateJumpAtVehicle_CatchOnWhole(ActorState* state, ActorBody* body, Entity* entity,
                                                    GameWorld* world)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(state);
    Entity* const vehicle = self->vehicle;
    const float reach = Reach(vehicle, entity, self->catchDistance);
    if (LengthSq(Minus(entity->position, vehicle->position)) < reach * reach)
    {
        CatchOn(self, body, vehicle, Vec4{});
        return;
    }
    const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    const InlineArray& records = entity->collisionInfo.records;
    for (const auto* record = InlineArray_Begin<CollisionContactRecord>(records);
         record != InlineArray_End<CollisionContactRecord>(records); ++record, ++contact)
    {
        if ((record->flags & 1) && record->otherEntity == world->background)
        {
            self->nextState = kStateFlybackAir;
            return;
        }
        if ((record->flags & 4) || contact->otherEntity != vehicle || !vehicle->rigidBody)
            continue;
        CatchOn(self, body, vehicle, Minus(contact->point, vehicle->position));
        return;
    }
}

// 0x82465EA0
void entityStateJumpAtVehicle_Step(Object* object, ActorBody* body, Entity* entity, GameWorld* world,
                                    WorldPad*)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(object);
    if (self->phase == 1)
    {
        if (!Flag(body, kActorBodyFlagIsOnTheFloor))
            self->phase = 2;
        else if ((self->launchFrames += entity->frameTime * kXboxFrameRate) > 10.0f)
            self->nextState = kStateFlybackAir;
    }
    else if (self->phase == 2)
    {
        if (!self->vehicle || !self->vehicle->rigidBody)
            self->nextState = kStateFlybackAir;
        else if (self->vehicle->type == kTypeVehicle)
            entityStateJumpAtVehicle_CatchOnBlock(self, body, entity, world);
        else
            entityStateJumpAtVehicle_CatchOnWhole(self, body, entity, world);
    }
}

// 0x82466030. In phase 1 it jumps for where its target will be, or on ahead.
void entityStateJumpAtVehicle_SetPhase(ActorState* state, int32_t phase)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(state);
    if (self->phase == phase)
        return;
    self->phase = phase;
    if (phase != 1)
        return;
    Entity* const entity = self->body->entity;
    const Vec4 up{0.0f, self->upForce * entity->mass, 0.0f, 0.0f};
    HavokRigidBody_ApplyForce(entity->rigidBody, kXboxFrameTime, &up);
    Vec4 way;
    if (const Entity* const vehicle = self->vehicle)
    {
        way = {vehicle->velocity.x * self->leadTime + vehicle->position.x - entity->position.x,
               vehicle->position.y - entity->position.y,
               vehicle->velocity.z * self->leadTime + vehicle->position.z - entity->position.z, 0.0f};
    }
    else
    {
        way = Vector3_MoveAlongYaw(Vec4{}, Facing(entity), 1.0f);
        way.y = 1.0f;
    }
    const Vec4 force = Times(Vec3_Normalize(way), self->launchForce * entity->mass);
    HavokRigidBody_ApplyForce(entity->rigidBody, kXboxFrameTime, &force);
    self->launchFrames = 0.0f;
}

// 0x82465F28
void entityStateJumpAtVehicle_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateJumpAtVehicle*>(object);
    if (self->phase == 0)
    {
        entityStateJumpAtVehicle_SetPhase(self, 1);
    }
    else if (self->phase == 1 && self->vehicle)
    {
        const Vec4 way = Vec3_Normalize(Minus(self->vehicle->position, entity->position));
        const Vec4 force = Times(way, entity->mass * self->homingForce);
        HavokRigidBody_ApplyForce(entity->rigidBody, entity->frameTime, &force);
    }
}

// 0x82465C30
const ObjectClass* EntityStateJumpAtVehicle_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateJumpAtVehicle_GetSize, entityStateJumpAtVehicle_Init,
                                                entityStateJumpAtVehicle_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateJumpAtVehicle_Step,
                                               entityStateJumpAtVehicle_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateJumpSlam : ActorState
{
    float jumpHeight;                     // 0x60, scales its weight on the way
    float hangTime;                       // 0x64, how long it hangs over its target
    float dropForce;                      // 0x68, the force it drops with, for each unit of its mass
    float stopDistance;                   // 0x6C, how near its goal it stops
    float dropGravity;                    // 0x70, its gravity as it drops
    float leadTime;                       // 0x74, how far ahead of its target it aims
    const EntityAnimEntry* jumpAnimation; // 0x78, jumping
    const EntityAnimEntry* dropAnimation; // 0x7C, dropping
    float hangTimeLeft;                   // 0x80, how long it yet hangs
    Vec4 goal;                            // 0x90, its goal
    Vec4 flatGoal;                        // 0xA0, with y 0
    Vec4 startPosition;                   // 0xB0, where it started
    Vec4 wayToGoal;                       // 0xC0, the way to its goal
    Vec4 flatWayToGoal;                   // 0xD0, with y 0
    int32_t stepsSinceJump;               // 0xE0, its steps since it jumped
    int32_t phase;                        // 0xE4, its phase
    Explosion explosion;                  // 0xF0, the explosion as it lands
    int32_t nextPhase;                    // 0x1A4, the phase to change to
};
struct EntityStateJumpSlamParams : ActorStateParams
{
    struct Kind
    {
        float jumpHeight;     // 0x00
        float hangTime;       // 0x04
        float dropForce;      // 0x08
        float leadTime;       // 0x0C
        float stopDistance;   // 0x10
        float dropGravity;    // 0x14
        float explosion[4];   // 0x18, its explosion's
        char damageRow[0x40]; // 0x28
    };

    Kind kinds[5];            // 0xA8
    char jumpAnimation[0x40]; // 0x2B0
    char dropAnimation[0x40]; // 0x2F0
};
static_assert(sizeof(EntityStateJumpSlamParams) == 0x330);

constexpr float kQuarterPi = 0.78539819f; // flt_82DA32F4
constexpr float kSlamAngle = 45.0f;       // the Xbox takes it as radians
} // namespace

// 0x82466558. The Xbox gives its own 432 bytes.
void entityStateJumpSlam_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateJumpSlam);
    sizes->paramsSize = sizeof(EntityStateJumpSlamParams);
}

// 0x824665E0
int32_t entityStateJumpSlam_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateJumpSlam*>(object);
    const auto* const own = static_cast<const EntityStateJumpSlamParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (body->physicsKind != 1)
        return 0;
    const char* const suffix = body->hasAnimationSuffix ? body->animationSuffix : nullptr;
    self->jumpAnimation = Entity_PickAnim(entity, own->jumpAnimation, suffix);
    self->dropAnimation = Entity_PickAnim(entity, own->dropAnimation, suffix);
    const EntityStateJumpSlamParams::Kind& kind = own->kinds[actorBody_GetSizeIndex(body)];
    self->jumpHeight = kind.jumpHeight;
    self->hangTime = kind.hangTime;
    self->dropForce = kind.dropForce;
    self->leadTime = kind.leadTime;
    self->stopDistance = kind.stopDistance;
    self->dropGravity = kind.dropGravity;
    self->phase = 0;
    const float radius = entity->modelScale * entity->capsuleRadius * entity->scaleZ;
    const int32_t row = actorBody_FindDamageRowForSize(body, own->kinds[0].damageRow, own->kinds[1].damageRow, own->kinds[2].damageRow,
                                             own->kinds[3].damageRow, own->kinds[4].damageRow);
    Explosion_Init(&self->explosion, entity, kind.explosion[0], radius, kind.explosion[1] + radius, kind.explosion[2],
                         kind.explosion[3], row, 0);
    return 1;
}

// 0x82466710
void entityStateJumpSlam_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateJumpSlam*>(object);
    ActorBody* const body = self->body;
    if (ActorRigidMover* const mover = body->mover)
    {
        mover->hasGoalPosition = 0;
        mover->hasGoalRotation = 0;
        if (mover->action)
        {
            if (mover->actionHoldCount)
                --mover->actionHoldCount;
            mover->deletesAction = 1;
        }
    }
    InlineArray_Free(&self->explosion.reachedBlocks);
    InlineArray_Free(&self->explosion.unk64);
    InlineArray_Free(&self->explosion.reachedEntities);
}

// 0x824667C0
void entityStateJumpSlam_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateJumpSlam*>(object);
    ++self->stepsSinceJump;
    switch (self->phase)
    {
    case 0:
        self->nextPhase = 1;
        break;
    case 1:
    {
        if (Flag(body, kActorBodyFlagIsOnTheFloor))
        {
            if (self->stepsSinceJump > 10)
                self->nextState = kStateRolling;
            break;
        }
        const Vec4 left{self->flatGoal.x - entity->position.x, 0.0f, self->flatGoal.z - entity->position.z, 0.0f};
        const bool ahead = left.x * self->flatWayToGoal.x + left.z * self->flatWayToGoal.z >= 0.0f;
        if (!ahead || LengthSq(left) <= self->stopDistance * self->stopDistance)
            self->nextPhase = 2;
        break;
    }
    case 2:
        if (self->hangTimeLeft != 0.0f)
            self->hangTimeLeft = CountDown(self->hangTimeLeft, entity->frameTime);
        if (self->hangTimeLeft <= 0.0f)
            self->nextPhase = 3;
        break;
    case 3:
    {
        const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
        const InlineArray& records = entity->collisionInfo.records;
        for (const auto* record = InlineArray_Begin<CollisionContactRecord>(records);
             record != InlineArray_End<CollisionContactRecord>(records); ++record, ++contact)
        {
            if ((record->flags & 1) && contact->otherBody)
                self->nextPhase = 4;
        }
        break;
    }
    default:
        break;
    }
}

// 0x82467BA0. Sizes and times its model's "empPulse" effect like its explosion.
void entityStateJumpSlam_SetEmpPulseParams(ActorState* state)
{
    const auto* const self = static_cast<EntityStateJumpSlam*>(state);
    const Entity* const entity = self->body->entity;
    if (!entity->world->effectManager || !entity->model)
        return;
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    if (EffectInstance* const pulse = LocatorList_FindInstanceByName(&model->effects, "empPulse"))
    {
        pulse->SetParameter(10, std::bit_cast<uint32_t>(self->explosion.endRadius));
        pulse->SetParameter(7, std::bit_cast<uint32_t>(self->explosion.duration));
    }
}

// 0x824669E8. Changes its phase: 1 jumps, 2 hangs, 3 drops, 4 explodes and 5 goes back to standing.
void entityStateJumpSlam_SetPhase(ActorState* state, int32_t phase)
{
    auto* const self = static_cast<EntityStateJumpSlam*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    if (self->phase == 4)
    {
        --body->mover->actionHoldCount;
        if (body->mover->action)
            body->mover->deletesAction = 1;
    }
    self->phase = phase;
    self->nextPhase = phase;
    const EntityAnimEntry* animation = nullptr;
    switch (phase)
    {
    case 1:
    {
        const auto* const target = static_cast<const Entity*>(Target(entity)->entity);
        self->startPosition = entity->position;
        self->goal = {target->velocity.x * self->leadTime + target->position.x, self->startPosition.y,
                       target->velocity.z * self->leadTime + target->position.z, 0.0f};
        self->wayToGoal = Minus(self->goal, self->startPosition);
        self->flatGoal = {self->goal.x, 0.0f, self->goal.z, 0.0f};
        self->flatWayToGoal = {self->wayToGoal.x, 0.0f, self->wayToGoal.z, 0.0f};
        self->stepsSinceJump = 0;
        const float speed =
            std::sqrt(self->jumpHeight * Length3(entity->world->gravity) * 2.0f) / Math_PolynomialSin(kQuarterPi);
        Vec4 velocity = Times(Vec3_Normalize(self->flatWayToGoal), Math_PolynomialCos(kSlamAngle) * speed);
        velocity.y = Math_PolynomialSin(kSlamAngle) * speed;
        const Vec4 force =
            Times(Minus(velocity, HavokRigidBody_LinearVelocity(entity->rigidBody)), entity->mass / entity->frameTime);
        HavokRigidBody_ApplyForce(entity->rigidBody, entity->frameTime, &force);
        TurnTo(body, Facing(entity));
        animation = self->jumpAnimation;
        break;
    }
    case 2:
        self->hangTimeLeft = self->hangTime;
        HoldAt(body, entity->position);
        TurnTo(body, Facing(entity));
        break;
    case 3:
    {
        if (ActorRigidMover* const mover = body->mover)
        {
            mover->hasGoalPosition = 0;
            if (mover->positionSpring)
                actorBody_ReleaseStabiliserMouseSpring(body, entity->world);
            mover->hasGoalRotation = 0;
            if (mover->rotationDashpot)
                actorBody_ReleaseStabiliserAngularDashpot(body, entity->world);
        }
        void* const memory =
            hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(GravityModifierAction), kActionMemoryClass);
        auto* const action = new (memory) GravityModifierAction(entity->rigidBody, self->dropGravity);
        action->memSizeAndFlags = sizeof(GravityModifierAction);
        body->mover->action = action;
        body->mover->actionHoldCount = 1;
        const Vec4 force{0.0f, entity->mass * self->dropForce, 0.0f, 0.0f};
        HavokRigidBody_ApplyForce(entity->rigidBody, kXboxFrameTime, &force);
        animation = self->dropAnimation;
        break;
    }
    case 4:
        self->explosion.isRunning = 1;
        self->explosion.timeLeft = self->explosion.duration;
        self->explosion.position = entity->position;
        self->explosion.reachedBlocks.end = self->explosion.reachedBlocks.data;
        self->explosion.reachedBlocks.count = 0;
        Explosion_Step(&self->explosion);
        entityStateJumpSlam_SetEmpPulseParams(self);
        HoldAt(body, entity->position);
        TurnTo(body, Facing(entity));
        break;
    case 5:
        self->nextState = actorState_GetStandState(body);
        break;
    default:
        break;
    }
    if (animation)
        Entity_PlayAnimEntry(entity, animation);
}

// 0x82466970
void entityStateJumpSlam_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateJumpSlam*>(object);
    if (self->nextPhase != self->phase)
        entityStateJumpSlam_SetPhase(self, self->nextPhase);
    if (self->phase == 4 && (!self->explosion.isRunning || Explosion_Step(&self->explosion)))
        self->nextPhase = 5;
}

// 0x82466570
const ObjectClass* EntityStateJumpSlam_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateJumpSlam_GetSize, entityStateJumpSlam_Init,
                                                entityStateJumpSlam_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateJumpSlam_Step,
                                               entityStateJumpSlam_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateTakeOff : ActorState
{
    int32_t phase;      // 0x60, its phase: 1 leaves the ground, 2 rises, 3 hangs
    int32_t afterState; // 0x64, the state after it
    int32_t activeFlag; // 0x68, a flag it sets
    float impulse;      // 0x6C, the impulse up
    int32_t leaveSteps; // 0x70, its steps in phase 1
    float hangTime;     // 0x74, how long it hangs
    float hangTimeLeft; // 0x78, and what's left of that
    float hangHeight;   // 0x7C, how high it hangs
    Vec4 heldRotation;  // 0x80, the rotation it holds
};
struct EntityStateTakeOffParams : ActorStateParams
{
    char afterState[0x40]; // 0xA8
    char activeFlag[0x40]; // 0xE8
    float impulsePerMass;  // 0x128
    float hangTime;        // 0x12C
};
static_assert(sizeof(EntityStateTakeOffParams) == 0x130);

void PushUp(const EntityStateTakeOff* self, Entity* entity)
{
    const Vec4 impulse{0.0f, self->impulse, 0.0f, 0.0f};
    hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
}
} // namespace

// 0x82475A40. The Xbox gives its own 144 bytes.
void entityStateTakeOff_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateTakeOff);
    sizes->paramsSize = sizeof(EntityStateTakeOffParams);
}

// 0x82475EA8. The rotation that faces its target, or the one it has.
void entityStateTakeOff_GetFacingRotation(ActorState* state, Vec4* rotation)
{
    Entity* const entity = state->body->entity;
    float yaw;
    if (const TargetBox* const target = Target(entity))
        Vector3_ToYaw(&yaw, Minus(target->shape.base, entity->position));
    else
        yaw = Facing(entity);
    const float angles[3] = {0.0f, yaw, 0.0f};
    *rotation = Quat_Normalize(Quat_FromEuler(angles));
}

// 0x82475AC8
int32_t entityStateTakeOff_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateTakeOff*>(object);
    const auto* const own = static_cast<const EntityStateTakeOffParams*>(params);
    ActorBody* const body = self->body;
    self->afterState = StateByName(own->afterState);
    self->activeFlag = FlagByName(own->activeFlag);
    self->impulse = own->impulsePerMass * body->entity->mass;
    self->leaveSteps = 0;
    self->hangTime = own->hangTime;
    self->hangTimeLeft = own->hangTime;
    self->phase = 0;
    entityStateTakeOff_GetFacingRotation(self, &self->heldRotation);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    SetFlag(body, kActorBodyFlagIsTakingOff);
    return 1;
}

// 0x82475BC0. The Xbox leaves the params' flag set.
void entityStateTakeOff_Destroy(Object* object)
{
    ActorBody* const body = static_cast<EntityStateTakeOff*>(object)->body;
    if (body->physicsKind == 1 && body->mover)
    {
        body->mover->hasGoalPosition = 0;
        body->mover->hasGoalRotation = 0;
    }
    ClearFlag(body, kActorBodyFlagIsTakingOff);
}

// 0x82475C08
void entityStateTakeOff_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateTakeOff*>(object);
    self->runTime += entity->frameTime;
    switch (self->phase)
    {
    case 1:
        if (++self->leaveSteps > 3)
            self->phase = 2;
        break;
    case 2:
        if (entity->velocity.y <= 0.0f)
        {
            self->phase = 3;
            self->hangHeight = entity->position.y;
        }
        break;
    case 3:
        HoldAt(body, Vec4{entity->position.x, self->hangHeight, entity->position.z, entity->position.w});
        TurnTo(body, self->heldRotation);
        if (self->hangTimeLeft != 0.0f)
        {
            self->hangTimeLeft = CountDown(self->hangTimeLeft, entity->frameTime);
            if (self->hangTimeLeft == 0.0f)
                self->nextState = self->afterState;
        }
        break;
    default:
        break;
    }
}

// 0x82475DF0
void entityStateTakeOff_SetPhase(ActorState* state, int32_t phase)
{
    auto* const self = static_cast<EntityStateTakeOff*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->phase = phase;
    if (phase == 1)
    {
        PushUp(self, entity);
        TurnTo(body, self->heldRotation);
    }
    else if (phase == 3)
    {
        self->hangHeight = entity->position.y;
    }
}

// 0x82475D30
void entityStateTakeOff_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateTakeOff*>(object);
    if (self->phase == 0)
    {
        entityStateTakeOff_SetPhase(self, 1);
    }
    else if (self->phase == 1)
    {
        if (self->leaveSteps == 1)
            PushUp(self, entity);
        TurnTo(body, self->heldRotation);
    }
}

// 0x82475A58
const ObjectClass* EntityStateTakeOff_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateTakeOff_GetSize, entityStateTakeOff_Init,
                                                entityStateTakeOff_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateTakeOff_Step,
                                               entityStateTakeOff_LateStep};
    return &objectClass;
}

namespace
{
struct EntityStateWhirlwind : ActorState
{
    uint32_t spinCue;               // 0x60, the cue while it spins
    AudioEmitterHandle spinEmitter; // 0x64
    uint32_t endCue;                // 0x70, the one as it ends
    int32_t phase;                  // 0x74, its phase
    float spinTime;                 // 0x78, how long it spins
    float spinTimeLeft;             // 0x7C, and what's left of that
    float vortexStrength;           // 0x80, its vortex's four
    float vortexRadius;             // 0x84
    float vortexPower;              // 0x88
    float vortexInward;             // 0x8C
};
struct EntityStateWhirlwindParams : ActorStateParams
{
    struct Kind
    {
        float vortexStrength; // 0x00
        float vortexRadius;   // 0x04
        float vortexPower;    // 0x08
        float vortexInward;   // 0x0C
        float spinTime;       // 0x10
    };

    Kind kinds[5];    // 0xA8
    uint32_t spinCue; // 0x10C
    uint32_t endCue;  // 0x110
};
static_assert(sizeof(EntityStateWhirlwindParams) == 0x114);
} // namespace

// 0x82479F50. The Xbox gives its own 144 bytes.
void entityStateWhirlwind_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateWhirlwind);
    sizes->paramsSize = sizeof(EntityStateWhirlwindParams);
}

// 0x82479FD8
int32_t entityStateWhirlwind_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateWhirlwind*>(object);
    const auto* const own = static_cast<const EntityStateWhirlwindParams*>(params);
    ActorBody* const body = self->body;
    const EntityStateWhirlwindParams::Kind& kind = own->kinds[actorBody_GetSizeIndex(body)];
    self->vortexStrength = kind.vortexStrength;
    self->vortexRadius = kind.vortexRadius;
    self->vortexPower = kind.vortexPower;
    self->vortexInward = kind.vortexInward;
    self->spinTime = kind.spinTime;
    self->spinCue = own->spinCue;
    self->endCue = own->endCue;
    TurnTo(body, Facing(body->entity));
    self->phase = 0;
    return 1;
}

// 0x8247A500
void entityStateWhirlwind_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateWhirlwind*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    body->mover->hasGoalRotation = 0;
    DropAction(body);
    AudioEmitter_Release(&self->spinEmitter, true, 0);
    World_PlayCue(entity->world, &self->endCue, &entity->position, nullptr, 1.0f);
}

// 0x8247A778. Phase 1 starts its "Vortex" and its sound, phase 2 lets the vortex go.
void entityStateWhirlwind_SetPhase(ActorState* state, int32_t phase)
{
    auto* const self = static_cast<EntityStateWhirlwind*>(state);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    self->phase = phase;
    if (phase == 1)
    {
        void* const memory =
            hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(VortexAction), kActionMemoryClass);
        auto* const vortex =
            new (memory) VortexAction(entity->rigidBody, Vec4{0.0f, 1.0f, 0.0f, 0.0f}, self->vortexStrength, self->vortexRadius,
                                       self->vortexPower, self->vortexInward, HavokEntity_World(entity->rigidBody));
        vortex->memSizeAndFlags = sizeof(VortexAction);
        hkpArrayAction_AddEntity(vortex, entity->rigidBody);
        body->mover->action = vortex;
        body->mover->actionHoldCount = 1;
        self->spinTimeLeft = self->spinTime;
        self->spinEmitter = {nullptr, 0xFFFFFFFF, -1};
        AudioEmitter_PlayCue(&entity->world->audioWorkspace, &self->spinEmitter, &self->spinCue, entity, 4, &entity->position, nullptr,
                             1.0f);
    }
    else if (phase == 2)
    {
        --body->mover->actionHoldCount;
        if (body->mover->action)
            body->mover->deletesAction = 1;
        self->nextState = actorState_GetStandState(body);
    }
}

// 0x8247A5B8
void entityStateWhirlwind_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateWhirlwind*>(object);
    if (self->phase == 0)
    {
        entityStateWhirlwind_SetPhase(self, 1);
        return;
    }
    if (self->phase != 1)
        return;
    if (self->spinTimeLeft != 0.0f)
        self->spinTimeLeft = CountDown(self->spinTimeLeft, entity->frameTime);
    const TargetBox* const target = Target(entity);
    if (!target || self->spinTimeLeft <= 0.0f)
    {
        entityStateWhirlwind_SetPhase(self, 2);
        return;
    }
    float yaw;
    Vector3_ToYaw(&yaw, Minus(target->shape.base, entity->position));
    float sine;
    float cosine;
    Math_SinCos(yaw * 0.5f, &sine, &cosine);
    TurnTo(body, Vec4{0.0f, sine, 0.0f, cosine});
}

// 0x82479F68
const ObjectClass* EntityStateWhirlwind_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateWhirlwind_GetSize, entityStateWhirlwind_Init,
                                                entityStateWhirlwind_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateWhirlwind_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}
