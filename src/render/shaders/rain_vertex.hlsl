#include "effects_vertex.hlsli"

// The rain's streaks, and the big billboards of it that are laid over the scene.

static const uint kScreenRow = 192;

struct StreakInput
{
    float3 position : POSITION0;
    float3 place : TEXCOORD0; // the texture's coordinates and the strength
};

struct CompositeInput
{
    float4 position : POSITION0; // w is the strength
    float4 places : TEXCOORD0;   // the texture's coordinates of two layers
};

VertexOutput RainBillboard(StreakInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kScreenRow, input.position));
    output.texcoord0.xyz = input.place;
    return output;
}

VertexOutput RainCompositeBillboard(CompositeInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kScreenRow, input.position.xyz));
    output.texcoord0 = input.places;
    output.texcoord1.x = input.position.w;
    return output;
}
