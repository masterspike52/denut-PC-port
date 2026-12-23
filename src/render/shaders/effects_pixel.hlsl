#include "effects_pixel.hlsli"

static float4 plainColour = c[192];

Texture2D<float4> vapour : register(t0);
SamplerState vapourSampler_linear : register(s0);

// For the debug meshes and the bars of the particles' profile.
float4 PlainColour(PixelInput input) : SV_Target0
{
    return Tested(plainColour);
}

float4 SpeedVapour(PixelInput input) : SV_Target0
{
    return Tested(Arranged(vapour.Sample(vapourSampler_linear, input.texcoord0.xy), 0) * input.colour0);
}
