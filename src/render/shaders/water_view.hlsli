#ifndef DENUT_WATER_VIEW_HLSLI
#define DENUT_WATER_VIEW_HLSLI

#include "pixel.hlsli"
#include "water_common.hlsli"

// For the simulated water's pixel shaders, which work in view space: the eye is at 0 and looks along -z.

float3x4 Rows3(uint first)
{
    return float3x4(c[first], c[first + 1], c[first + 2]);
}

// The z in view space of a value of the depth buffer. The range is what's added to it, then what is divided.
float ViewDepth(float depth, float2 range)
{
    return range.y / (depth + range.x);
}

// What a point of the water mirrors, for the scene that was drawn upside down: half way along both normals.
float3 MirroredPoint(float3 inView, float3 normal, float3 upwards)
{
    return inView + 0.5 * dot(inView, normal) * normal - 0.5 * dot(inView, upwards) * upwards;
}

#endif
