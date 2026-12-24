#include "vertex.hlsli"
#include "memory.hlsli"

// The vertices of the effects over the whole screen, which are where they end up on it, and two that go with them.

static const uint kScreenRow = 192; // the constants with the matrix from the world to the screen

struct ScreenInput
{
    float2 position : POSITION0;
};

VertexOutput AtPlace(float2 position)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(position, 0.0, 1.0));
    return output;
}

float2 CoordinatesOf(float2 position)
{
    return position * float2(0.5, -0.5) + 0.5;
}

VertexOutput PositionOnly(ScreenInput input)
{
    return AtPlace(input.position);
}

VertexOutput Glow(ScreenInput input)
{
    VertexOutput output = AtPlace(input.position);
    output.texcoord0.xy = CoordinatesOf(input.position);
    return output;
}

// The pixel shader works out from the position what it sees there.
VertexOutput CloudShadowBlend(ScreenInput input)
{
    VertexOutput output = AtPlace(input.position);
    output.texcoord0 = float4(CoordinatesOf(input.position), input.position);
    return output;
}

struct FogInput
{
    float4 position : POSITION0; // and the coordinates in z and w
};

VertexOutput Fog(FogInput input)
{
    VertexOutput output = AtPlace(input.position.xy);
    output.texcoord0.xy = input.position.zw;
    return output;
}

struct CAOInput
{
    float3 position : POSITION0;
    float2 coordinates : TEXCOORD0;
};

VertexOutput CAO(CAOInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, mul(Rows4(kScreenRow), float4(input.position, 1.0)));
    output.texcoord0.xy = input.coordinates;
    return output;
}

// ---- Writes the scene's colour at a point of the world, which the game reads back to tint particles.

Texture2D<float4> scene : register(t0);
SamplerState sceneSampler_linear : register(s0);
RWByteAddressBuffer memory196 : register(u4);

struct PointInput
{
    float3 position : POSITION0;
};

VertexOutput ScreenColourExport(PointInput input, uint id : SV_VertexID)
{
    VertexOutput output = (VertexOutput)0;
    const float4 clip = mul(Rows4(kScreenRow), float4(input.position, 1.0));
    Place(output, clip);

    float2 size;
    scene.GetDimensions(size.x, size.y);
    const float4 shown = ToPicture(clip);
    const float2 coordinates = saturate(CoordinatesOf(shown.xy / shown.w)) + 0.5 / size;
    const float3 colour = Arranged(scene.SampleLevel(sceneSampler_linear, coordinates, 0.0), 0).xyz;
    Export(memory196, c[196], id + baseVertex, float4(colour, 1.0));
    return output;
}
