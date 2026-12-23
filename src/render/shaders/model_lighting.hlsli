#ifndef DENUT_MODEL_LIGHTING_HLSLI
#define DENUT_MODEL_LIGHTING_HLSLI

#include "model_constants.hlsli"

Texture2D<float4> shadowRotations : register(t12);
Texture2D<float4> nearShadows : register(t13);
Texture2D<float4> middleShadows : register(t14);
Texture2D<float4> farShadows : register(t15);
SamplerState shadowRotationSampler : register(s12);
SamplerState nearShadowSampler_point_mippoint_aniso0 : register(s13);
SamplerState middleShadowSampler_point_mippoint_aniso0 : register(s14);
SamplerState farShadowSampler_point_mippoint_aniso0 : register(s15);

float3 SafeNormalize(float3 v)
{
    const float square = dot(v, v);
    return square > 0.0 ? v * rsqrt(square) : 0.0;
}

// Of something from 0 to 1, which stays 1 with any exponent, even an endless one from a gloss of nothing.
float Power(float base, float exponent)
{
    return exponent == 0.0 || base >= 1.0 ? 1.0 : exp2(exponent * log2(base));
}

// How much of eight places around the point the sun reaches, turned by a different angle in each pixel of a 32 x 32 tile.
// Also gives the point's depth in the shadow map it's looked up in.
float SunVisibility(float3 position, float2 pixel, uint biases, out float depth)
{
    static const float2 kPlaces[8] = {
        float2(0.0, 0.0), float2(0.574619, 0.685879), float2(-0.040088, 0.536087), float2(-0.757088, 0.349334),
        float2(-0.670445, -0.179949), float2(-0.419418, -0.616039), float2(0.440453, -0.639399), float2(0.527837, -0.085868)};
    const float kTexel = 1.0 / 1024.0;

    const float4 world = float4(position, 1.0);
    const float distance = -dot(world, ViewRow(2));
    const uint cascade = distance > cascadeStarts.z ? 2 : distance > cascadeStarts.y ? 1 : 0;

    const float2 turn = Arranged(shadowRotations.SampleLevel(shadowRotationSampler, floor(pixel) / 32.0, 0), 12).yx;
    // The farthest cascade's places are four times closer together.
    const float2 axis = (turn * 2.0 - 1.0) * kTexel * (cascade == 2 ? 0.25 : 1.0);
    const float2 across = float2(-axis.y, axis.x);

    const uint row = cascade * 4;
    const float2 clip = float2(dot(world, CascadeRow(row)), dot(world, CascadeRow(row + 1)));
    const float2 middle = clip * float2(0.5, -0.5) + 0.5;
    depth = dot(world, CascadeRow(row + 2));
    if (biases >= 1)
        depth -= cascade == 2 ? shadowBiases.w : cascade == 1 ? shadowBiases.z : shadowBiases.y;
    if (biases == 2)
        depth -= shadowBiases.x;

    float reached = 0.0;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const float2 place = middle + kPlaces[i].x * axis + kPlaces[i].y * across;
        float blocker;
        [branch]
        if (cascade == 2)
            blocker = Arranged(farShadows.SampleLevel(farShadowSampler_point_mippoint_aniso0, place, 0), 15).x;
        else if (cascade == 1)
            blocker = Arranged(middleShadows.SampleLevel(middleShadowSampler_point_mippoint_aniso0, place, 0), 14).x;
        else
            blocker = Arranged(nearShadows.SampleLevel(nearShadowSampler_point_mippoint_aniso0, place, 0), 13).x;
        reached += blocker >= depth ? 0.125 : 0.0;
    }
    return reached;
}

float SunVisibility(float3 position, float2 pixel, uint biases)
{
    float depth;
    return SunVisibility(position, pixel, biases, depth);
}

struct Lighting
{
    float3 diffuse;
    float3 gleam;
    float sunGleam; // the sun's alone and without its colour
    float3 sunlight;
};

void AddSun(inout Lighting lighting, float3 normal, float3 toEye, float gloss, float visibility)
{
    const float3 halfway = SafeNormalize(toEye + sunDirection);
    lighting.sunGleam = Power(saturate(dot(halfway, normal)), gloss) * visibility;
    lighting.sunlight = visibility * sunColour;
    lighting.diffuse += saturate(dot(sunDirection, normal)) * lighting.sunlight;
    lighting.gleam += lighting.sunGleam * sunColour;
}

// Switches 243, 245 ... 253 say how many there are, and the one after each whether it has a cone.
void AddNearLights(inout Lighting lighting, float3 position, float3 normal, float3 toEye, float gloss)
{
    const float kConeEdge = 3.0;
    const float3 mirrored = 2.0 * dot(toEye, normal) * normal - toEye;
    for (uint i = 0; i < kLightCount && Switch(243 + 2 * i); ++i)
    {
        const NearLight light = NearLightAt(i);
        const float3 offset = light.position - position;
        const float distance = length(offset);
        float strength = saturate(light.radiusOverRange - distance * light.inverseRange);
        if (strength <= 0.0)
            continue;
        const float3 toLight = offset / distance;
        if (Switch(244 + 2 * i))
            strength *= saturate(kConeEdge * saturate(dot(toLight, -light.direction) - light.coneCosine));
        if (strength <= 0.0)
            continue;
        lighting.diffuse += saturate(dot(toLight, normal) * strength) * light.colour;
        lighting.gleam += Power(saturate(dot(toLight, mirrored)), gloss) * strength * light.colour;
    }
}

void AddFill(inout Lighting lighting, float3 normal)
{
    const float4 ambient = float4(1.0, normal.yzx);
    lighting.diffuse += saturate(dot(fillDirection, normal)) * fillColour;
    lighting.diffuse += float3(dot(ambient, ambientRed), dot(ambient, ambientGreen), dot(ambient, ambientBlue));
}

// Switch 130 is set while the frame's exposure adapts: the tint then holds the exposure.
float4 Expose(float4 colour)
{
    if (!Switch(130))
        return colour;
    colour.xyz = 1.5 * colour.xyz * tint.xyz / (colour.xyz * tint.xyz + 1.0);
    colour.w *= tint.w;
    return colour;
}

// Switch 131 is for a picture without its colours.
float3 Grey(float3 colour)
{
    return Switch(131) ? 0.5 * dot(colour, float3(0.3, 0.6, 0.1)) + 0.5 : colour;
}

#endif
