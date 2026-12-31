#include "game/havok_constraints.h"

#include <cmath>

#include "libraries/havok.h"

namespace
{
constexpr int32_t kConstraintMemoryClass = 44;

void* AllocConstraintPart(int32_t size)
{
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, size, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = static_cast<uint16_t>(size);
    return memory;
}

HavokReferencedObject* CreateInstance(void* bodyA, void* bodyB, HavokReferencedObject* data)
{
    constexpr int32_t kInstanceSize = 0x2C;
    return hkpConstraintInstance_ctor(AllocConstraintPart(kInstanceSize), bodyA, bodyB, data, 1);
}

HavokReferencedObject* CreateBallAndSocketData(const Vec4& pivotA, const Vec4& pivotB)
{
    constexpr int32_t kDataSize = 0x50;
    HavokReferencedObject* const data = hkpBallAndSocketConstraintData_ctor(AllocConstraintPart(kDataSize));
    hkpBallAndSocketConstraintData_SetInBodySpace(data, &pivotA, &pivotB);
    return data;
}

HavokReferencedObject* CreatePositionMotor(float force)
{
    constexpr int32_t kMotorSize = 0x24;
    HavokReferencedObject* const motor = hkpPositionConstraintMotor_ctor(AllocConstraintPart(kMotorSize), 0.0f);
    HavokMotor_SetForceLimits(motor, -force, force);
    return motor;
}

// Turns v about the axis by minus the middle of low and high, unless that is next to nothing.
Vec4 TurnToMiddle(const Vec4& v, const Vec4& axis, float low, float high)
{
    constexpr float kEpsilon = 1.1920929e-7f; // flt_82109800
    const float middle = (low + high) * 0.5f;
    if (std::fabs(middle) <= kEpsilon)
        return v;
    Vec4 q;
    hkQuaternion_setAxisAngle(&q, &axis, -middle);
    const float dot = q.x * v.x + q.y * v.y + q.z * v.z;
    const float scale = q.w * q.w - 0.5f;
    const Vec4 cross = Vec3_Cross(q, v);
    return Vec4{2.0f * (v.x * scale + q.x * dot + cross.x * q.w), 2.0f * (v.y * scale + q.y * dot + cross.y * q.w),
                2.0f * (v.z * scale + q.z * dot + cross.z * q.w), 2.0f * (v.w * scale + q.w * dot)};
}
}

// 0x823449C0
HavokReferencedObject* Constraint_CreateRagdoll(void* bodyA, void* bodyB, const Vec4& pivotA, const Vec4& pivotB,
                                                const Vec4& twistA, const Vec4& twistB, const Vec4& planeA,
                                                const Vec4& planeB, float coneMin, float coneMax, float planeMin, float planeMax,
                                                float twistMin, float twistMax, float tau, float maxFrictionTorque)
{
    constexpr int32_t kDataSize = 0x140;
    const Vec4 twist = TurnToMiddle(twistA, planeA, coneMin, coneMax);
    HavokReferencedObject* const data = hkpRagdollConstraintData_ctor(AllocConstraintPart(kDataSize));
    hkpRagdollConstraintData_SetInBodySpace(data, &pivotA, &pivotB, &planeA, &planeB, &twist, &twistB);
    hkpRagdollConstraintData_SetMaxFrictionTorque(data, maxFrictionTorque);
    HavokRagdoll_SetLimits(data, coneMax, planeMin, planeMax, twistMin, twistMax, tau);
    HavokReferencedObject* const constraint = CreateInstance(bodyA, bodyB, data);
    HavokReferencedObject_RemoveReference(data);
    return constraint;
}

// 0x82344BD8. The axis the twist's reference is turned about is zero (unk_82E1B950), so that turn only rescales it.
HavokReferencedObject* Constraint_CreateRagdollLimits(void* bodyA, void* bodyB, const Vec4& twistA,
                                                      const Vec4& twistB, const Vec4& planeA, const Vec4& planeB,
                                                      float coneMin, float coneMax, float planeMin, float planeMax, float twistMin,
                                                      float twistMax, float tau)
{
    constexpr int32_t kDataSize = 0xC0;
    const Vec4 axis{0.0f, 0.0f, 0.0f, 0.0f};
    const Vec4 twist = TurnToMiddle(twistA, axis, coneMin, coneMax);
    HavokReferencedObject* const data = hkpRagdollLimitsData_ctor(AllocConstraintPart(kDataSize));
    hkpRagdollLimitsData_SetInBodySpace(data, &planeA, &planeB, &twist, &twistB);
    HavokRagdollLimits_SetLimits(data, coneMax, planeMin, planeMax, twistMin, twistMax, tau);
    HavokReferencedObject* const constraint = CreateInstance(bodyA, bodyB, data);
    HavokReferencedObject_RemoveReference(data);
    return constraint;
}

