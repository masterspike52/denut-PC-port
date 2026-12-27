#include "pixel.hlsli"

// Particles that are drawn as points and move what's behind them, as hot air does.

Texture2D<float4> distortion : register(t0); // x and y are how far, w is the alpha
Texture2D<float4> scene : register(t1);
Texture2D<float4> highlight : register(t2);
SamplerState distortionSampler : register(s0);
SamplerState sceneSampler : register(s1);
SamplerState highlightSampler : register(s2);

static const float kLargestPoint = 128.0; // on a picture of 720 lines

static float2 reach = c[4].xy;
static float pixelsPerUnit = c[4].z; // the picture's lines / 720
static float3 colour = c[5].xyz;
static float3 highlightColour = c[6].xyz;

float4 Distorted(PixelInput input, float2 place)
{
    const float4 distorted = Arranged(distortion.Sample(distortionSampler, place), 0);
    const float2 middle = float2(input.texcoord1.x, -input.texcoord1.y) * 0.5 + 0.5;
    const float size = min(input.texcoord1.z, kLargestPoint * pixelsPerUnit);
    float2 sceneSize;
    scene.GetDimensions(sceneSize.x, sceneSize.y);
    const float2 where = middle + (place - 0.5) * size / sceneSize;
    const float4 behind = Arranged(scene.Sample(sceneSampler, where + (distorted.xy * 2.0 - 1.0) * reach), 1);
    return float4(behind.xyz * colour, input.texcoord0.w * distorted.w);
}

float4 Perturbation(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return Tested(Distorted(input, place));
}

float4 PerturbationHighlight(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    float4 result = Distorted(input, place);
    result.xyz += Arranged(highlight.Sample(highlightSampler, place), 2).xyz * highlightColour;
    return Tested(result);
}
