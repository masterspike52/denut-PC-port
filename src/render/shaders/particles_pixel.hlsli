#ifndef DENUT_PARTICLES_PIXEL_HLSLI
#define DENUT_PARTICLES_PIXEL_HLSLI

#include "point_place.hlsli"

// For particles that are drawn as points, with the constants that GpuParticleBuffer_Draw in gpu_particles.cpp sets.

Texture2D<float4> sceneDepths : register(t1);
SamplerState depthSampler_point : register(s1);

static float4 depthTerms = c[192]; // the projection's, for the distance that a depth stands for
static float edgeSharpness = c[193].z; // 1 / the distance over which a soft edge fades
static float2 tileCorner = c[194].xy;
static float3 light = c[195].xyz;
static float3 secondLight = c[196].xyz; // by the particle's brightness

static float3 lightDirection = c[4].xyz; // these are the normal-mapped ones' only
static float3 lightColour = c[5].xyz;
static float3 ambientColour = c[6].xyz;
static float3 halfway = c[7].xyz; // between the light and the eye
static float3 highlightColour = c[8].xyz;
static float highlightPower = c[8].w;
static float3 particleColour = c[9].xyz;

// The place in the texture of a point that's turned. The turn has the angle's sine negated, the sine and the cosine.
float2 Turned(float2 place, float3 turn)
{
    const float2 fromMiddle = place - 0.5;
    return float2(dot(fromMiddle, turn.zx), dot(fromMiddle, turn.yz)) + 0.5;
}

float3 LightOn(float brightness)
{
    return brightness * secondLight + light;
}

float SceneDepth(float4 position)
{
    float2 size;
    sceneDepths.GetDimensions(size.x, size.y);
    const float2 where = (floor(position.xy) + tileCorner + 0.5) / size;
    const float depth = 1.0 - Arranged(sceneDepths.Sample(depthSampler_point, where), 1).x;
    return (depth * depthTerms.w + depthTerms.y) / (depth * depthTerms.z + depthTerms.x);
}

// Fades where the scene is close behind the particle or before it.
float SoftEdge(float4 position, float viewDepth)
{
    return saturate(edgeSharpness * abs(viewDepth - SceneDepth(position)));
}

float3 DiffuseLight(float3 normal, float shade)
{
    const float facing = dot(normal, -lightDirection) * 0.667 + 0.333;
    return lightColour * abs(facing * shade) + ambientColour;
}

#endif
