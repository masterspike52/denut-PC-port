#include "game/actor_parts.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "game/actor_net_states.h"
#include "game/anim_layers.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "libraries/havok.h"

namespace
{
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kDegreesToRadians = 0.017453292f;
constexpr float kTickSeconds = 1.0f / 300.0f;
constexpr uint8_t kBodyOnGround = 0x80;  // in ActorBodyFlags::flags56
constexpr uint8_t kStateNoGravity = 0x8; // in ActorBodyFlags::flags88
constexpr uint8_t kRootTranslates = 0x70;

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

bool IsZero3(const Vec4& v)
{
    return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f;
}

bool Within3(const Vec4& v, float epsilon)
{
    return std::fabs(v.x) <= epsilon && std::fabs(v.y) <= epsilon && std::fabs(v.z) <= epsilon;
}

Vec4 TargetVelocity(const ActorBody* body)
{
    return Vec4{body->targetVelocity[0], body->targetVelocity[1], body->targetVelocity[2], 0.0f};
}

float WrapAngleDelta(float delta)
{
    if (std::fabs(delta) > kPi)
        delta += delta <= 0.0f ? kTwoPi : -kTwoPi;
    return delta;
}

// 0x823AC288, for one component: the gap times rate, held within the most it may be.
float AccelerationToward(float target, float from, float rate, float maxAcceleration)
{
    return std::clamp((target - from) * rate, -maxAcceleration, maxAcceleration);
}

// 0x823AC310, for one component:the target once the step reaches or passes it, or comes within 1e-5.
float SnapToTarget(float target, float from, float to)
{
    const bool crossed = (from < target && to > target) || (from > target && to < target);
    return crossed || std::fabs(to - target) < 1e-5f ? target : to;
}

void AddFrameTime(Object* object, const Entity* entity)
{
    static_cast<ActorMove*>(object)->runTime += entity->frameTime;
}

// actorState_Step as a move's step, the native layouts keeping their times apart.
void MoveOnlyTimes(Object* object, ActorBody*, Entity* entity, GameWorld*, WorldPad*)
{
    AddFrameTime(object, entity);
}
} // namespace

// 0x82462560. The Xbox gives its own 96 bytes.
void actorState_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ActorState);
    sizes->paramsSize = sizeof(ActorStateParams);
}

// 0x822742F8
int32_t actorState_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<ActorState*>(object);
    const auto* const own = static_cast<const ActorStateParams*>(params);
    auto* const body = reinterpret_cast<ActorBody*>(Caff_Pointer(own->body));
    self->body = body;
    body->previousBodyMode = body->bodyMode;
    body->bodyMode = own->bodyMode;
    if (body->physicsKind == 1)
        body->mover->isPowered = body->bodyMode == 1 || body->bodyMode == 3 || body->bodyMode == 4;
    body->isTilted = own->isTilted;
    self->noGravity = own->noGravity;
    self->setsWaterMedium = own->setsWaterMedium;
    self->savedGravityScale = body->gravityScale;
    self->savedMedium = body->medium;
    if (self->noGravity || own->bodyMode == 4)
        body->flags->flags88 |= kStateNoGravity;
    if (self->noGravity)
    {
        body->gravityScale = 0.0f;
        if (self->setsWaterMedium)
            body->medium = 1;
    }
    if (own->bodyMode == 3)
        body->gravityScale = 4.0f;
    self->savedCameraMode = body->cameraMode;
    self->cameraMode = own->cameraMode;
    if (own->cameraMode)
    {
        body->previousCameraMode = body->cameraMode;
        body->cameraMode = own->cameraMode;
    }
    return 1;
}

// 0x821B3AD0
void actorState_Destroy(Object* object)
{
    const auto* const self = static_cast<const ActorState*>(object);
    ActorBody* const body = self->body;
    body->gravityScale = self->savedGravityScale;
    body->medium = self->savedMedium;
    body->flags->flags88 &= static_cast<uint8_t>(~kStateNoGravity);
    if (self->cameraMode)
    {
        body->previousCameraMode = body->cameraMode;
        body->cameraMode = self->savedCameraMode;
    }
}

// 0x8223A158
void actorState_HandleMessage(Object*, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgActorStateCreateNetSyncData)
        static_cast<WorldMessageStateNetSync*>(message)->syncData = ActorNetObjVDTStateDefault_Create();
}

