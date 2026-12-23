#ifndef DENUT_EFFECTS_VERTEX_HLSLI
#define DENUT_EFFECTS_VERTEX_HLSLI

#include "vertex.hlsli"

// What the vertex shaders of the effects share.

static const float kPi = 3.1415927;

// Where it's nowhere on the screen, for the vertices of what's over.
static const float4 kOutOfSight = float4(0.0, 0.0, -1.0, 1.0);

struct PositionInput
{
    float3 position : POSITION0;
};

struct ScreenInput
{
    float2 position : POSITION0;
};

// By the matrix whose first row the constant is.
float3 Moved(uint firstRow, float3 position)
{
    return mul(Rows3(firstRow), float4(position, 1.0));
}

float4 Projected(uint firstRow, float3 position)
{
    return mul(Rows4(firstRow), float4(position, 1.0));
}

// From -1 to 1 with y up to a texture's coordinates.
float2 TextureCoordinates(float2 onScreen)
{
    return onScreen * float2(0.5, -0.5) + 0.5;
}

// The same for a place in clip space.
float2 ScreenCoordinates(float4 clip)
{
    return TextureCoordinates(clip.xy / clip.w);
}

// A sine whose period is 1 and which starts downwards.
float Wave(float phase)
{
    return sin(frac(phase) * 2.0 * kPi - kPi);
}

#endif
