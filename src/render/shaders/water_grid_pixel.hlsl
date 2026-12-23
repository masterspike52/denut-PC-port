#include "water_view.hlsli"

// The simulated water's fine and coarse grid: the bent scene behind it, fog in the depth, a mirrored scene, highlights.

static const float kNoiseSmoothness = 0.7; // how much the noise gives way to the flow where the water is fine
static const float kGreatestShift = 0.2;
static const float kShiftPerDistance = 0.0075;
static const float kHighlightToAlpha = 100.0;

static const uint kUpperPart = 128;   // of a screen that's drawn in two
static const uint kUnderWater = 129;

static const uint kSceneRow = 32;
static const uint kMirrorRow = 34;

static float3 upInView = c[37].xyz;
static float2 depthRange = c[38].zw;
static float3 tangent = c[42].xyz;
static float3 binormal = c[43].xyz;
static float2 flowShares = c[44].xy;
static float mirrorSharpness = c[45].x;
static float fogDensity = c[45].y;
static float2 fogRange = c[45].zw; // the most, and how much of it goes near the surface
static float shiftScale = c[47].x;
static float mirrorScale = c[47].y;
static float fadeBehind = c[47].z;
static float shiftBehind = c[47].w;
static float4 highlightColour = c[48]; // and how sharp it is
static float3 light = c[49].xyz;
static float2 lightRange = c[50].xy;
static float leastMirrored = c[50].z;
static float3 highlightDirection = c[51].xyz;
static float noiseStrength = c[192].y;

Texture2D<float4> scene : register(t0);
Texture2D<float4> sceneDepth : register(t2);
Texture2D<float4> flowNormals : register(t3);
Texture2DArray<float4> noiseNormals : register(t35); // fetch constant 3 as well, but as a stack
Texture2DArray<float4> coarseNoiseNormals : register(t3);
Texture2D<float4> mirrored : register(t4);
SamplerState sceneSampler : register(s0);
SamplerState scenePointSampler_point_t0 : register(s0);
SamplerState sceneSmoothSampler_linear_t0 : register(s1);
SamplerState depthSampler_point : register(s2);
SamplerState flowSampler_linear : register(s3);
SamplerState coarseNoiseSampler_linear_volumelinear : register(s3);
SamplerState mirrorSampler : register(s4);
SamplerState noiseSampler_linear_volumelinear_t3 : register(s5);

float2 Signed(float2 value)
{
    return value * 2.0 - 1.0;
}

float3 NormalFrom(float2 sides, float3 surface)
{
    return sides.x * tangent + sides.y * binormal + sqrt(saturate(1.0 - dot(sides, sides))) * Normalized(surface);
}

float Behind(float2 place, float depth)
{
    return depth - ViewDepth(Arranged(sceneDepth.Sample(depthSampler_point, place), 2).x, depthRange);
}

float FogIn(float distance)
{
    return saturate(fogRange.x - exp2(distance * fogDensity) * fogRange.y);
}

// Shifted up or down, but not into the part of the screen that is drawn at another time.
float ShiftedInPart(float y, float shift)
{
    if (Switch(kUpperPart))
        return (y + shift) * 0.53194 / (0.53333336 + shift);
    return y + shift * saturate(1.0 - abs(3.27296 - 4.27296 * y));
}

// The scene is read with other samplers for the fine grid, and the offset is half a texel where the sampler needs it.
float4 Shade(float3 normal, float3 inView, float3 waterColour, SamplerState straightSampler, SamplerState bentSampler,
             float2 offset)
{
    const bool isUnderWater = Switch(kUnderWater);
    const float4 position = float4(inView, 1.0);
    const float away = abs(inView.z);
    float2 place = float2(dot(position, c[kSceneRow]), dot(position, c[kSceneRow + 1])) / -inView.z + 0.5;
    const float straightBehind = Behind(place, inView.z);
    const float3 straightColour = Arranged(scene.Sample(straightSampler, place + offset), 0).xyz;

    const float shift = isUnderWater ? min(saturate(away * kShiftPerDistance), kGreatestShift)
                                     : rsqrt(away) * shiftScale * saturate(straightBehind * shiftBehind);
    place.x -= shift * normal.x;
    place.y = ShiftedInPart(place.y, isUnderWater ? 0.0 : shift * normal.y);
    const float bentBehind = Behind(place, inView.z);
    const float3 bentColour = Arranged(scene.Sample(bentSampler, place + offset), 0).xyz;
    const float3 behind = lerp(straightColour, bentColour, saturate(bentBehind * fadeBehind));

    const float3 toEye = -Normalized(inView);
    const float3 lit = (saturate(dot(normal, -light)) * lightRange.x + lightRange.y) * waterColour;
    if (isUnderWater)
        return float4(lerp(behind, lit, FogIn(away)), 0.0);

    const float3 colour = lerp(behind, lit, FogIn(max(straightBehind, bentBehind)));
    const float4 mirrorPosition = float4(MirroredPoint(inView, normal, upInView), 1.0);
    const float3 mirrorPlace = mul(Rows3(kMirrorRow), mirrorPosition);
    const float3 reflection = Arranged(mirrored.Sample(mirrorSampler, mirrorPlace.xy / mirrorPlace.z + 0.5), 4).xyz;
    const float share = Power(max(mirrorScale * saturate(1.0 - saturate(dot(toEye, normal))), leastMirrored),
                              mirrorSharpness);
    const float highlight = Power(saturate(dot(Normalized(toEye - highlightDirection), normal)), highlightColour.w);
    return float4(colour + (highlight * highlightColour.xyz + reflection) * share, highlight * kHighlightToAlpha);
}

float4 FineWater(PixelInput input) : SV_Target0
{
    const float2 flow = Arranged(flowNormals.Sample(flowSampler_linear, input.texcoord0.xy), 3).xy * flowShares.x +
                        Arranged(flowNormals.Sample(flowSampler_linear, input.texcoord0.zw), 3).xy * flowShares.y;
    const float2 noise = SampleStack(noiseNormals, noiseSampler_linear_volumelinear_t3, input.texcoord3.xyz, 3).xy;
    const float2 sides = lerp(Signed(noise) * noiseStrength * input.texcoord3.w, Signed(flow) * input.texcoord1.w,
                              input.texcoord2.w * kNoiseSmoothness);
    return Tested(Shade(NormalFrom(sides, input.texcoord1.xyz), input.texcoord2.xyz, input.colour0.xyz,
                        scenePointSampler_point_t0, sceneSmoothSampler_linear_t0, 0.0));
}

float4 CoarseWater(PixelInput input) : SV_Target0
{
    const float2 noise =
        SampleStack(coarseNoiseNormals, coarseNoiseSampler_linear_volumelinear, input.texcoord0.xyz, 3).xy;
    const float2 sides = Signed(noise) * input.texcoord1.w;
    float2 size;
    scene.GetDimensions(size.x, size.y);
    return Tested(Shade(NormalFrom(sides, input.texcoord1.xyz), input.texcoord2.xyz, input.colour0.xyz, sceneSampler,
                        sceneSampler, 0.5 / size));
}
