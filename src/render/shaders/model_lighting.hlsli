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

static const float kShadowTexel = 1.0 / 1024.0;

// render::ShadowSoftness, but for the game's own.
static const uint kShadowsSoft = 1;
static const uint kShadowsSoftest = 3;

// Of the four texels around a place, by how near they are, those that let the sun through to that depth.
float ReachedAround(Texture2D<float4> shadows, SamplerState exact, float2 place, float depth, float depthPerPlace)
{
    float2 size;
    shadows.GetDimensions(size.x, size.y);
    const float2 texel = place * size - 0.5;
    const float2 share = frac(texel);
    const float4 blockers = shadows.GatherRed(exact, (floor(texel) + 1.0) / size);
    const float4 lit = blockers >= depth - 0.5 * depthPerPlace / size.x ? 1.0 : 0.0;
    const float2 rows = lerp(lit.wx, lit.zy, share.x);
    return lerp(rows.x, rows.y, share.y);
}

// The graphics option's softer edges: more of the map, over a disc that's as wide in the world in each cascade. A surface
// must not shade itself, so the depth is nearer to the sun the farther a place is from the middle.
float SoftVisibility(float2 middle, float depth, uint cascade, float2 turn)
{
    const float scale = max(length(CascadeRow(cascade * 4).xyz), 1e-6);
    const float depthPerPlace = 2.0 * length(CascadeRow(cascade * 4 + 2).xyz) / scale;
    const float least = kShadowTexel * (cascade == 2 ? 0.25 : 1.0);
    const float wanted = kShadowTexel * (shadowSoftness == kShadowsSoftest ? 4.0 : 2.0) * scale /
                         max(length(CascadeRow(0).xyz), 1e-6);
    const float radius = shadowSoftness == kShadowsSoft ? least : max(wanted, least);
    const uint count = shadowSoftness == kShadowsSoft ? 8 : 16;
    float reached = 0.0;
    [loop]
    for (uint i = 0; i < count; ++i)
    {
        const float away = sqrt((float(i) + 0.5) / float(count)) * radius;
        float2 step;
        sincos(float(i) * 2.39996323, step.y, step.x);
        const float2 place = middle + away * (step.x * turn + step.y * float2(-turn.y, turn.x));
        const float nearer = depth - max(away - least, 0.0) * depthPerPlace;
        [branch]
        if (cascade == 2)
            reached += ReachedAround(farShadows, farShadowSampler_point_mippoint_aniso0, place, nearer, depthPerPlace);
        else if (cascade == 1)
            reached += ReachedAround(middleShadows, middleShadowSampler_point_mippoint_aniso0, place, nearer, depthPerPlace);
        else
            reached += ReachedAround(nearShadows, nearShadowSampler_point_mippoint_aniso0, place, nearer, depthPerPlace);
    }
    return reached / float(count);
}

// Where a point is in a cascade's map, and in z the depth it's compared with there.
float3 PlaceInCascade(float4 world, uint cascade, uint biases)
{
    const uint row = cascade * 4;
    const float2 clip = float2(dot(world, CascadeRow(row)), dot(world, CascadeRow(row + 1)));
    float depth = dot(world, CascadeRow(row + 2));
    if (biases >= 1)
        depth -= cascade == 2 ? shadowBiases.w : cascade == 1 ? shadowBiases.z : shadowBiases.y;
    if (biases == 2)
        depth -= shadowBiases.x;
    return float3(clip * float2(0.5, -0.5) + 0.5, depth);
}

// How much of eight places around the point the sun reaches.
float SharpVisibility(Texture2D<float4> shadows, SamplerState exact, float3 place, float2 axis)
{
    static const float2 kPlaces[8] = {
        float2(0.0, 0.0), float2(0.574619, 0.685879), float2(-0.040088, 0.536087), float2(-0.757088, 0.349334),
        float2(-0.670445, -0.179949), float2(-0.419418, -0.616039), float2(0.440453, -0.639399), float2(0.527837, -0.085868)};

    const float2 across = float2(-axis.y, axis.x);
    float reached = 0.0;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const float2 around = place.xy + kPlaces[i].x * axis + kPlaces[i].y * across;
        reached += shadows.SampleLevel(exact, around, 0).x >= place.z ? 0.125 : 0.0;
    }
    return reached;
}

// The places are turned by a different angle in each pixel of a 32 x 32 tile. The cascade is only picked once, with all
// that differs by it known in each branch. Also gives the point's depth in the shadow map it's looked up in.
float SunVisibility(float3 position, float2 pixel, uint biases, out float depth)
{
    const float4 world = float4(position, 1.0);
    const float distance = -dot(world, ViewRow(2));
    const float2 turn = shadowRotations.SampleLevel(shadowRotationSampler, floor(pixel) / 32.0, 0).yx * 2.0 - 1.0;
    const float2 axis = turn * kShadowTexel;
    float3 place;
    float reached;
    [branch]
    if (shadowSoftness)
    {
        const uint cascade = distance > cascadeStarts.z ? 2 : distance > cascadeStarts.y ? 1 : 0;
        place = PlaceInCascade(world, cascade, biases);
        reached = SoftVisibility(place.xy, place.z, cascade, turn);
    }
    else if (distance > cascadeStarts.z)
    {
        // Its places are four times closer together.
        place = PlaceInCascade(world, 2, biases);
        reached = SharpVisibility(farShadows, farShadowSampler_point_mippoint_aniso0, place, axis * 0.25);
    }
    else if (distance > cascadeStarts.y)
    {
        place = PlaceInCascade(world, 1, biases);
        reached = SharpVisibility(middleShadows, middleShadowSampler_point_mippoint_aniso0, place, axis);
    }
    else
    {
        place = PlaceInCascade(world, 0, biases);
        reached = SharpVisibility(nearShadows, nearShadowSampler_point_mippoint_aniso0, place, axis);
    }
    depth = place.z;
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
    float sunFacing; // the sun's share in diffuse
};

void AddSun(inout Lighting lighting, float3 normal, float3 toEye, float gloss, float visibility)
{
    const float3 halfway = SafeNormalize(toEye + sunDirection);
    lighting.sunGleam = Power(saturate(dot(halfway, normal)), gloss) * visibility;
    lighting.sunlight = visibility * sunColour;
    lighting.sunFacing = saturate(dot(sunDirection, normal));
    lighting.diffuse += lighting.sunFacing * lighting.sunlight;
    lighting.gleam += lighting.sunGleam * sunColour;
}

// While there's no other light yet.
void ShadeSun(inout Lighting lighting, float visibility)
{
    lighting.sunGleam *= visibility;
    lighting.sunlight *= visibility;
    lighting.diffuse *= visibility;
    lighting.gleam *= visibility;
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