// 0x82462768
void actorState_Step(Object* object, ActorBody*, Entity* entity, GameWorld*, WorldPad*)
{
    static_cast<ActorState*>(object)->runTime += entity->frameTime;
}

// 0x82281A10
const ObjectClass* ActorState_GetClass()
{
    static const ActorPartClass objectClass = {
        {actorState_GetSize, actorState_Init, actorState_Destroy, actorState_HandleMessage, nullptr},
        actorState_Step,
        ObjectClass_DoNothing};
    return &objectClass;
}

// 0x8243ECB8. The Xbox gives its own 60 bytes.
void actorMove_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(ActorMove);
    sizes->paramsSize = sizeof(ActorMoveParams);
}

// 0x821B3AB0
int32_t actorMove_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<ActorMove*>(object);
    self->body = reinterpret_cast<ActorBody*>(Caff_Pointer(static_cast<const ActorMoveParams*>(params)->body));
    self->entity = self->body->entity;
    return 1;
}

// 0x8227EA80
void actorMove_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    actorMove_MoveEntity(static_cast<ActorMove*>(object), body, entity, nullptr, 0);
}

// 0x8227EA10
const ObjectClass* ActorMove_GetClass()
{
    static const ActorPartClass objectClass = {
        {actorMove_GetSize, actorMove_Init, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        MoveOnlyTimes,
        actorMove_LateStep};
    return &objectClass;
}

// 0x822399D8
void Actor_SetVelocity(ActorBody* body, const Vec4* velocity, bool force)
{
    Entity* const entity = body->entity;
    const bool local = entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
    if (local || force)
        entity->velocity = *velocity;
}

// 0x8222F8C8
bool Entity_GetRootMotion(const Entity* entity, Vec4* out)
{
    if (!entity->animSlots)
        return false;
    RootTransform* root;
    Pose_GetRootTransform(entity->animSlots->pose, &root);
    if (!(root->flags & kRootTranslates))
        return false;
    *out = Scale(Vec4{root->translation[0], root->translation[1], root->translation[2], 0.0f}, entity->modelScale * entity->scaleZ);
    return true;
}

// 0x8222F988. The fall is held to the body's minVelocityY first; the root's step takes gravity too, with
// noGravityOnGround set only while the body is off the ground.
void actorMove_MoveEntity(ActorMove* move, ActorBody* body, Entity* entity, ActorMoveDeltaCallback callback,
                          int32_t noGravityOnGround)
{
    const Vec4 start = body->entity->wantedPosition;
    Vec4 velocity = body->entity->velocity;
    if (velocity.y < body->minVelocityY)
    {
        velocity.y = body->minVelocityY;
        Actor_SetVelocity(body, &velocity, false);
    }

    Vec4 delta;
    if (!body->ignoresRootMotion && Entity_GetRootMotion(entity, &delta))
    {
        delta = Vector3_RotateByEuler(body->rootMotionAngles, delta);
        if (!(noGravityOnGround && (body->flags->flags56 & kBodyOnGround)) && body->rootMotionAngles[0] >= 0.0f)
        {
            const float gravity = body->entity->world->gravityScale * body->gravityScale;
            delta.y += gravity * (entity->frameTime * entity->frameTime);
        }
    }
    else
    {
        delta = Scale(velocity, entity->frameTime);
    }

    if (callback)
        callback(move, body, &delta);
    body->entity->wantedPosition = Add(start, delta);
}

// 0x82239818
void Vector3_AccelerateToward(Vec4* velocity, const Vec4* target, float rate, float maxAcceleration,
                          const GameWorld* world)
{
    const auto step = [&](float from, float to, float seconds)
    {
        return SnapToTarget(to, from, from + AccelerationToward(to, from, rate, maxAcceleration) * seconds);
    };
    for (float left = world->stepTicks; left > 0.0f; left -= 1.0f)
    {
        const float seconds = std::min(left, 1.0f) * kTickSeconds;
        velocity->x = step(velocity->x, target->x, seconds);
        velocity->y = step(velocity->y, target->y, seconds);
        velocity->z = step(velocity->z, target->z, seconds);
    }
}

// 0x822105C0. An axis its anim player's root turns keeps its angle.
bool actorBody_GetNextTurnAngles(ActorBody* body, float* out)
{
    if (!body->turnsByRecords)
        return false;
    Entity* const entity = body->entity;
    float current[3];
    Entity_GetWorldAngles(entity, current);
    float target[3];
    QuaternionToAngles(entity->wantedRotation, target);
    if (entity->animPlayer)
    {
        RootTransform* root;
        Pose_GetRootTransform(entity->animPlayer->pose, &root);
        for (int32_t axis = 0; axis < 3; ++axis)
        {
            if (root->flags & (1 << axis))
                target[axis] = current[axis];
        }
    }
    for (int32_t axis = 0; axis < 3; ++axis)
    {
        const float* const record = body->turnRecords[body->turnRecordIndex + axis * 2];
        out[axis] = Angle_EaseToward(current[axis], target[axis], record[0], record[1], record[2],
                                         entity->frameTime);
    }
    return true;
}

// 0x8243ECD0. Falls, its body then heading for what it falls at.
void entityMoveKnockDown_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    AddFrameTime(object, entity);
    Vec4 velocity = body->entity->velocity;
    velocity.y += body->entity->world->gravityScale * body->gravityScale * body->entity->frameTime;
    Vector3_Store(body->targetVelocity, velocity);
    Actor_SetVelocity(body, &velocity, false);
}

