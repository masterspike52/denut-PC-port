#include "game/random_points.h"

#include <cmath>
#include <cstring>

#include "core/math.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"

namespace
{
constexpr float kTwoPi = 6.2831855f;
constexpr float kOneOverTwoPi = 0.15915494f;
constexpr double kTwoPiDouble = 6.2831854820251465; // dbl_82109930
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

float RandomBetween(float low, float high)
{
    return (high - low) * RandomUnit() + low;
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

// The edge picks use fctiwz: the product truncated toward zero.
uint32_t RandomPick(float count)
{
    return static_cast<uint32_t>(static_cast<int32_t>(RandomUnit() * count));
}
} // namespace

// 0x82368428. A random angle from a to b; with a > b the range runs from a round through pi to b.
float Random_AngleInRange(float a, float b)
{
    if (a > b)
    {
        const float low = a - kTwoPi;
        const float turns = ((b - low) * RandomUnit() + low) * kOneOverTwoPi;
        const float whole = static_cast<float>(static_cast<double>(std::llrint(static_cast<double>(turns))));
        return static_cast<float>((static_cast<double>(turns) - static_cast<double>(whole)) * kTwoPiDouble);
    }
    if (a < b)
        return (b - a) * RandomUnit() + a;
    return a;
}

// 0x82368500. A number from low towards high, truncated; high itself only comes from rounding.
int32_t Random_IntInRangeSeeded(uint32_t* seed, int32_t low, int32_t high)
{
    const float range = static_cast<float>(static_cast<int64_t>(high - low));
    *seed = *seed * 1664525u + 1013904223u;
    const uint32_t bits = (*seed & 0x7FFFFF) | 0x3F800000;
    float unit;
    std::memcpy(&unit, &bits, sizeof(unit));
    return static_cast<int32_t>(range * (unit - 1.0f) + static_cast<float>(static_cast<int64_t>(low)));
}

// 0x82368578. A number from low towards high, stepping the given seed.
float Random_FloatInRangeSeeded(uint32_t* seed, float low, float high)
{
    *seed = *seed * 1664525u + 1013904223u;
    const uint32_t bits = (*seed & 0x7FFFFF) | 0x3F800000;
    float unit;
    std::memcpy(&unit, &bits, sizeof(unit));
    return (high - low) * (unit - 1.0f) + low;
}

// 0x823685C0. Whether a unit draw from the seed comes out at or under chance.
bool Random_ChanceSeeded(uint32_t* seed, float chance)
{
    *seed = *seed * 1664525u + 1013904223u;
    const uint32_t bits = (*seed & 0x7FFFFF) | 0x3F800000;
    float unit;
    std::memcpy(&unit, &bits, sizeof(unit));
    return unit - 1.0f <= chance;
}

// 0x82368610. A point in the box; on its edge, one of the six faces is picked.
void Random_PointInBox(Vec4* out, int32_t edge, const Vec4* size)
{
    const float maxX = size->x * 0.5f;
    const float maxY = size->y * 0.5f;
    const float maxZ = size->z * 0.5f;
    const float minX = size->x * -0.5f;
    const float minY = size->y * -0.5f;
    const float minZ = size->z * -0.5f;
    out->x = RandomBetween(minX, maxX);
    out->y = RandomBetween(minY, maxY);
    out->z = RandomBetween(minZ, maxZ);
    if (!edge)
        return;
    switch (RandomPick(7.0f))
    {
    case 0:
        out->x = minX;
        break;
    case 1:
        out->x = maxX;
        break;
    case 2:
        out->y = maxY;
        break;
    case 3:
        out->y = minY;
        break;
    case 4:
        out->z = minZ;
        break;
    case 5:
    case 6:
        out->z = maxZ;
        break;
    default:
        break;
    }
}

// 0x82368780. A point in the disc on the xz plane, stretched by size.
void World_util_82368780(Vec4* out, int32_t edge, const float* size)
{
    const float distance = edge ? 1.0f : RandomUnit();
    const float angle = Random_AngleInRange(-kPi, kPi);
    // The Xbox's base is v77, the zero vector.
    *out = Common_util_82208AE8(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angle, distance);
    out->x = out->x * size[0];
    out->z = size[1] * out->z;
}

// 0x82368848. A point in the rectangle on the xz plane; on its edge, one of the four sides is picked.
void Random_PointInRectXZ(Vec4* out, int32_t edge, const float* size)
{
    const float maxX = size[0] * 0.5f;
    const float minX = size[0] * -0.5f;
    const float minZ = size[1] * -0.5f;
    const float maxZ = size[1] * 0.5f;
    out->x = RandomBetween(minX, maxX);
    out->y = 0.0f;
    out->z = RandomBetween(minZ, maxZ);
    if (!edge)
        return;
    switch (RandomPick(5.0f))
    {
    case 0:
        out->x = minX;
        break;
    case 1:
        out->x = maxX;
        break;
    case 2:
        out->z = minZ;
        break;
    case 3:
    case 4:
        out->z = maxZ;
        break;
    default:
        break;
    }
}

// 0x82368970. A direction at a random angle from a to b, then x replaced by a point along size.x and y and z
// scaled by size, or by a random part of it off the edge.
void World_util_82368970(Vec4* out, int32_t edge, const Vec4* size, float a, float b)
{
    const float angle = Random_AngleInRange(a, b);
    // The Xbox's base is v77, the zero vector.
    *out = cameraModeGame_util_8221EEB8(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angle, 0.0f, 1.0f);
    out->x = RandomBetween(size->x * -0.5f, size->x * 0.5f);
    const float y = edge ? size->y : RandomUnit() * size->y;
    out->y = y * out->y;
    const float z = edge ? size->z : RandomUnit() * size->z;
    out->z = out->z * z;
}

// 0x82369BF8. A point within radius of the centre, level with it.
void Random_PointInDisc(Vec4* out, const Vec4* centre, float radius)
{
    const float distance = RandomUnit() * radius;
    const float angle = RandomUnit() * kTwoPi;
    *out = Add(Common_util_82208AE8(Vec4{}, angle, distance), *centre);
}

// 0x82369CB8. A point within radius of the centre.
void Random_PointInSphere(Vec4* out, const Vec4* centre, float radius)
{
    const float distance = RandomUnit() * radius;
    const float yaw = RandomUnit() * kTwoPi;
    const float pitch = RandomUnit() * kPi - kHalfPi;
    *out = Add(cameraModeGame_util_8221EEB8(Vec4{}, pitch, yaw, distance), *centre);
}

// 0x82369DA8. A point within radius of the centre, on the side of pitches 0 to pi/2.
void Random_PointInHemisphere(Vec4* out, const Vec4* centre, float radius)
{
    const float distance = RandomUnit() * radius;
    const float yaw = RandomUnit() * kTwoPi;
    const float pitch = RandomUnit() * kHalfPi;
    *out = Add(cameraModeGame_util_8221EEB8(Vec4{}, pitch, yaw, distance), *centre);
}
