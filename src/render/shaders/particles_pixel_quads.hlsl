#include "pixel.hlsli"

// Particles that are quads turned in space, with their normals in a second texture.

Texture2D<float4> image : register(t0);
Texture2D<float4> normals : register(t1);
SamplerState imageSampler_linear : register(s0);
SamplerState normalSampler_linear : register(s1);

static float3 lightDirection = c[193].xyz;

float4 ImageAt(float2 where)
{
    return Arranged(image.Sample(imageSampler_linear, where), 0);
}

// The texture's normal in the world, where the quad has its own normal and what is up on it.
float3 WorldNormal(PixelInput input, float2 where)
{
    const float3 packed = Arranged(normals.Sample(normalSampler_linear, where), 1).xyz;
    const float3 bumps = Normalized(packed * 2.0 - 1.0);
    const float3 normal = input.normal0.xyz;
    const float3 up = input.binormal0.xyz;
    return Normalized(cross(normal, up)) * bumps.x + Normalized(up) * bumps.y + Normalized(normal) * bumps.z;
}

float4 QuadUnlit(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy) * input.colour0);
}

// Lit from a corner that's always the same.
float4 QuadIndependent(PixelInput input) : SV_Target0
{
    const float2 where = input.texcoord0.xy;
    float4 colour = ImageAt(where) * input.colour0;
    colour.xyz *= saturate(0.2 + saturate(dot(WorldNormal(input, where), rsqrt(3.0))));
    return Tested(colour);
}

float4 AssetQuad(PixelInput input) : SV_Target0
{
    const float2 where = float2(input.normal0.w, input.binormal0.w);
    float4 colour = ImageAt(where) * input.colour0;
    const bool isUnlit = Switch(128);
    if (!isUnlit)
        colour.xyz *= saturate(0.5 + saturate(dot(WorldNormal(input, where), -lightDirection)));
    return Tested(colour);
}