// 0x821C11C8
const ObjectClass* EntityMoveKnockDown_GetClass()
{
    static const ActorPartClass objectClass = {
        {actorMove_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        entityMoveKnockDown_Step,
        actorMove_LateStep};
    return &objectClass;
}

// 0x822F0398
void entityMoveXYZnoG_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    AddFrameTime(object, entity);
    Vec4 velocity = body->entity->velocity;
    const Vec4 target = TargetVelocity(body);
    Vector3_AccelerateToward(&velocity, &target, body->velocityGain, body->maxAcceleration, body->entity->world);
    Actor_SetVelocity(body, &velocity, false);
}

// 0x822F0328
const ObjectClass* EntityMoveXYZnoG_GetClass()
{
    static const ActorPartClass objectClass = {
        {actorMove_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        entityMoveXYZnoG_Step,
        actorMove_LateStep};
    return &objectClass;
}

// 0x822398C8. In mode 2 gravity is off too on ground whose flags have 0x400000.
void entityMoveXZGravity_UpdateVelocity(ActorBody* body, int32_t a, int32_t b)
{
    Entity* const entity = body->entity;
    const GameWorld* const world = entity->world;
    Vec4 velocity = entity->velocity;
    const Vec4 target = TargetVelocity(body);
    const float fall = velocity.y;
    Vector3_AccelerateToward(&velocity, &target, body->velocityGain, body->maxAcceleration, world);
    if (!b)
        velocity.y = fall;

    const bool onGround = (body->flags->flags56 & kBodyOnGround) != 0;
    const bool held = onGround && body->bodyMode == 2 && body->contacts[0].isHit && (body->contacts[0].contactFlags & 0x400000);
    if (!(a && onGround) && !entity->isHeld && !held)
        velocity.y += world->gravityScale * body->gravityScale * entity->frameTime;
    Actor_SetVelocity(body, &velocity, false);
}

// 0x823A4900. Not a function in the IDB: slows a step into the slope the body stands on, by up to 0.3.
void entityMoveXZGravity_SlowOnSlope(ActorMove*, ActorBody* body, Vec4* delta)
{
    if (IsZero3(*delta) || !(body->flags->flags56 & kBodyOnGround) || !body->contacts[0].isHit)
        return;
    const float into = Dot3(Vec3_Normalize(Vec4{delta->x, 0.0f, delta->z, 0.0f}), body->contacts[0].normal);
    if (into >= 0.0f)
        return;
    const float scale = std::max(into, -0.3f) + 1.0f;
    delta->x *= scale;
    delta->z *= scale;
}

// 0x822F04A0
void entityMoveXZGravity_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    AddFrameTime(object, entity);
    entityMoveXZGravity_UpdateVelocity(body, 0, 0);
}

// 0x822F04C8
void entityMoveXZGravity_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    actorMove_MoveEntity(static_cast<ActorMove*>(object), body, entity, entityMoveXZGravity_SlowOnSlope, 0);
}

