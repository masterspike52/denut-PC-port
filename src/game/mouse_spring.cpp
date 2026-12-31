#include "game/mouse_spring.h"

#include <cmath>
#include <new>

#include "core/frame_timer.h"
#include "core/thread_context.h"
#include "game/avatars_showdown_town_util.h"
#include "game/worlds.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr float kDamping = 0.5f;
constexpr float kElasticity = 0.3f;
constexpr float kMostAcceleration = 250.0f;
constexpr float kKeptSpeed = 0.95f;
constexpr float kInvertEpsilon = 1.0e-7f; // flt_82109FF8
} // namespace

// 0x82338950
HavokActionMouseSpring::HavokActionMouseSpring(void* body) : HavokUnaryAction(body, 0)
{
    localPoint = Vec4{};
    target = Vec4{};
    damping = kDamping;
    elasticity = kElasticity;
    maxAcceleration = kMostAcceleration;
    keptSpeed = kKeptSpeed;
    shapeKey = -1;
    name = "havokActionMouseSpring";
}

// 0x823389F0
HavokActionMouseSpring::HavokActionMouseSpring(const Vec4* point, const Vec4* goal, void* body)
    : HavokUnaryAction(body, 0)
{
    localPoint = *point;
    target = *goal;
    damping = kDamping;
    elasticity = kElasticity;
    keptSpeed = kKeptSpeed;
    maxAcceleration = kMostAcceleration;
    shapeKey = -1;
    if (void* const world = HavokEntity_World(body))
    {
        HavokSphereShape sphere;
        hkpSphereShape_ctor(&sphere, 1.0f);
        const Matrix44 at{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, *goal}};
        HavokCollidable collidable;
        hkpCollidable_Ctor(&collidable, &sphere, &at);
        HavokClosestCdPointCollector collector;
        HavokWorld_GetClosestPoints(world, &collidable, body, &collector);
        if (collector.castRoot)
            shapeKey = static_cast<int32_t>(collector.hitShapeKey);
    }
    name = "havokActionMouseSpring";
}

void HavokActionMouseSpring::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82338C80. The impulse gives the point the velocity wanted, through the inverse of the body's response there.
void HavokActionMouseSpring::ApplyAction(const HavokStepInfo* step)
{
    void* const body = entity;
    const Matrix44 transform = HavokRigidBody_Transform(body);
    Vec4 point;
    hkVector4_setTransformedPos(&point, &transform, &localPoint);
    const Vec4 offset = Vec4_Sub(point, target);

    void* motion = hkpRigidBody_getStoredDynamicMotion(body);
    if (!motion)
        motion = HavokEntity_Motion(body);
    const float inverseMass = HavokMotion_InverseInertiaAndMass(motion).w;
    const Vec4 arm = Vec4_Sub(point, HavokEntity_CenterOfMass(body));
    Matrix44 armCross{};
    hkMatrix3_setCrossSkewSymmetric(&armCross, &arm);
    Matrix44 inverseInertia{};
    HavokMotion_GetInverseInertiaWorld(motion, &inverseInertia);
    Matrix44 response{};
    response.r[0].x = inverseMass;
    response.r[1].y = inverseMass;
    response.r[2].z = inverseMass;
    Matrix44 half{};
    hkMatrix3_setMul(&half, &armCross, &inverseInertia);
    Matrix44 turning{};
    hkMatrix3_setMul(&turning, &half, &armCross);
    hkMatrix3_sub(&response, &turning);
    if (hkMatrix3_invert(&response, kInvertEpsilon) != 0)
        return;

    const float kept = Frame_KeepOver(keptSpeed, step->deltaTime, kXboxStepRate);
    const Vec4 linear = Vec4_Scaled(HavokRigidBody_LinearVelocity(body), kept);
    hkpRigidBody_setLinearVelocity(body, &linear);
    const Vec4 angular = Vec4_Scaled(HavokRigidBody_AngularVelocity(body), kept);
    hkpRigidBody_setAngularVelocity(body, &angular);

    const Vec4 speed =
        Vec4_Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body), Vec4_Sub(point, HavokEntity_CenterOfMass(body))),
                 HavokRigidBody_LinearVelocity(body));
    // The Xbox's pull is elasticity / deltaTime each step; this is the same acceleration for a step of any length.
    const float pull = elasticity * step->deltaTime * (kXboxStepRate * kXboxStepRate);
    const Vec4 change = Vec4_Add(Vec4_Scaled(speed, Frame_ShareOver(damping, step->deltaTime, kXboxStepRate)),
                                 Vec4_Scaled(offset, pull));
    Vec4 impulse;
    hkVector4_setMulMatrix3(&impulse, &response, &change);
    impulse = Vec4_Scaled(impulse, -1.0f);

    const float most = maxAcceleration * step->deltaTime * hkpRigidBody_getMass(motion);
    const float squared = Vec4_Dot3(impulse, impulse);
    if (squared > most * most)
        impulse = Vec4_Scaled(impulse, 1.0f / std::sqrt(squared) * most);
    hkpEntity_Activate(body);
    HavokMotion_ApplyPointImpulse(HavokEntity_Motion(body), &impulse, &point);
}

// 0x82338FA0
HavokReferencedObject* HavokActionMouseSpring::Clone(const HavokArray* entities, const HavokArray* phantoms)
{
    if (entities->size != 1 || phantoms->size)
        return nullptr;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionMouseSpring),
                                                      kActionMemoryClass);
    auto* const spring = new (memory) HavokActionMouseSpring(*static_cast<void**>(entities->data));
    spring->memSizeAndFlags = sizeof(HavokActionMouseSpring);
    spring->localPoint = localPoint;
    spring->target = target;
    spring->damping = damping;
    spring->elasticity = elasticity;
    spring->maxAcceleration = maxAcceleration;
    spring->keptSpeed = keptSpeed;
    HavokAction_CopyUserData(spring, this);
    spring->shapeKey = shapeKey;
    return spring;
}
