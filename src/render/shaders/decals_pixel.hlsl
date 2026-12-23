#include "effects_pixel.hlsli"

// The ripples that run over the invisible wall around a level when something hits it.

static float4 screenRowX = c[200];
static float4 screenRowY = c[201];
static float4 screenRowW = c[203];

Texture2D<float4> scene : register(t3);
SamplerState sceneSampler_linear : register(s3);

float2 PlaceOnScreen(float3 position)
{
    const float4 whole = float4(position, 1.0);
    const float2 onScreen = float2(dot(whole, screenRowX), dot(whole, screenRowY)) / dot(whole, screenRowW);
    return TextureCoordinates(onScreen);
}

float4 HitLevelBoundary(PixelInput input) : SV_Target0
{
    const float3 position = input.texcoord0.xyz;
    const float duration = input.texcoord0.w;
    const float age = input.normal0.y;
    const float2 fromCentre = float2(input.tangent0.w, input.binormal0.w) * 2.0 - 1.0;
    const float distance = length(fromCentre);

    // The height of the wave here, and a little further on.
    const float wave = distance * 0.5 - 1.5 * (age + age * age) + 3.0 * distance * distance;
    const float angle = frac(abs(wave)) * 2.0 * kPi - kPi;
    const float height = sin(angle) * 0.5 + 0.5;
    const float next = sin(angle + 0.001) * 0.5 + 0.5;

    const float fade = 1.0 - saturate(age / duration);
    const float inside = saturate(1.0 - distance);
    const float rise = 0.5 - 0.5 * cos(saturate(4.0 * kPi * distance)); // it's flat in the centre
    const float slope = (height - next) * fade * inside * rise;

    // As the game has it, the bend turns round where the position's z is below zero.
    const float3 outwards =
        (fromCentre.x * input.tangent0.xyz + fromCentre.y * input.binormal0.xyz) * sign(position.z);
    const float2 bend = normalize(float2(dot(outwards, screenRowX.xyz), dot(outwards, screenRowY.xyz)));
    const float2 place = PlaceOnScreen(position) + bend * input.normal0.x * 800.0 * slope;

    const float3 behind = TexelAt(scene, sceneSampler_linear, 3, place).xyz;
    return Tested(float4(behind + 0.15 * height * fade * inside, input.normal0.z));
}
