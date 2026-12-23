#pragma once

#include <cmath>
#include <cstdint>

#include "core/math.h"
#include "game/engine.h"

// The vector steps the block classes inline.
namespace BlockMath
{
constexpr float kShort = 0.001f; // the length below which a direction is dropped

inline const Vec4 kAxisX{1.0f, 0.0f, 0.0f, 0.0f};
inline const Vec4 kAxisY{0.0f, 1.0f, 0.0f, 0.0f};
inline const Vec4 kAxisZ{0.0f, 0.0f, 1.0f, 0.0f};
inline const Vec4 kNowhere{0.0f, 0.0f, 0.0f, 0.0f};

inline float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

inline Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

inline Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

inline Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

inline Vec4 MulAdd(const Vec4& v, float scale, const Vec4& add)
{
    return Vec4{v.x * scale + add.x, v.y * scale + add.y, v.z * scale + add.z, v.w * scale + add.w};
}

inline Vec4 Point(const Vec4& v)
{
    return Vec4{v.x, v.y, v.z, 1.0f};
}

inline Vec4 Direction(const Vec4& v)
{
    return Vec4{v.x, v.y, v.z, 0.0f};
}

inline Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
{
    return MulAdd(Sub(b, a), t, a);
}

// The inlined XMVector3Transform with its w kept.
inline Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return Add(Vec3_TransformNormal(v, m), m.r[3]);
}

// The inlined rotation of a direction by the inverse of a unit quaternion.
inline Vec4 InverseRotate(const Vec4& q, const Vec4& v)
{
    return Quat_Rotate(Vec4{-q.x, -q.y, -q.z, q.w}, v);
}

// The inlined wrap of an angle to -pi to pi: the turns less the nearest whole one.
inline float WrapAngle(float angle)
{
    const float turns = angle * 0.15915494f;
    return (turns - std::nearbyint(turns)) * 6.2831855f;
}

// A scalar moved toward 0 by step without passing it.
inline float ToZero(float value, float step)
{
    return value > 0.0f ? std::fmax(value - step, 0.0f) : std::fmin(value + step, 0.0f);
}

// The global random step, to a value from 0 up to 1.
inline float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    union
    {
        uint32_t bits;
        float value;
    } made{(g_randomSeed & 0x7FFFFF) | 0x3F800000};
    return made.value - 1.0f;
}

inline float RandomRange(float low, float high)
{
    return RandomUnit() * (high - low) + low;
}
} // namespace BlockMath
