#ifndef DENUT_SAMPLES_HLSLI
#define DENUT_SAMPLES_HLSLI

#include "stencil.hlsli"

// Reads of the scene with its several samples, as they'd be of the copy without them. The coordinates are the texels'
// corners.

float4 AverageAt(Texture2DMS<float4> image, int2 texel)
{
    uint3 size;
    image.GetDimensions(size.x, size.y, size.z);
    const int2 place = clamp(texel, 0, int2(size.xy) - 1);
    float4 sum = 0.0;
    for (uint i = 0; i < size.z; ++i)
        sum += image.Load(place, i);
    return sum / float(size.z);
}

float4 SmoothAverageAt(Texture2DMS<float4> image, float2 coordinates)
{
    uint3 size;
    image.GetDimensions(size.x, size.y, size.z);
    const float2 place = coordinates * float2(size.xy);
    const int2 first = int2(floor(place));
    const float2 share = place - floor(place);
    return lerp(lerp(AverageAt(image, first), AverageAt(image, first + int2(1, 0)), share.x),
                lerp(AverageAt(image, first + int2(0, 1)), AverageAt(image, first + int2(1, 1)), share.x), share.y);
}

uint StencilAt(Texture2DMS<uint2> image, float2 coordinates, float2 texelsAway)
{
    uint3 size;
    image.GetDimensions(size.x, size.y, size.z);
    const int2 place = int2(floor(coordinates * float2(size.xy) + 0.5 + texelsAway));
    return image.Load(clamp(place, 0, int2(size.xy) - 1), 0).STENCIL;
}

#endif
