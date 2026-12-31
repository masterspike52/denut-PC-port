#include "game/body_actions.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "core/frame_timer.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/avatars_banjoland_util.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/random_points.h"

using showdown_town::Vec4_Add;
using showdown_town::Vec4_AddScaled;
using showdown_town::Vec4_Dot3;
using showdown_town::Vec4_Length3;
using showdown_town::Vec4_Scaled;
using showdown_town::Vec4_Sub;

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr float kTwoPi = 6.2831855f;
constexpr float kLeastOffset = 0.001f;
constexpr float kFramesPerSecond = 60.0f;

void FreeAction(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

float Mass(void* body)
{
    return hkpRigidBody_getMass(HavokEntity_Motion(body));
}

Vec4 Gravity(void* body)
{
    return HavokWorld_Gravity(HavokEntity_World(body));
}

bool IsFixedOrKeyframed(const void* body)
{
    const uint8_t type = HavokEntity_MotionType(body);
    return type == kMotionFixed || type == kMotionKeyframed;
}
} // namespace

BlimpAction::BlimpAction() : HavokUnaryAction(nullptr, 0)
{
    lift = 8000.0f;
    timeSincePick = 0.0f;
    pickInterval = 5.0f;
    push = Vec4{};
    targetPush = Vec4{};
}

// 0x82335BB8 frees the chunk by its memSizeAndFlags.
void BlimpAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x82335C28. The Xbox wraps this in the Havok monitor's "TtBlimp" timer.
void BlimpAction::ApplyAction(const HavokStepInfo* step)
{
    constexpr float kMostPush = 1000.0f;
    constexpr float kClosing = 0.01f; // 0x821051C0
    timeSincePick += step->deltaTime;
    if (timeSincePick > pickInterval)
    {
        const float angle = Random_AngleInRange(0.0f, kTwoPi);
        targetPush = Vector3_MoveAlongAngles(Vec4{}, 0.0f, angle, banjoland::Random() * kMostPush);
        timeSincePick = 0.0f;
    }
    push = Vec4_AddScaled(push, Vec4_Sub(targetPush, push), Frame_ShareOver(kClosing, step->deltaTime, kXboxStepRate));
    const Vec4 force = Vec4_AddScaled(push, showdown_town::kUnitY, lift);
    HavokRigidBody_ApplyForce(entity, step->deltaTime, &force);
}

DoorSpringAction::DoorSpringAction(void* body, HavokReferencedObject* constraint, const Vec4& axis)
    : HavokUnaryAction(body, 0)
{
    strength = 3500.0f;
    damping = 500.0f;
    turnSpeed = 0.0f;
    hinge = constraint;
    torqueSize = 0.0f;
    name = "Door Spring";
    this->axis = axis;
    isTurningBack = 0;
}

// The deleting destructor is 0x823367B0, shared with other actions; it frees the chunk by its memSizeAndFlags.
void DoorSpringAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x82336810. The Xbox wraps this in the Havok monitor's "TtDoor Spring" timer.
void DoorSpringAction::ApplyAction(const HavokStepInfo* step)
{
    const float turn = -HavokConstraint_Results(hinge)[5];
    if (!(std::fabs(turn) >= kLeastOffset))
        return;
    const float speed = Vec4_Dot3(HavokRigidBody_AngularVelocity(entity), axis);
    turnSpeed = speed;
    isTurningBack = speed * turn < 0.0f;
    const Vec4 torque = Vec4_Scaled(axis, strength * turn - damping * speed);
    HavokRigidBody_ApplyTorque(entity, step->deltaTime, &torque);
    torqueSize = Vec4_Length3(torque);
}

FlowerSpringAction::FlowerSpringAction(void* body) : HavokUnaryAction(body, 0)
{
    strength = 3500.0f;
    damping = 500.0f;
    unk40 = 0.0f;
    unk44 = 0.0f;
    const Matrix44 transform = HavokRigidBody_Transform(body);
    hkQuaternion_setFromRotation(&startRotation, &transform);
    name = "Flower Spring";
}

void FlowerSpringAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x82337028. The Xbox only runs the Havok monitor's timer here.
void FlowerSpringAction::ApplyAction(const HavokStepInfo*)
{
}

// 0x82337100
GravityModifierAction::GravityModifierAction(void* body, float gravity) : HavokUnaryAction(body, 0)
{
    gravityFactor = gravity;
    lowFactor = 0.0f;
    highFactor = 0.0f;
    period = 0.0f;
    usesForcePoint = 0;
    swingTime = 0.0f;
    isActive = 1;
    name = "Gravity Modifier (ACTIVE)\n";
}

// 0x82337188
GravityModifierAction::GravityModifierAction(void* body, float low, float high, float period) : HavokUnaryAction(body, 0)
{
    lowFactor = low;
    highFactor = high;
    this->period = period;
    gravityFactor = low;
    swingTime = banjoland::Random() * period;
    usesForcePoint = 0;
    name = "Gravity Modifier (ACTIVE)\n";
    isActive = 1;
}

