#pragma once

// Jolt's own headers come before everything that uses them, as its build settings are made there.
#pragma warning(push, 0)
#include <Jolt/Jolt.h>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#pragma warning(pop)

#include "core/math.h"

namespace physics
{
inline JPH::Vec3 ToJolt(const Vec4& v)
{
    return JPH::Vec3(v.x, v.y, v.z);
}

inline Vec4 FromJolt(JPH::Vec3Arg v, float w = 0.0f)
{
    return Vec4{v.GetX(), v.GetY(), v.GetZ(), w};
}

inline JPH::Quat ToJoltQuat(const Vec4& q)
{
    const JPH::Quat quat(q.x, q.y, q.z, q.w);
    return quat.LengthSq() > 0.0f ? quat.Normalized() : JPH::Quat::sIdentity();
}

inline Vec4 FromJoltQuat(JPH::QuatArg q)
{
    return Vec4{q.GetX(), q.GetY(), q.GetZ(), q.GetW()};
}

// An hkTransform's columns; whatever its fourth components hold is left behind.
inline JPH::Mat44 ToJolt(const Matrix44& m)
{
    return JPH::Mat44(JPH::Vec4(ToJolt(m.r[0]), 0.0f), JPH::Vec4(ToJolt(m.r[1]), 0.0f),
                      JPH::Vec4(ToJolt(m.r[2]), 0.0f), JPH::Vec4(ToJolt(m.r[3]), 1.0f));
}

inline Matrix44 FromJolt(JPH::Mat44Arg m)
{
    return Matrix44{{FromJolt(m.GetAxisX()), FromJolt(m.GetAxisY()), FromJolt(m.GetAxisZ()),
                     FromJolt(m.GetTranslation(), 1.0f)}};
}
} // namespace physics
