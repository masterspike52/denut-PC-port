#include "particles_pixel.hlsli"

// Particles that are drawn as points and lit by the sun, with their normals in a second texture.

Texture2D<float4> image : register(t0);
Texture2D<float4> normals : register(t1);
Texture2D<float4> softEdgedNormals : register(t2); // as the scene's depths have the other's place
SamplerState imageSampler : register(s0);
SamplerState normalSampler : register(s1);
SamplerState softEdgedNormalSampler : register(s2);

float3 UnpackNormal(float2 packed)
{
    const float2 slope = packed * 2.0 - 1.0;
    return float3(slope, sqrt(saturate(1.0 - dot(slope, slope))));
}

// A power of 0 gives a highlight everywhere, as in the game.
float3 Highlight(float3 normal)
{
    const float strength = highlightPower > 0.0 ? pow(max(dot(halfway, normal), 0.0), highlightPower) : 1.0;
    return highlightColour * strength;
}

float3 Lit(float3 colour, float3 normal, float shade)
{
    return colour * DiffuseLight(normal, shade) * particleColour + Highlight(normal) * shade;
}

float4 NormalMapped(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float4 colour = Arranged(image.Sample(imageSampler, place), 0);
    const float3 normal = UnpackNormal(Arranged(normals.Sample(normalSampler, place), 1).xy);
    return Tested(float4(Lit(colour.xyz, normal, 1.0), colour.w * input.texcoord0.w));
}

float4 SoftEdged(PixelInput input, float2 where, float alpha, float shade)
{
    const float4 colour = Arranged(image.Sample(imageSampler, where), 0);
    const float3 normal = UnpackNormal(Arranged(softEdgedNormals.Sample(softEdgedNormalSampler, where), 2).xy);
    return Tested(float4(Lit(colour.xyz, normal, shade),
                         colour.w * alpha * SoftEdge(input.position, input.texcoord0.x)));
}

float4 NormalMappedSoftEdged(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return SoftEdged(input, place, input.texcoord0.y, 1.0);
}

// Half as light in a shadow, where its brightness is 0 rather than a half.
float4 NormalMappedSoftEdgedShadowed(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return SoftEdged(input, place, input.texcoord0.y, input.texcoord0.z + 0.5);
}

float4 NormalMappedSoftEdgedTheta(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float3 turn = float3(-input.texcoord0.y, input.texcoord0.yz);
    return SoftEdged(input, Turned(place, turn), input.texcoord0.w, 1.0);
}