// 0x822F0430
const ObjectClass* EntityMoveXZGravity_GetClass()
{
    static const ActorPartClass objectClass = {
        {actorMove_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        entityMoveXZGravity_Step,
        entityMoveXZGravity_LateStep};
    return &objectClass;
}

// 0x8243ED78. The Xbox gives its own 68 bytes.
void entityMoveXZGravityEx_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityMoveXZGravityEx);
    sizes->paramsSize = sizeof(EntityMoveXZGravityExParams);
}

// 0x8243ED90
int32_t entityMoveXZGravityEx_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityMoveXZGravityEx*>(object);
    const auto* const own = static_cast<const EntityMoveXZGravityExParams*>(params);
    self->noGravityOnGround = own->noGravityOnGround;
    self->controlsVertical = own->controlsVertical;
    return 1;
}

// 0x8243EDB0
void entityMoveXZGravityEx_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    const auto* const self = static_cast<const EntityMoveXZGravityEx*>(object);
    AddFrameTime(object, entity);
    entityMoveXZGravity_UpdateVelocity(body, self->noGravityOnGround, self->controlsVertical);
}

// 0x8243EDD8
void entityMoveXZGravityEx_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityMoveXZGravityEx*>(object);
    actorMove_MoveEntity(self, body, entity, nullptr, self->noGravityOnGround);
}

// 0x82205BE0
const ObjectClass* EntityMoveXZGravityEx_GetClass()
{
    static const ActorPartClass objectClass = {{entityMoveXZGravityEx_GetSize, entityMoveXZGravityEx_Init,
                                                ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
                                               entityMoveXZGravityEx_Step,
                                               entityMoveXZGravityEx_LateStep};
    return &objectClass;
}

// 0x822EFAA8. The Xbox gives its own 96 bytes.
void entityMoveActuatorXYZnoG_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityMoveActuatorXYZnoG);
    sizes->paramsSize = sizeof(ActorMoveParams);
}

// 0x822EFB30
void entityMoveActuatorXYZnoG_Destroy(Object* object)
{
    const auto* const self = static_cast<const EntityMoveActuatorXYZnoG*>(object);
    if (self->body->physicsKind != 1)
        return;
    Entity* const entity = self->body->entity;
    entity->hasNewTarget = 0;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
}

// 0x822EFB60. Keeps its own velocity, then hands its entity's actuator where that and the turn take it.
void entityMoveActuatorXYZnoG_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityMoveActuatorXYZnoG*>(object);
    AddFrameTime(object, entity);
    Vec4 velocity = self->velocity;
    const Vec4 target = TargetVelocity(body);
    actorBody_GetNextTurnAngles(body, self->targetAngles);
    Vector3_AccelerateToward(&velocity, &target, body->velocityGain, body->maxAcceleration, body->entity->world);
    Actor_SetVelocity(body, &velocity, false);
    self->velocity = velocity;
    entityMoveActuatorXYZnoG_SetActuatorTarget(body, self);
}

// 0x822EFC18
void entityMoveActuatorXYZnoG_SetActuatorTarget(ActorBody* body, const EntityMoveActuatorXYZnoG* move)
{
    Entity* const entity = body->entity;
    entity->hasNewTarget = 1;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
    entity->movesToTarget = 1;
    entity->turnsToTarget = 1;
    entity->targetLinearDamping = 1.0f; // flt_82D9B314
    entity->targetLinearSmoothing = 0.1f;              // flt_82D9B318
    entity->targetLinearPeriod = 0.0f;  // flt_82D9B31C
    entity->targetAngularDamping = 1.0f;
    entity->targetTorqueSmoothing = 0.1f;
    entity->targetAngularPeriod = 0.0f;
    entity->targetPosition = Add(entity->position, Scale(entity->velocity, entity->frameTime));
    entity->targetRotation = Quat_Normalize(Quat_FromEuler(move->targetAngles));
}

// 0x822EFAC0
const ObjectClass* EntityMoveActuatorXYZnoG_GetClass()
{
    static const ActorPartClass objectClass = {{entityMoveActuatorXYZnoG_GetSize, ObjectClass_ReturnOne,
                                                entityMoveActuatorXYZnoG_Destroy, ObjectClass_DoNothing, nullptr},
                                               entityMoveActuatorXYZnoG_Step,
                                               actorMove_LateStep};
    return &objectClass;
}

