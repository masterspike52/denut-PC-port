#ifndef DENUT_WATER_GRID_HLSLI
#define DENUT_WATER_GRID_HLSLI

#include "vertex.hlsli"

// The simulated water and land: grids without vertices of their own, whose heights are in textures.

static float4 cells = c[56];         // a row's cells, 1 / them, and what is added before rounding down to the row
static float4 gridToTexture = c[57]; // for the first texture coordinates and the second
static float4 gridToGround = c[58];  // a scale and an offset
static float2 heightToWorld = c[59].xy;

// The cell with that number, across and down.
float2 CellAt(float number)
{
    const float row = floor(number * cells.y + cells.z);
    return float2(number - row * cells.x, row);
}

float2 OnGround(float2 place)
{
    return place * gridToGround.xy + gridToGround.zw;
}

float InWorld(float height)
{
    return height * heightToWorld.x + heightToWorld.y;
}

float HeightAt(Texture2D<float4> heights, SamplerState from, uint slot, float2 place)
{
    return Arranged(heights.SampleLevel(from, place, 0.0), slot).x;
}

// The height in x, and those of the next texel across and the next one down.
float3 HeightsAt(Texture2D<float4> heights, SamplerState from, uint slot, float2 place)
{
    return float3(HeightAt(heights, from, slot, place),
                  Arranged(heights.SampleLevel(from, place, 0.0, int2(1, 0)), slot).x,
                  Arranged(heights.SampleLevel(from, place, 0.0, int2(0, 1)), slot).x);
}

#endif
