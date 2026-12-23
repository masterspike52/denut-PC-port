#ifndef DENUT_PARTICLES_MOTION_HLSLI
#define DENUT_PARTICLES_MOTION_HLSLI

#include "vertex.hlsli"

// How particles move with their age in seconds, for the shaders that draw them and those that tell the game about them.

static const float kHalfPi = 1.5707964;
static const float kTwoPi = 6.2831855;

// How far a velocity has gone when only a part of it is left each second. The drag is 1 / ln(part) and log2(part).
float3 Dragged(float3 velocity, float age, float2 drag)
{
    return velocity * drag.x * (exp2(drag.y * age) - 1.0);
}

struct RingMotion
{
    float3 axis;
    float speed;
    float halfAcceleration;
};

float3 UnpackRingAxis(int packed)
{
    const int3 axis = int3(packed << 22 >> 22, packed << 11 >> 21, packed >> 21);
    return max(float3(axis) / float3(511.0, 1023.0, 1023.0), -1.0);
}

RingMotion ReadRing(int packedAxis, float2 motion)
{
    RingMotion ring;
    ring.axis = UnpackRingAxis(packedAxis);
    ring.speed = motion.x;
    ring.halfAcceleration = motion.y;
    return ring;
}

// How far a particle has gone along its ring's axis. Unless that motion is free, its speed joins the dragged velocity.
float3 MoveAlongRing(RingMotion ring, float age, bool isFree, inout float3 velocity)
{
    const float3 accelerated = ring.axis * ring.halfAcceleration * age * age;
    if (isFree)
        return ring.axis * ring.speed * age + accelerated;
    velocity += ring.axis * ring.speed;
    return accelerated;
}

// With the first terms of the arcsine's series, which is up to a quarter off at the ends.
float RoughAcos(float x)
{
    const float x2 = x * x;
    return kHalfPi - x * (1.0 + x2 * (1.0 / 6.0 + x2 * (3.0 / 40.0 + x2 * (15.0 / 336.0 + x2 * (35.0 / 1152.0)))));
}

float3 Waves(float3 turns)
{
    return sin(frac(turns) * kTwoPi);
}

// Reach has how strong it gets by the end of the life and how far it goes on each axis, rates the strength at the birth
// and the turns a second. Used is the part of the life that's over.
float3 Wobble(float birth, float age, float used, float4 reach, float4 rates)
{
    const float3 turns = 1.7 * birth + float3(0.0, 0.3, 0.6) + rates.yzw * age;
    const float strength = lerp(rates.x, reach.x, used);
    return Waves(turns) * Waves(2.0 * turns) * (0.25 - Waves(10.0 * turns)) * reach.yzw * strength;
}

#endif
