#include "scene_depth.hlsli"

// Shade where things are close together, from the scene's depths: a graphics option of the port's own.
Texture2D<float> shade : register(t2);
Texture2D<float> fewDistances : register(t3); // one of each kFewStep in both directions

static const int kFewStep = 4;           // scene_effects.cpp has the same as kBlockSize
static const float kFewFrom = 16.0;      // texels away, where it hardly matters which one near a place is looked at
static const float kRadius = 1.5; // in metres
static const float kStrength = 2.5;
static const float kLeastSlope = 0.1; // or flat ground would shade itself
static const float kLargestShare = 0.2; // of the picture that the radius covers

float ShadeAt(int2 texel)
{
    return shade.Load(int3(Inside(texel), 0));
}

// A triangle over the whole viewport.
float4 FullVertex(uint number : SV_VertexID) : SV_Position
{
    return float4(number == 1 ? 3.0 : -1.0, number == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

float Distances(float4 position : SV_Position) : SV_Target0
{
    return DistanceOf(sceneDepth.Load(int3(int2(position.xy) * pixelsPerTexel, 0)));
}

float DistancesOfSamples(float4 position : SV_Position) : SV_Target0
{
    return DistanceOf(sampledSceneDepth.Load(int2(position.xy) * pixelsPerTexel, 0));
}

float FewDistances(float4 position : SV_Position) : SV_Target0
{
    return DistanceAt(int2(position.xy) * kFewStep);
}

// The place of one of the few texels in fewDistances, which all fit into the card's cache.
float3 PositionAmongFew(int2 texel)
{
    const int2 few = int2(uint2(Inside(texel)) / uint(kFewStep));
    return PositionOf(Inside(few * kFewStep), fewDistances.Load(int3(few, 0)));
}

// Looks along a spiral with seven turns, at another angle in each texel, for what is in front of the surface.
float Shade(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy);
    const float3 here = PositionAt(texel);
    if (here.z >= kFadeEnd)
        return 1.0;

    // The surface's slope is that of the side where the distance changes less, or it would bend at edges.
    const float3 right = PositionAt(texel + int2(1, 0));
    const float3 left = PositionAt(texel - int2(1, 0));
    const float3 below = PositionAt(texel + int2(0, 1));
    const float3 above = PositionAt(texel - int2(0, 1));
    const float3 across = abs(right.z - here.z) < abs(here.z - left.z) ? right - here : here - left;
    const float3 down = abs(below.z - here.z) < abs(here.z - above.z) ? below - here : here - above;
    const float3 slope = cross(across, down);
    float3 normal = slope * rsqrt(max(dot(slope, slope), 1e-12));
    if (dot(normal, here) > 0.0)
        normal = -normal;

    const float2 reach = min(kRadius / (2.0 * here.z * projection.zw), kLargestShare) * area.zw;
    const float turn = Scattered(position.xy) * 6.2831853;
    const float perSample = 1.0 / float(sampleCount);
    float covered = 0.0;
    [loop]
    for (int i = 0; i < sampleCount; ++i)
    {
        const float share = (float(i) + 0.5) * perSample;
        const float angle = share * 43.9822972 + turn;
        const float2 to = float2(cos(angle), sin(angle)) * reach * share;
        const int2 there = int2(floor(position.xy + to));
        float3 offset;
        [branch]
        if (pixelsPerTexel == 1 && dot(to, to) >= kFewFrom * kFewFrom)
            offset = PositionAmongFew(there) - here;
        else
            offset = PositionAt(there) - here;
        const float square = dot(offset, offset);
        const float nearness = saturate(1.0 - square / (kRadius * kRadius));
        covered += max(dot(offset, normal) * rsqrt(square + 1e-4) - kLeastSlope, 0.0) * nearness;
    }
    const float light = saturate(1.0 - kStrength * covered * perSample);
    return lerp(light, 1.0, saturate((here.z - kFadeStart) / (kFadeEnd - kFadeStart)));
}

// Nine texels in one direction, without those of other surfaces.
float Blur(float4 position : SV_Position) : SV_Target0
{
    const int2 texel = int2(position.xy);
    const float here = DistanceAt(texel);
    float sum = ShadeAt(texel);
    if (here >= kFadeEnd)
        return sum;
    const float perTolerance = 1.0 / Tolerance(here);
    float weights = 1.0;
    [unroll]
    for (int i = -4; i <= 4; ++i)
    {
        if (i == 0)
            continue;
        const int2 other = texel + direction * i;
        const float weight = exp(-float(i * i) / 8.0) * saturate(1.0 - abs(DistanceAt(other) - here) * perTolerance);
        sum += ShadeAt(other) * weight;
        weights += weight;
    }
    return sum / weights;
}

// For a pixel of the scene, what the four texels around it have, by how near their surfaces are to its own.
float4 ShadeFor(int2 pixel, float depth)
{
    const float here = DistanceOf(depth);
    if (here >= kFadeEnd)
        return 1.0;
    const int2 first = int2(uint2(pixel) / uint(pixelsPerTexel));
    if (pixelsPerTexel == 1)
        return ShadeAt(first);
    const float2 between = float2(pixel - first * pixelsPerTexel) / float(pixelsPerTexel);
    const float perTolerance = 1.0 / Tolerance(here);
    float sum = 0.0;
    float weights = 0.0;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 corner = int2(i & 1, i >> 1);
        const float2 shares = corner != 0 ? between : 1.0 - between;
        const float closeness = saturate(1.0 - abs(DistanceAt(first + corner) - here) * perTolerance);
        const float weight = (shares.x * shares.y + 1e-3) * closeness;
        sum += ShadeAt(first + corner) * weight;
        weights += weight;
    }
    return weights > 1e-4 ? sum / weights : ShadeAt(first);
}

float4 Darken(float4 position : SV_Position) : SV_Target0
{
    const int2 pixel = int2(position.xy);
    return ShadeFor(pixel, sceneDepth.Load(int3(pixel, 0)));
}

float4 DarkenSamples(float4 position : SV_Position) : SV_Target0
{
    const int2 pixel = int2(position.xy);
    return ShadeFor(pixel, sampledSceneDepth.Load(pixel, 0));
}
