#include "vertex.hlsli"

// Quads for the passes of the simulated water.

static const uint kClipRow = 32;

struct QuadInput
{
    float4 position : POSITION0;
    float4 coordinates : TEXCOORD0;
};

VertexOutput Composite(QuadInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, input.position);
    output.texcoord0 = input.coordinates;
    return output;
}

// Also gives the place on the screen, down instead of up.
VertexOutput CompositeWithPlace(QuadInput input)
{
    VertexOutput output = Composite(input);
    output.texcoord1.xy = float2(input.position.x, -input.position.y);
    return output;
}

VertexOutput ShoreLine(float2 position : POSITION0)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(position, 0.0, 1.0));
    output.texcoord0 = float4(position * float2(0.5, -0.5) + 0.5, position);
    return output;
}

struct PumpInput
{
    float2 position : POSITION0;
    float4 coordinates : TEXCOORD0; // on the heights, then from the pump
};

VertexOutput Pump(PumpInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position, 1.0, 1.0));
    output.texcoord0 = input.coordinates;
    return output;
}

struct TransformedInput
{
    float3 position : POSITION0;
    float2 coordinates : TEXCOORD0;
};

VertexOutput Transformed(TransformedInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, mul(Rows4(kClipRow), float4(input.position, 1.0)));
    output.texcoord0.xy = input.coordinates;
    return output;
}