// 0x82344DB8
HavokReferencedObject* Constraint_CreateBallAndSocket(void* bodyA, void* bodyB, const Vec4& pivotA,
                                                      const Vec4& pivotB)
{
    HavokReferencedObject* const data = CreateBallAndSocketData(pivotA, pivotB);
    HavokReferencedObject* const constraint = CreateInstance(bodyA, bodyB, data);
    HavokReferencedObject_RemoveReference(data);
    return constraint;
}

// 0x82344EB0. The ball and socket's data goes inside a malleable one, whose strength hkpMalleableConstraintData_SetStrength sets.
HavokReferencedObject* Constraint_CreateMalleableBallAndSocket(void* bodyA, void* bodyB, const Vec4& pivotA,
                                                               const Vec4& pivotB)
{
    constexpr int32_t kMalleableSize = 0x20;
    HavokReferencedObject* const inner = CreateBallAndSocketData(pivotA, pivotB);
    HavokReferencedObject* const data = hkpMalleableConstraintData_ctor(AllocConstraintPart(kMalleableSize), inner);
    HavokReferencedObject* const constraint = CreateInstance(bodyA, bodyB, data);
    HavokReferencedObject_RemoveReference(data);
    HavokReferencedObject_RemoveReference(inner);
    return constraint;
}

// 0x82345008
HavokReferencedObject* Constraint_CreatePrismatic(void* bodyA, void* bodyB, const Vec4& pivotA, const Vec4& pivotB,
                                                  const Vec4& axisA, const Vec4& axisB, const Vec4& axisAPerp,
                                                  const Vec4& axisBPerp, float min, float max, float maxFrictionForce,
                                                  float force, int32_t motor)
{
    constexpr int32_t kDataSize = 0xD0;
    HavokReferencedObject* const data = hkpPrismaticConstraintData_ctor(AllocConstraintPart(kDataSize));
    hkpPrismaticConstraintData_SetInBodySpace(data, &pivotA, &pivotB, &axisA, &axisB, &axisAPerp, &axisBPerp);
    HavokPrismatic_SetLimits(data, min, max);
    HavokPrismatic_SetMaxFrictionForce(data, maxFrictionForce);
    HavokReferencedObject* position = nullptr;
    if (motor)
    {
        position = CreatePositionMotor(force);
        hkpPrismaticConstraintData_SetMotor(data, position);
    }
    HavokReferencedObject* const constraint = CreateInstance(bodyA, bodyB, data);
    HavokReferencedObject_RemoveReference(data);
    if (position)
        HavokReferencedObject_RemoveReference(position);
    return constraint;
}

// 0x823451E8
HavokReferencedObject* Constraint_CreateMotorizedLimitedHinge(void* bodyA, void* bodyB, const Vec4& pivotA,
                                                              const Vec4& pivotB, const Vec4& axisA,
                                                              const Vec4& axisB, const Vec4& axisAPerp,
                                                              const Vec4& axisBPerp, float min, float max,
                                                              float force)
{
    constexpr int32_t kDataSize = 0xE0;
    HavokReferencedObject* const data = hkpLimitedHingeConstraintData_ctor(AllocConstraintPart(kDataSize));
    hkpLimitedHingeConstraintData_SetInBodySpace(data, &pivotA, &pivotB, &axisA, &axisB, &axisAPerp, &axisBPerp);
    HavokLimitedHinge_SetAngleLimits(data, min, max);
    HavokLimitedHinge_SetMaxFrictionTorque(data, 0.01f);
    HavokReferencedObject* const motor = CreatePositionMotor(force);
    hkpLimitedHingeConstraintData_SetMotor(data, motor);
    HavokReferencedObject* const constraint = CreateInstance(bodyA, bodyB, data);
    hkpLimitedHingeConstraintData_SetMotorEnabled(data, constraint, true);
    HavokLimitedHinge_SetTargetAngle(data, min);
    HavokReferencedObject_RemoveReference(data);
    HavokReferencedObject_RemoveReference(motor);
    return constraint;
}