// 0x822F0100. The Xbox gives its own 92 bytes.
void entityMoveSpecOSpy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityMoveSpecOSpy);
    sizes->paramsSize = sizeof(EntityMoveSpecOSpyParams);
}

// 0x822F0188
int32_t entityMoveSpecOSpy_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityMoveSpecOSpy*>(object);
    const auto* const own = static_cast<const EntityMoveSpecOSpyParams*>(params);
    self->fullThrottleCosine = Math_PolynomialCos(own->fullThrottleAngle);
    self->noThrottleCosine = Math_PolynomialCos(own->noThrottleAngle);
    self->fullBrakeCosine = Math_PolynomialCos(own->fullBrakeAngle);
    self->noBrakeCosine = Math_PolynomialCos(own->noBrakeAngle);
    self->unk48 = own->unkA0;
    void* const asset = Asset_Get(&own->settingsAsset, 0);
    std::memcpy(self->body->mover->specospyParams, asset, sizeof(self->body->mover->specospyParams));
    Asset_Release(asset);
    return 1;
}

// 0x822F0218
void entityMoveSpecOSpy_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityMoveSpecOSpy*>(object);
    actorMove_MoveEntity(self, body, entity, nullptr, 0);

    float throttle = 0.0f;
    float roll = 0.0f;
    float lift = 0.0f;
    float yaw = 0.0f;
    float pitch = 0.0f;
    Entity* const own = body->entity;
    entityMoveSpecOSpy_GetControls(own, own->pad, nullptr, self->noThrottleCosine, self->fullThrottleCosine, self->noBrakeCosine, self->fullBrakeCosine, 0.0f,
                            body->flySpeed * body->speedLimitScale * body->speedScale, 65.0f, own->entityKind == 5 ? 1.0f : 0.2f, 0, 0,
                            &throttle, &roll, &lift, &yaw, &pitch);
    ActorRigidMover* const out = body->mover;
    out->throttle = throttle;
    out->pitch = pitch;
    out->yaw = yaw;
    out->roll = roll;
    out->lift = lift;
    Entity_LimitBodySpeed(entity);
}

