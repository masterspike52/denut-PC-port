#ifndef DENUT_SCREEN_PIXEL_HLSLI
#define DENUT_SCREEN_PIXEL_HLSLI

#include "pixel.hlsli"

// What the effects over the whole screen share.

static const float kTwoPi = 6.2831855;

// The texel that many away. The game's coordinates are those of the texels' corners.
float4 TexelAt(Texture2D<float4> image, SamplerState imageSampler, uint slot, float2 coordinates, float2 away = 0.0)
{
    float2 size;
    image.GetDimensions(size.x, size.y);
    return Arranged(image.Sample(imageSampler, coordinates + (away + 0.5) / size), slot);
}

// Whether a stencil value, read as a colour from 0 to 1, has the bit: 1 to 64.
bool HasBit(float stencil, float bit)
{
    return frac(stencil * (128.0 / bit)) > 0.5;
}

// Swells from 0 to 1 and back once a second.
float Pulse(float seconds)
{
    return 0.5 - 0.5 * cos(kTwoPi * frac(seconds));
}

float3x4 Rows3(uint first)
{
    return float3x4(c[first], c[first + 1], c[first + 2]);
}

// ---- From the depth buffer, which has 1 at the eye and 0 far away, back to where something is.
// The projection's numbers are its [2][2], -[3][2], -[2][3] and [3][3].

// Less than zero in front of the eye.
float ViewDepth(float depth, float4 projection)
{
    const float2 parts = (1.0 - depth) * projection.wz + projection.yx;
    return parts.x / parts.y;
}

// The place on the screen goes from -1 to 1, and the scales are 1 / the projection's.
float3 ViewPlace(float2 onScreen, float viewDepth, float4 projection, float2 scales)
{
    return float3(onScreen * scales * (projection.w - viewDepth * projection.z), viewDepth);
}

#endif
