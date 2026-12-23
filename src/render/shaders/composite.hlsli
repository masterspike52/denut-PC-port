#ifndef DENUT_COMPOSITE_HLSLI
#define DENUT_COMPOSITE_HLSLI

#include "pixel.hlsli"

// What the shaders that put screens, overlays and the scene together share.

static const float3 kLuminance = float3(0.3, 0.59, 0.11);

float2 SizeOf(Texture2D<float4> image)
{
    float2 size;
    image.GetDimensions(size.x, size.y);
    return size;
}

// The view's z, below zero in front of the eye, of what the depth buffer has 1 - depth for.
// The projection is its elements 22, -32, -23 and 33.
float ViewZ(float depth, float4 projection)
{
    return (depth * projection.w + projection.y) / (depth * projection.z + projection.x);
}

// The depth buffer read as a colour has the stencil in its third component; its highest bit keeps overlays off.
bool IsKeptClear(float stencil)
{
    return stencil > 0.5;
}

#endif
