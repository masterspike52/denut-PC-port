#include "effects_pixel.hlsli"

// The leaves and scraps that the wind carries.

static float3 fromLight = c[192].xyz;

Texture2D<float4> picture : register(t0);
SamplerState pictureSampler_linear : register(s0);
Texture2D<float4> normals : register(t1);
SamplerState normalsSampler_linear : register(s1);

float4 WindRender(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float4 colour = Arranged(picture.Sample(pictureSampler_linear, place), 0);
    const float3 onSurface = Arranged(normals.Sample(normalsSampler_linear, place), 1).xyz * 2.0 - 1.0;
    const float3 normal = mul(onSurface, float3x3(input.tangent0.xyz, input.binormal0.xyz, input.normal0.xyz));
    const float light = saturate(dot(normal, -fromLight)) * 0.7 + 0.8;
    return Tested(float4(colour.xyz * light, colour.w));
}
