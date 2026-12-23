#ifndef DENUT_BASIC_VERTEX_HLSLI
#define DENUT_BASIC_VERTEX_HLSLI

#include "vertex.hlsli"

static const uint kScreenRow = 0; // the constants with the matrix to the screen

struct PositionInput
{
    float4 position : POSITION0;
};

float4 ToScreen(float4 position)
{
    return mul(Rows4(kScreenRow), position);
}

// A vertex that is on the screen and has nothing else yet.
VertexOutput PlacedAt(float4 position)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, position);
    return output;
}

#endif
