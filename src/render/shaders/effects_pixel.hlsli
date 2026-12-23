#ifndef DENUT_EFFECTS_PIXEL_HLSLI
#define DENUT_EFFECTS_PIXEL_HLSLI

#include "pixel.hlsli"

// What the pixel shaders of the effects share.

static const float kPi = 3.1415927;

float2 SizeOf(Texture2D<float4> image)
{
    float2 size;
    image.GetDimensions(size.x, size.y);
    return size;
}

// For pictures of the screen: the game's coordinates are those of the texels' corners.
float4 TexelAt(Texture2D<float4> image, SamplerState imageSampler, uint slot, float2 place)
{
    return Arranged(image.Sample(imageSampler, place + 0.5 / SizeOf(image)), slot);
}

// A sine whose period is 1 and which starts downwards.
float Wave(float phase)
{
    return sin(frac(phase) * 2.0 * kPi - kPi);
}

float Square(float value)
{
    return value * value;
}

// From a texture's coordinates to -1 to 1 with y up, and the other way round.
float2 OnScreen(float2 coordinates)
{
    return coordinates * float2(2.0, -2.0) + float2(-1.0, 1.0);
}

float2 TextureCoordinates(float2 onScreen)
{
    return onScreen * float2(0.5, -0.5) + 0.5;
}

float3x4 Rows3(uint first)
{
    return float3x4(c[first], c[first + 1], c[first + 2]);
}

// Whether a stencil value, which the depth buffer has as a colour from 0 to 1, has the bit: 1 to 64.
bool HasBit(float stencil, float bit)
{
    return frac(stencil * (128.0 / bit)) > 0.5;
}

// ---- The depth buffer has 1 at the eye and 0 far away. The projection's terms are what a depth in the view gets
// multiplied by and what's added then: first the two for z, then those for w.

float DepthOf(float viewDepth, float4 terms)
{
    return 1.0 - (viewDepth * terms.x + terms.y) / (viewDepth * terms.z + terms.w);
}

// Where in the view a pixel is; the scales are 1 / the projection's for x and y.
float3 PlaceInView(float2 onScreen, float depth, float4 terms, float2 scales)
{
    const float z = 1.0 - depth;
    const float viewDepth = (z * terms.w - terms.y) / (terms.x - z * terms.z);
    return float3(onScreen * (viewDepth * terms.z + terms.w) * scales, viewDepth);
}

#endif