// 0x822F0118
const ObjectClass* EntityMoveSpecOSpy_GetClass()
{
    static const ActorPartClass objectClass = {{entityMoveSpecOSpy_GetSize, entityMoveSpecOSpy_Init,
                                                ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
                                               MoveOnlyTimes,
                                               entityMoveSpecOSpy_LateStep};
    return &objectClass;
}

// 0x823A9890. The pad's sticks already hold a direction here: the left's y as x and its x as z, the right's y as y.
// The outputs it has nothing for are left alone.
void entityMoveSpecOSpy_GetControls(Entity* entity, const WorldPad* pad, const Vec4* direction, float noThrottleCosine, float fullThrottleCosine,
                             float noBrakeCosine, float fullBrakeCosine, float minSpeed, float maxSpeed, float maxPitch, float maxLift,
                             int32_t reversed, int32_t level, float* throttle, float* roll, float* lift, float* yaw,
                             float* pitch)
{
    const PadSample& sample = pad->state.samples[pad->state.latestIndex];
    float push = std::sqrt(sample.leftX * sample.leftX + sample.leftY * sample.leftY);
    if (reversed)
        push *= -sample.leftTrigger;

    Vec4 input = Vec3_Normalize(Vec4{sample.leftY, sample.rightY, sample.leftX, 0.0f});
    Vec4 forward = Scale(entity->transform.r[2], 1.0f / (entity->modelScale * entity->scaleZ));
    if (level)
    {
        forward.y = input.y;
        forward = Vec3_Normalize(forward);
    }
    const bool hasInput = !Within3(input, 0.001f);

    float length = 0.0f;
    bool given = false;
    if (direction && Length3(*direction) != 0.0f)
    {
        length = Length3(*direction);
        input = *direction;
        given = true;
    }

    float speedUp = 0.0f;
    float brake = 0.0f;
    if (hasInput)
    {
        const float facing = Dot3(forward, input);
        brake = Math_Remap(facing, fullBrakeCosine, noBrakeCosine, 1.0f, 0.0f);
        speedUp = Math_Remap(facing, noThrottleCosine, fullThrottleCosine, 0.0f, 1.0f) * push;
    }

    const float forwardSpeed = Dot3(entity->velocity, forward);
    const float speed = forwardSpeed > 0.0f ? Length3(entity->velocity) : 0.0f;
    const bool backward = forwardSpeed < 0.0f;
    if (backward && !reversed)
        brake = 0.0f;

    if (given && !backward)
    {
        *throttle = Math_Remap(length, 0.0f, 1.0f, -0.5f, -1.0f);
    }
    else if (speed < minSpeed)
    {
        *throttle = push;
    }
    else if (speed > maxSpeed)
    {
        *throttle = -push;
    }
    else if (!IsZero3(input))
    {
        if (length != 0.0f && !backward)
        {
            speedUp = 0.0f;
            brake = push;
        }
        *throttle = std::clamp(*throttle + speedUp - brake, -1.0f, 1.0f);
    }

    if (!hasInput)
        return;
    *lift = given ? direction->y : std::clamp(input.y, -maxLift, maxLift);

    const Vec4 flatForward{forward.x, 0.0f, forward.z, 0.0f};
    const Vec4 flatInput{input.x, 0.0f, input.z, 0.0f};
    const float angle = Math_Acos(Dot3(flatForward, flatInput));
    if (angle <= 0.78539819f)
    {
        const Vec4 side = Vec3_Cross(flatForward, Vec4{0.0f, -1.0f, 0.0f, 0.0f});
        const float turn = Length3(Scale(flatInput, Math_PolynomialSin(angle)));
        *roll = turn * (Dot3(flatInput, side) > 0.0f ? 0.2f : -0.2f);
    }
    *pitch = entityMoveSpecOSpy_GetClampedPitchDelta(entity, input, maxPitch);
    *yaw = entityMoveSpecOSpy_GetYawDeltaToDir(entity, input);
}

// 0x823A9E38. Past the limit on both sides it returns degrees less radians, as the game does.
float entityMoveSpecOSpy_GetClampedPitchDelta(Entity* entity, const Vec4& direction, float maxPitch)
{
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    float target = 0.0f;
    Vector3_PitchAngle(&target, Vec3_Normalize(direction));
    float delta = WrapAngleDelta(target - angles[0]);

    const float limit = maxPitch * kDegreesToRadians;
    if (std::fabs(target) > limit)
        delta = (target <= 0.0f ? -limit : limit) - angles[0];
    const float currentDegrees = angles[0] / kDegreesToRadians;
    const float targetDegrees = target / kDegreesToRadians;
    if (currentDegrees > maxPitch && targetDegrees > maxPitch)
        return (-maxPitch - angles[0]) * 0.05f;
    if (currentDegrees < -maxPitch && targetDegrees < -maxPitch)
        return (maxPitch - angles[0]) * 0.05f;
    return delta;
}

// 0x823A9F80
float entityMoveSpecOSpy_GetYawDeltaToDir(Entity* entity, const Vec4& direction)
{
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    float target = 0.0f;
    Vector3_ToYaw(&target, Vec3_Normalize(direction));
    return WrapAngleDelta(target - angles[1]);
}

// 0x82548470
void Entity_LimitBodySpeed(Entity* entity)
{
    const Vec4 velocity = HavokRigidBody_LinearVelocity(entity->rigidBody);
    const ActorBody* const body = entity->body;
    const float scale = body->speedLimitScale * body->speedScale;
    float maxSpeed;
    if (body->bodyMode == 2)
        maxSpeed = body->carrySpeedScale * scale * body->runSpeed;
    else if (body->bodyMode == 1)
        maxSpeed = body->flySpeed * scale;
    else
        maxSpeed = body->carrySpeedScale * scale * body->swimSpeed;

    const Vec4 target = TargetVelocity(body);
    if (!Within3(target, 0.01f))
        maxSpeed = std::min(maxSpeed, Length3(target));
    if (Length3(velocity) <= maxSpeed)
        return;
    const Vec4 slower = Scale(Vec3_Normalize(velocity), maxSpeed);
    const Vec4 impulse = Scale(Vec4{slower.x - velocity.x, slower.y - velocity.y, slower.z - velocity.z, 0.0f},
                               entity->mass * 1.1f);
    hkpRigidBody_applyLinearImpulse(entity->rigidBody, &impulse);
}
