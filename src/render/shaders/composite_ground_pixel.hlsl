#include "pixel.hlsli"

// The shadows on the ground under the grass, seen from above.

Texture2D<float4> groundHeights : register(t0);
Texture2D<float4> shadowMap : register(t1);
SamplerState groundHeightsSampler : register(s0);
SamplerState shadowMapSampler : register(s1);

static const float3x4 kToWorld = float3x4(c[0], c[1], c[2]);
static float groundHeight = c[4].x;
static const float3x4 kToShadowMap = float3x4(c[5], c[6], c[7]);
static float litValue = c[9].x;
static float shadowedValue = c[9].y;

float4 GrassShadowCapture(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    float3 world = mul(kToWorld, float4(place.x, 0.0, place.y, 1.0));
    world.y += groundHeight * Arranged(groundHeights.Sample(groundHeightsSampler, place), 0).w;
    const float3 seen = mul(kToShadowMap, float4(world, 1.0));
    const float2 shadowPlace = seen.xy * float2(0.5, -0.5) + 0.5;
    const float nearest = Arranged(shadowMap.Sample(shadowMapSampler, shadowPlace), 1).x;
    return Tested(seen.z - nearest >= 0.0 ? shadowedValue : litValue);
}
