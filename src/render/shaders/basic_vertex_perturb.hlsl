#include "basic_vertex.hlsli"

// Things that show the screen behind them displaced, so their pixels need to know where on it they are.

static const uint kViewRow = 4;

struct PerturbInput
{
    float4 position : POSITION0;
    float2 coordinates : TEXCOORD0;
    float4 colour : COLOR0;
    float4 secondColour : COLOR1;
};

struct TrailInput
{
    float4 position : POSITION0;
    float3 direction : TEXCOORD0;
    float4 colour : COLOR0;
};

// The screen's texture has its rows from the top down.
float4 Flipped(float4 position)
{
    return position * float4(1.0, -1.0, 1.0, 1.0);
}

VertexOutput Perturb(PerturbInput input)
{
    const float4 position = ToScreen(input.position);
    VertexOutput output = PlacedAt(position);
    output.texcoord0.xy = input.coordinates;
    output.texcoord1 = Flipped(position);
    output.colour0 = input.colour;
    output.colour1 = input.secondColour;
    return output;
}

VertexOutput PerturbScreenSpace(PerturbInput input)
{
    const float4 position = ToScreen(input.position);
    VertexOutput output = PlacedAt(position);
    output.texcoord0 = float4(input.coordinates, 0.0, 1.0);
    output.texcoord1 = position * 0.5 + 0.5;
    output.texcoord1.y = 1.0 - output.texcoord1.y;
    output.colour0 = input.colour;
    output.colour1 = input.secondColour;
    return output;
}

VertexOutput SwordTrail(TrailInput input)
{
    const float4 position = ToScreen(input.position);
    const float3 direction = mul((float3x3)Rows3(kViewRow), input.direction);
    VertexOutput output = PlacedAt(position);
    output.texcoord0 = Flipped(position);
    output.texcoord1 = Flipped(float4(direction, position.w));
    output.colour0 = input.colour;
    return output;
}
