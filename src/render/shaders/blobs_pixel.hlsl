#include "effects_pixel.hlsli"

// Blobs of liquid: the balls add up in a small picture, and where there's enough of them the liquid is.

static float4 blobColour = c[192]; // w is how much of the scene it hides
static float leastWeight = c[193].x;
static float4 viewportShare = c[194]; // of the balls' picture: its corner and size

Texture2D<float4> balls : register(t0);
SamplerState ballsSampler_point : register(s0);
Texture2D<float4> scene : register(t1);
SamplerState sceneSampler_point : register(s1);
SamplerState sceneSampler_linear_t1 : register(s2);

// Which way the surface looks, weighted, and the weight: a normal distribution's.
float4 BlobsBall(PixelInput input) : SV_Target0
{
    const float3 fromCentre = input.texcoord0.xyz;
    const float distance = length(fromCentre);
    if (distance >= 2.0)
        discard;

    const float weight = 0.7978846 * exp(-2.0 * distance * distance);
    const float2 direction = distance > 0.0 ? fromCentre.xy / distance : 0.0;
    const float2 slope = direction * (1.0 - saturate(cos(distance * kPi / 2.0)));
    return Tested(float4((slope * 0.5 + 0.5) * weight, weight, 1.0));
}

float4 BlobsRestore(PixelInput input) : SV_Target0
{
    return Tested(TexelAt(balls, ballsSampler_point, 0, input.texcoord0.xy));
}

float3 SurfaceNormal(float3 weighted)
{
    float2 slope = weighted.xy / weighted.z * 2.0 - 1.0;
    const float left = saturate(1.0 - dot(slope, slope));
    if (left == 0.0)
        slope = normalize(slope);
    return float3(slope, sqrt(left));
}

float4 BlobsCombine(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float2 ballsPlace = place * viewportShare.zw + viewportShare.xy;
    const float3 weighted = TexelAt(balls, ballsSampler_point, 0, ballsPlace).xyz;
    const bool isLiquid = weighted.z > leastWeight;

    const float3 normal = isLiquid ? SurfaceNormal(weighted) : float3(0.0, 0.0, 1.0);
    const float3 bent = TexelAt(scene, sceneSampler_linear_t1, 1, place + normal.xy * 0.07).xyz;
    const float3 straight = TexelAt(scene, sceneSampler_point, 1, place).xyz;
    const float shine = pow(saturate(dot(normalize(input.texcoord1.xyz), normal)), 10.0);
    const float3 liquid = lerp(bent, blobColour.xyz, blobColour.w) + shine * 0.3;
    return Tested(float4(isLiquid ? liquid : straight, 1.0));
}
