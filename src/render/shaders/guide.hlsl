// The guide, and the blurred picture of the game behind it. guide/drawing.cpp sets the constants.

cbuffer GuideConstants : register(b0)
{
    float2 origin;  // of the target's pixels that are drawn to
    float2 perPixel; // one over the size of those, or from the window's pixels to clip space
    float2 reach;   // in the texture: from a pixel's middle to those of its quarters, or from one tap to the next
    float falloff;  // of a tap's weight, by the square of its number
    float unused;
};

Texture2D<float4> source : register(t0);
Texture2D<float4> ramp : register(t1);
SamplerState stretch : register(s0);

struct ShapeOutput
{
    float4 position : SV_Position;
    float4 colour : COLOR0;
    float2 place : TEXCOORD0;
};

ShapeOutput Shape(float2 position : POSITION0, float2 place : TEXCOORD0, float4 colour : COLOR0)
{
    ShapeOutput output;
    output.position = float4(position * perPixel * float2(1.0, -1.0) + float2(-1.0, 1.0), 0.0, 1.0);
    output.colour = colour;
    output.place = place;
    return output;
}

float4 Picture(ShapeOutput input) : SV_Target0
{
    return source.Sample(stretch, input.place) * input.colour;
}

// A triangle over the whole viewport.
float4 Whole(uint number : SV_VertexID) : SV_Position
{
    return float4(number == 1 ? 3.0 : -1.0, number == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

// The game's picture made smaller, in the colours it's shown in.
float4 Shrink(float4 position : SV_Position) : SV_Target0
{
    const float2 place = (position.xy - origin) * perPixel;
    float3 shown = source.SampleLevel(stretch, place + reach, 0.0).xyz;
    shown += source.SampleLevel(stretch, place - reach, 0.0).xyz;
    shown += source.SampleLevel(stretch, place + float2(reach.x, -reach.y), 0.0).xyz;
    shown += source.SampleLevel(stretch, place - float2(reach.x, -reach.y), 0.0).xyz;
    const uint3 entries = uint3(saturate(shown * 0.25) * 255.0 + 0.5);
    return float4(ramp.Load(int3(entries.x, 0, 0)).x, ramp.Load(int3(entries.y, 0, 0)).y,
                  ramp.Load(int3(entries.z, 0, 0)).z, 1.0);
}

// One of the two directions of a Gaussian blur.
float4 Blur(float4 position : SV_Position) : SV_Target0
{
    const float2 place = (position.xy - origin) * perPixel;
    float3 sum = 0.0;
    float weights = 0.0;
    for (int i = -8; i <= 8; ++i)
    {
        const float weight = exp(-float(i * i) * falloff);
        sum += source.SampleLevel(stretch, place + reach * float(i), 0.0).xyz * weight;
        weights += weight;
    }
    return float4(sum / weights, 1.0);
}
