#ifndef DENUT_RAYS_HLSLI
#define DENUT_RAYS_HLSLI

#include "natural_light.hlsli"

// What all passes of the RTX options know, from src/render/ray_passes.cpp: b0 is its RayConstants.
static const uint kRaysForCorners = 1; // render::RayEffect
static const uint kRaysForSun = 2;
static const uint kRaysForLights = 4;
static const uint kRaysForBounce = 8;
static const uint kRaysForGlow = 16;
static const uint kRaysForOverhaul = 256;
static const uint kMostLamps = 32;
static const uint kMostGlows = 64;

struct Lamp
{
    float3 position;
    float inverseRange;
    float3 colour;
    float radiusOverRange;
    float3 direction;
    float coneCosine;
};

// Something that shines by itself: render::RayGlow in ray_instance.h.
struct Glow
{
    float3 middle;
    float radius;
    float power;
    uint surface;
    uint triangles;
    float turn;
    float4 toWorld[3];
};

cbuffer RayConstants : register(b0)
{
    float4 area;           // the viewport in texels: its left, its top, its width and its height
    float4 projection;     // the depth's scale, with 1 added, and offset, and one over the scales of x and y
    float4 lastProjection; // the frame's before, as is the next view
    float4 view[3];        // from the world to the eye's right, up and back
    float4 lastView[3];
    float4 sunColour;
    float4 sunDirection; // towards it
    float4 sunDepth;     // how deep a place is in the game's shadow map
    uint effects;
    uint frame;
    uint raysAround; // for each texel
    uint lampCount;
    uint2 size; // of the passes' textures
    int step;   // between the texels that are smoothed together
    uint hasLast;
    float texelAngle; // how much a texel covers at a metre's distance
    uint tones;       // what's done with the models' colours in the end
    float waterHeight;
    uint shown;       // render::RayView
    float2 waterSize; // of the picture that the water mirrors, in texels
    float texelsPerPixel; // of the scene
    uint isNight;
    NaturalLight natural;
    float adaptation; // how much of the way to a new exposure this frame goes
    float skyLight;   // times the overhaul's
    uint glowCount;
    float lightAmount; // about how much light there is by the options, over the game's
    float4 ambient[3]; // as in model_constants.hlsli, like the next ones
    float4 fillColour;
    float4 fillDirection;
    float4 tint;
    Lamp lamps[kMostLamps];
    Glow glows[kMostGlows];
};

static const uint kTints = 1;
static const uint kExposes = 2;

float3 EyePosition()
{
    return -(view[0].xyz * view[0].w + view[1].xyz * view[1].w + view[2].xyz * view[2].w);
}

int2 Inside(int2 texel)
{
    const int2 first = int2(area.xy);
    return clamp(texel, first, first + int2(area.zw) - 1);
}

// Where the scene is that far from the eye, in a texel's middle.
float3 WorldOf(int2 texel, float away)
{
    const float2 place = (float2(texel) + 0.5 - area.xy) / area.zw;
    const float3 inEye = float3(float2(place.x * 2.0 - 1.0, 1.0 - place.y * 2.0) * projection.zw, -1.0) * away -
                         float3(view[0].w, view[1].w, view[2].w);
    return view[0].xyz * inEye.x + view[1].xyz * inEye.y + view[2].xyz * inEye.z;
}

float2 PackNormal(float3 normal)
{
    const float2 flat = normal.xy / (abs(normal.x) + abs(normal.y) + abs(normal.z));
    return normal.z >= 0.0 ? flat : (1.0 - abs(flat.yx)) * (flat >= 0.0 ? 1.0 : -1.0);
}

float3 UnpackNormal(float2 flat)
{
    float3 normal = float3(flat, 1.0 - abs(flat.x) - abs(flat.y));
    if (normal.z < 0.0)
        normal.xy = (1.0 - abs(normal.yx)) * (normal.xy >= 0.0 ? 1.0 : -1.0);
    return normalize(normal);
}

// Two numbers from 0 to 1 that a texel's frames spread evenly. Those with another number have nothing to do with them.
float2 Scattered(uint2 texel, uint number)
{
    uint3 v = uint3(texel, number) * 1664525 + 1013904223;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v ^= v >> 16;
    v.x += v.y * v.z;
    v.y += v.z * v.x;
    return frac(float2(v.xy >> 8) / 16777216.0 + float(frame % 1024) * float2(0.75487767, 0.56984029));
}

// Two directions across that one.
void SidesOf(float3 direction, out float3 side, out float3 other)
{
    side = normalize(cross(direction, abs(direction.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0)));
    other = cross(direction, side);
}

float3 InDisc(float3 direction, float radius, float2 random)
{
    float3 side;
    float3 other;
    SidesOf(direction, side, other);
    const float turn = random.x * 6.2831853;
    return (side * cos(turn) + other * sin(turn)) * sqrt(random.y) * radius;
}

// A direction away from a surface, as often as it counts for the light on it.
float3 Around(float3 normal, float2 random)
{
    return normalize(InDisc(normal, 1.0, random) + normal * sqrt(max(1.0 - random.y, 1e-4)));
}

float Brightness(float3 colour)
{
    return dot(colour, float3(0.3, 0.6, 0.1));
}

// The game's own light from everywhere on a surface that faces that way.
float3 AmbientOn(float3 normal)
{
    const float4 parts = float4(1.0, normal.yzx);
    const float3 shown = max(float3(dot(parts, ambient[0]), dot(parts, ambient[1]), dot(parts, ambient[2])), 0.0) +
                         saturate(dot(fillDirection.xyz, normal)) * fillColour.xyz;
    return (effects & kRaysForOverhaul) ? LightOf(shown) * natural.rest : shown;
}

// ---- With bounced light, the models get none of the game's light from everywhere: it's only what the sky shines with
// here. The overhaul takes the sky's own colours instead, and its light is all as natural_light.hlsli has it.

bool IsNatural()
{
    return (effects & kRaysForOverhaul) != 0;
}

float3 SunColour()
{
    return IsNatural() ? natural.sun : max(sunColour.xyz, 0.0);
}

float3 AlbedoOf(float3 colour)
{
    return IsNatural() ? min(LightOf(colour), 0.9) : colour;
}

// The part of AmbientOn's light that comes from one direction: with all of them, a surface gets as much altogether.
float3 AmbientFrom(float3 direction)
{
    const float4 parts = float4(1.0, 1.5 * direction.yzx);
    return max(float3(dot(parts, ambient[0]), dot(parts, ambient[1]), dot(parts, ambient[2])), 0.0) +
           1.5 * saturate(dot(fillDirection.xyz, direction)) * fillColour.xyz;
}

// What a lamp gives to a surface that faces it, as AddNearLights in model_lighting.hlsli works it out.
float3 LampAt(Lamp lamp, float3 position, float3 normal)
{
    const float3 offset = lamp.position - position;
    const float distance = max(length(offset), 1e-4);
    const float3 toLamp = offset / distance;
    const float strength = saturate(lamp.radiusOverRange - distance * lamp.inverseRange) *
                           saturate(3.0 * saturate(dot(toLamp, -lamp.direction) - lamp.coneCosine));
    if (IsNatural())
        return saturate(dot(toLamp, normal)) * natural.lamps * LightOf(strength * lamp.colour);
    return saturate(dot(toLamp, normal) * strength) * lamp.colour;
}

#endif
