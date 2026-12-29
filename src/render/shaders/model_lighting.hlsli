#ifndef DENUT_MODEL_LIGHTING_HLSLI
#define DENUT_MODEL_LIGHTING_HLSLI

#include "model_constants.hlsli"

Texture2D<float4> shadowRotations : register(t12); // or with rays what rays.hlsl's Join drew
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

// What the rays of the RTX options found for the pixel, once FindRays has looked. These are for where they found nothing.
static float raySun = -1.0; // or how much of the sun gets here
static float rayLamps = 1.0;
static float4 rayAround = float4(0.0, 0.0, 0.0, 1.0); // the light from the surfaces around, and how open the place is
static float3 rayLean = 0.0; // along the surface, to where more of that light comes from
static bool hasRays = false;

// Whether the light is added up as natural_light.hlsli says, which only Direct3D 12 has.
bool IsNatural()
{
#ifdef __spirv__
    return false;
#else
    return (rayLight.x & 256) != 0; // render::kRaysForOverhaul
#endif
}

// Of the four texels around the pixel, by how near their surfaces are to its own. Only Direct3D 12 has rays.
void FindRays(float3 position, float2 pixel)
{
#ifndef __spirv__
    const uint kSun = 2; // render::RayEffect
    [branch]
    if (rayLight.x)
    {
        const int2 size = int2(rayLight.zw);
        const float away = -dot(float4(position, 1.0), ViewRow(2));
        const float perTolerance = 1.0 / (0.03 * away + 0.1);
        const float2 place = pixel / float(rayLight.y) - 0.5;
        const int2 first = int2(floor(place));
        const float2 between = place - floor(place);
        float4 around = 0.0;
        float2 reached = 0.0;
        float3 lean = 0.0;
        float weights = 0.0;
        [unroll]
        for (uint i = 0; i < 4; ++i)
        {
            const int2 corner = int2(i & 1, i >> 1);
            const int2 there = clamp(first + corner, 0, size - 1);
            const float3 sharp = shadowRotations.Load(int3(there.x + size.x, there.y, 0)).xyz;
            const float2 shares = corner != 0 ? between : 1.0 - between;
            const float weight = sharp.x > 0.0 ? (shares.x * shares.y + 1e-3) * saturate(1.0 - abs(sharp.x - away) * perTolerance)
                                               : 0.0;
            around += shadowRotations.Load(int3(there, 0)) * weight;
            reached += sharp.yz * weight;
            lean += shadowRotations.Load(int3(there.x + 2 * size.x, there.y, 0)).xyz * weight;
            weights += weight;
        }
        [flatten]
        if (weights > 1e-4)
        {
            hasRays = true;
            rayAround = around / weights;
            rayLean = lean / weights;
            rayLamps = reached.y / weights;
            raySun = rayLight.x & kSun ? reached.x / weights : -1.0;
        }
    }
#endif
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
float MappedVisibility(float4 world, float distance, float2 pixel, uint biases, out float depth)
{
    float2 turn = shadowRotations.SampleLevel(shadowRotationSampler, floor(pixel) / 32.0, 0).yx * 2.0 - 1.0;
#ifndef __spirv__
    if (rayLight.x)
        sincos(6.2831853 * frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715)))), turn.x, turn.y);
#endif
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

// The same from the rays where they know it.
float SunVisibility(float3 position, float2 pixel, uint biases, out float depth)
{
    const float4 world = float4(position, 1.0);
    const float distance = -dot(world, ViewRow(2));
    float reached = raySun;
    [branch]
    if (raySun >= 0.0)
        depth = PlaceInCascade(world, distance > cascadeStarts.z ? 2 : distance > cascadeStarts.y ? 1 : 0, biases).z;
    else
        reached = MappedVisibility(world, distance, pixel, biases, depth);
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

// A smaller highlight is a brighter one, as it's all of the same light.
float GleamOf(float gloss)
{
    const float kSmallest = 256.0;
    return natural.gleam * (clamp(gloss, 0.0, kSmallest) + 2.0) / 8.0;
}

void AddSun(inout Lighting lighting, float3 normal, float3 toEye, float gloss, float visibility)
{
    const float3 halfway = SafeNormalize(toEye + sunDirection);
    lighting.sunGleam = Power(saturate(dot(halfway, normal)), gloss) * visibility;
    lighting.sunlight = visibility * (IsNatural() ? natural.sun : sunColour);
    lighting.sunFacing = saturate(dot(sunDirection, normal));
    lighting.diffuse += lighting.sunFacing * lighting.sunlight;
    lighting.gleam += lighting.sunGleam * (IsNatural() ? natural.sun * (GleamOf(gloss) * lighting.sunFacing) : sunColour);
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
        float gleam = Power(saturate(dot(toLight, mirrored)), gloss) * rayLamps;
        float3 colour = light.colour * strength;
        if (IsNatural())
        {
            colour = LightOf(colour) * natural.lamps;
            gleam *= GleamOf(gloss) * saturate(dot(toLight, normal));
        }
        lighting.diffuse += saturate(dot(toLight, normal)) * rayLamps * colour;
        lighting.gleam += gleam * colour;
    }
}

void AddFill(inout Lighting lighting, float3 normal)
{
    const float4 ambient = float4(1.0, normal.yzx);
    const float3 sky = float3(dot(ambient, ambientRed), dot(ambient, ambientGreen), dot(ambient, ambientBlue));
    const float3 everywhere = saturate(dot(fillDirection, normal)) * fillColour + sky;
    [branch]
    if (IsNatural())
    {
        const float kLeast = 0.15; // of the light around, on a bump that faces away from it
        lighting.diffuse += hasRays ? rayAround.xyz * max(1.0 + natural.bumps * dot(rayLean, normal), kLeast)
                                    : LightOf(everywhere) * natural.rest;
        const float exposure = shadowRotations.Load(int3(2 * rayLight.z, 0, 0)).w;
        lighting.diffuse = ShownLight(lighting.diffuse, exposure, natural);
        lighting.gleam = ShownLight(lighting.gleam, exposure, natural);
        lighting.sunlight = ShownLight(lighting.sunlight, exposure, natural);
    }
    else
    {
        lighting.diffuse += everywhere * rayAround.w + rayAround.xyz;
    }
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
