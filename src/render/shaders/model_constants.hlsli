#ifndef DENUT_MODEL_CONSTANTS_HLSLI
#define DENUT_MODEL_CONSTANTS_HLSLI

#include "pixel.hlsli"

// The pixel constants that every model's shader shares; those before c28 are the material's own.
static const uint kPaintRegister = 69;

static const uint kLightCount = 6;
static const uint kCascadeCount = 3;

// A light near the model, as the game's ShaderLight.
struct NearLight
{
    float3 position;
    float inverseRange;
    float3 colour;
    float radiusOverRange;
    float3 direction;
    float coneCosine;
};

static float3 sunColour = c[32].xyz;
static float4 ambientRed = c[35]; // the constant part, then what y, z and x of the normal add
static float4 ambientGreen = c[37];
static float4 ambientBlue = c[39];
static float3 slotColour = c[42].xyz; // hue, saturation and lightness
static float4 tint = c[45];
static float4 shadowBiases = c[46];  // x is for all, y is the nearest cascade's, then z and w
static float4 cascadeStarts = c[47]; // how far from the eye each begins, the nearest first
static float3 sunDirection = c[51].xyz; // towards the sun
static float3 eye = c[52].xyz;
static float4 paintAmounts = c[kPaintRegister]; // of the paint, of what's under it, of the paint's bumps and of the others
static float4 clock = c[74];
static float3 fillColour = c[81].xyz;
static float3 fillDirection = c[82].xyz;

// The camera's right, up and back.
float4 ViewRow(uint row)
{
    return c[53 + row];
}

// Four rows a cascade, the nearest first.
float4 CascadeRow(uint row)
{
    return c[57 + row];
}

NearLight NearLightAt(uint index)
{
    const uint at = 83 + 3 * index;
    NearLight light;
    light.position = c[at].xyz;
    light.inverseRange = c[at].w;
    light.colour = c[at + 1].xyz;
    light.radiusOverRange = c[at + 1].w;
    light.direction = c[at + 2].xyz;
    light.coneCosine = c[at + 2].w;
    return light;
}

#endif