// 0x82337090 frees the chunk by its memSizeAndFlags.
void GravityModifierAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x82337270. The Xbox wraps this in the Havok monitor's "TtGravityModifier" timer.
void GravityModifierAction::ApplyAction(const HavokStepInfo* step)
{
    if (!isActive)
        return;
    void* const body = entity;
    const Vec4 weight = Vec4_Scaled(Gravity(body), Mass(body));
    if (period != 0.0f)
    {
        swingTime += step->deltaTime;
        if (swingTime > period)
            swingTime -= period;
        const float angle = Math_Remap(swingTime, 0.0f, period, 0.0f, kTwoPi);
        gravityFactor = Math_Remap(Math_PolynomialCos(angle), -1.0f, 1.0f, lowFactor, highFactor);
    }
    const Vec4 force = Vec4_Scaled(weight, gravityFactor);
    if (usesForcePoint)
        HavokRigidBody_ApplyForceAtPoint(body, &forcePoint, &force, step->deltaTime);
    else
        HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
}

// 0x82337438. The Xbox gives it no name.
HoverAction::HoverAction(void* body, void* owner) : HavokUnaryAction(body, 0)
{
    this->owner = owner;
    lift = 0.0f;
    horizontalSpeedKept = 0.96f;
    bobs = 1;
    turnSpeedKept = 0.96f;
    verticalSpeedKept = 0.98f;
    bobSize = 0.1f;
    bobRate = 0.3f;
    bobPhase = banjoland::Random();
    targetVelocity = Vec4{};
    stepForce = Vec4{};
    targetAngularVelocity = Vec4{};
    lastTargetVelocity = Vec4{};
}

void HoverAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x82337548. The Xbox wraps this in the Havok monitor's "TtHover" timer.
void HoverAction::ApplyAction(const HavokStepInfo* step)
{
    void* const body = entity;
    if (HavokEntity_MotionType(body) == kMotionKeyframed)
        return;
    const Vec4 velocity = Vec4_Add(HavokRigidBody_LinearVelocity(body), Vec4_Sub(targetVelocity, lastTargetVelocity));
    hkpRigidBody_setLinearVelocity(body, &velocity);
    lastTargetVelocity = targetVelocity;
    const Vec4 relative = Vec4_Sub(velocity, targetVelocity);
    const float deltaTime = step->deltaTime;
    const float frames = deltaTime * kFramesPerSecond;
    if (horizontalSpeedKept != 1.0f)
    {
        const float lost = 1.0f - static_cast<float>(std::pow(horizontalSpeedKept, frames));
        Vec4 force = Vec4_Scaled(relative, -(Mass(body) / deltaTime * lost));
        force.y = 0.0f;
        HavokRigidBody_ApplyForce(body, deltaTime, &force);
    }
    if (verticalSpeedKept != 1.0f)
    {
        const float lost = 1.0f - static_cast<float>(std::pow(verticalSpeedKept, frames));
        Vec4 force = Vec4_Scaled(relative, -(Mass(body) / deltaTime * lost));
        force.x = 0.0f;
        force.z = 0.0f;
        HavokRigidBody_ApplyForce(body, deltaTime, &force);
    }
    if (bobs)
    {
        bobPhase += bobRate * deltaTime;
        const float weights = bobSize * std::sin(bobPhase * kTwoPi) + lift;
        const Vec4 force = Vec4_Scaled(Gravity(body), -(Mass(body) * weights));
        HavokRigidBody_ApplyForce(body, deltaTime, &force);
    }
    if (Vec4_Length3(stepForce) > 0.0f)
    {
        HavokRigidBody_ApplyForce(body, deltaTime, &stepForce);
        stepForce = Vec4{};
    }
    if (turnSpeedKept != 1.0f)
    {
        const Vec4 angular = HavokRigidBody_AngularVelocity(body);
        const float gained = 1.0f - static_cast<float>(std::pow(turnSpeedKept, frames));
        const Vec4 turned = Vec4_AddScaled(angular, Vec4_Sub(targetAngularVelocity, angular), gained);
        hkpRigidBody_setAngularVelocity(body, &turned);
    }
}

// 0x823394E8
RotateAction::RotateAction(HavokReferencedObject* hinge) : HavokArrayAction(0)
{
    constexpr float kMostForce = 1000000.0f;
    constexpr float kTau = 0.8f;
    constexpr float kNoLimit = 1.0e14f;
    this->hinge = hinge;
    speed = 0.0f; // left as it is on the Xbox
    name = "Rotate";
    void* const motor = HavokVelocityMotor_New(-kMostForce, kMostForce, kTau, 1.0f);
    hkpLimitedHingeConstraintData_SetMotor(hinge, motor);
    hkReferencedObject_removeReference(motor);
    HavokLimitedHinge_SetAngleLimits(hinge, -kNoLimit, kNoLimit);
}

// 0x82339418 frees the chunk by its memSizeAndFlags.
void RotateAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x82339618. The Xbox wraps this in the Havok monitor's "TtRotate" timer.
void RotateAction::ApplyAction(const HavokStepInfo*)
{
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const constraint = hkpEntity_GetConstraint(entities[i], 0);
        if (!constraint || HavokConstraint_Data(constraint) != hinge)
            continue;
        hkpLimitedHingeConstraintData_SetMotorEnabled(hinge, constraint, true);
        HavokLimitedHinge_SetMotorTarget(hinge, speed);
    }
}

