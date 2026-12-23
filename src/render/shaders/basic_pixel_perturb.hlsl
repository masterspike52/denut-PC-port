#include "pixel.hlsli"

// Things that show the screen behind them displaced.

Texture2D<float4> bumps : register(t0); // which way the screen moves, and how much of the thing there is
Texture2D<float4> screen : register(t1);
Texture2D<float4> gleam : register(t2); // what is added in the second colour
SamplerState bumpSampler : register(s0);
SamplerState screenSampler : register(s1);
SamplerState gleamSampler : register(s2);

static float reach = c[0].x;
static float2 screenRows = c[5].yz; // the first and last that may be read, from 0 to 1

float4 Perturbed(PixelInput input, float4 bump, float2 place)
{
    const float3 behind = Arranged(screen.Sample(screenSampler, place), 1).xyz;
    const float3 added = Arranged(gleam.Sample(gleamSampler, input.texcoord0.xy), 2).xyz;
    return float4(behind * input.colour0.xyz + added * input.colour1.xyz, bump.w * input.colour0.w);
}

float4 BumpAt(float2 place)
{
    return Arranged(bumps.Sample(bumpSampler, place), 0);
}

float2 Displacement(float4 bump)
{
    return (bump.xy * 2.0 - 1.0) * reach;
}

float4 Perturb(PixelInput input) : SV_Target0
{
    const float4 bump = BumpAt(input.texcoord0.xy);
    float2 place = input.texcoord1.xy / input.texcoord1.w * 0.5 + 0.5 + Displacement(bump);
    place.y = min(max(place.y, screenRows.x), screenRows.y);
    return Tested(Perturbed(input, bump, place));
}

float4 PerturbScreenSpace(PixelInput input) : SV_Target0
{
    const float4 bump = BumpAt(input.texcoord0.xy);
    return Tested(Perturbed(input, bump, input.texcoord1.xy + Displacement(bump)));
}

// ---- The sword's trail, which smears the screen along its way.

Texture2D<float4> trailScreen : register(t0);
SamplerState trailScreenSampler : register(s0);

float4 SwordTrail(PixelInput input) : SV_Target0
{
    static const float kSmears[4] = {0.03, -0.03, 0.01, -0.01};
    const float kShare = 0.22; // of each, so that the four together are a little darker than the screen
    const float kOwnColour = 0.12;

    const float2 place = input.texcoord0.xy / input.texcoord0.w * 0.5 + 0.5;
    float3 sum = input.colour0.xyz * kOwnColour;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const float2 smeared = place + input.texcoord1.xy * kSmears[i];
        sum += Arranged(trailScreen.Sample(trailScreenSampler, smeared), 0).xyz * kShare;
    }
    return Tested(float4(sum, input.colour0.w));
}
