#include "effects_pixel.hlsli"

// The hot air behind the engines: how strong it is, and the pass that bends the scene with that.

static float noiseScroll = c[192].x;
static float strength = c[193].x;

Texture2D<float4> scene : register(t0);
SamplerState sceneSampler_linear : register(s0);
Texture2D<float4> intensity : register(t1);
SamplerState intensitySampler_point : register(s1);
Texture2D<float4> noise : register(t2);
SamplerState noiseSampler_linear : register(s2);

float4 HeatHazeIntensity(PixelInput input) : SV_Target0
{
    const float2 fromCentre = input.texcoord0.xy;
    return Tested(saturate(saturate(1.0 - dot(fromCentre, fromCentre)) * strength * input.texcoord0.z));
}

float4 HeatHazePass(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float hot = TexelAt(intensity, intensitySampler_point, 1, place).w;
    if (hot == 0.0)
        discard;

    // The highest part of the screen stays as it is.
    const float2 noisePlace = place * 20.0 + float2(0.0, noiseScroll);
    const float2 bend = Arranged(noise.Sample(noiseSampler_linear, noisePlace), 2).xy * 2.0 - 1.0;
    const float reach = hot * 0.015 * saturate((place.y * 90.0 - 14.0) / 13.0);
    return Tested(float4(TexelAt(scene, sceneSampler_linear, 0, place + bend * reach).xyz, 1.0));
}