// 0x8233BEF0
VortexAction::VortexAction(void* owner, const Vec4& axis, float strength, float radius, float power, float inward,
                             void* world)
    : HavokArrayAction(0)
{
    constexpr uint32_t kFilterInfo = 3;
    const float reach = std::fabs(radius);
    this->strength = strength;
    this->owner = owner;
    this->radius = radius;
    this->power = power;
    this->inward = inward;
    this->axis = axis;
    localBox[0] = Vec4{-reach, -reach, -reach, -reach};
    localBox[1] = Vec4{reach, reach, reach, reach};
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokAabbPhantom),
                                                      kPhantomMemoryClass);
    phantom = new (memory) HavokAabbPhantom(localBox, kFilterInfo);
    phantom->memSizeAndFlags = sizeof(HavokAabbPhantom);
    hkpWorld_AddPhantom(world, phantom);
    name = "Vortex";
}

// 0x8233BE78
VortexAction::~VortexAction()
{
    if (t_threadContext.world)
        hkpWorld_RemovePhantom(t_threadContext.world, phantom);
    hkReferencedObject_removeReference(phantom);
}

void VortexAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x8233BFD8. The Xbox wraps this in the Havok monitor's "TtVortex" timer.
void VortexAction::ApplyAction(const HavokStepInfo* step)
{
    const Vec4 centre = HavokEntity_Position(owner);
    const Vec4 aabb[2] = {Vec4_Add(centre, localBox[0]), Vec4_Add(centre, localBox[1])};
    hkpAabbPhantom_SetAabb(phantom, aabb);
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const body = entities[i];
        if (!body || IsFixedOrKeyframed(body) || body == owner)
            continue;
        const Vec4 offset = Vec4_Sub(HavokEntity_Position(body), centre);
        const float distance = Vec4_Length3(offset);
        if (distance == 0.0f || !(distance < radius))
            continue;
        const Vec4 outward = Vec4_Scaled(offset, 1.0f / distance);
        const float strength = this->strength * static_cast<float>(std::pow(distance, power));
        const Vec4 force = Vec4_Scaled(Vec4_AddScaled(Vec3_Cross(axis, outward), outward, -inward), strength);
        HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
    }

    // The next step's list: its owner, then every entity overlapping the phantom now.
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const body = entities[i];
        if (body == owner)
            continue;
        if (void* const world = HavokAction_World(this))
            hkpWorld_DetachActionFromEntity(world, this, body);
        hkReferencedObject_removeReference(body);
    }
    entityCount = 0;
    if ((capacityAndFlags & kHavokArrayCapacityMask) == 0)
        hkArrayUtil__reserveMore(&entities, sizeof(void*));
    entities[entityCount++] = owner;
    const int32_t overlaps = HavokPhantom_OverlapCount(phantom);
    for (int32_t i = 0; i < overlaps; ++i)
        hkpArrayAction_AddEntity(this, HavokCollidable_Entity(HavokPhantom_OverlapCollidable(phantom, i)));
}

WeightPlatformAction::WeightPlatformAction(void* body, HavokReferencedObject* constraint, const Vec4& axis, float strength,
                             float damping)
    : HavokUnaryAction(body, 0)
{
    this->strength = strength;
    this->damping = damping;
    maxForce = 10000.0f;
    speed = 0.0f;
    offset = 0.0f;
    springForce = 0.0f;
    this->constraint = constraint;
    this->axis = axis;
    springActs = true;
    name = "Weight Platform";
}

void WeightPlatformAction::operator delete(void* p, std::size_t size)
{
    FreeAction(p, size);
}

// 0x8233C350. The Xbox wraps this in the Havok monitor's "TtWeight Platform" timer.
void WeightPlatformAction::ApplyAction(const HavokStepInfo* step)
{
    const float offset = HavokConstraint_Results(constraint)[15];
    this->offset = offset;
    if (!(std::fabs(offset) >= kLeastOffset) || !std::isfinite(offset))
        return;
    void* const body = entity;
    hkpEntity_Activate(body);
    if (springActs)
    {
        const float speed = Vec4_Dot3(HavokRigidBody_LinearVelocity(body), axis);
        this->speed = speed;
        springForce = std::clamp(strength * offset - damping * speed, -maxForce, maxForce);
        const Vec4 force = Vec4_Scaled(axis, springForce);
        HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
    }
    const Vec4 lift = Vec4_Scaled(axis, -Vec4_Dot3(Gravity(body), axis) * Mass(body));
    HavokRigidBody_ApplyForce(body, step->deltaTime, &lift);
}

// 0x8234ADF0
void HavokRigidBody_ApplyForceAtPoint(void* body, const Vec4* point, const Vec4* force, float deltaTime)
{
    hkpEntity_Activate(body);
    HavokMotion_ApplyPointForce(HavokEntity_Motion(body), deltaTime, force, point);
}
