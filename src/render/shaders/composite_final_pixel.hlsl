#include "composite.hlsli"

// ToneMapping_ApplyExposure: the finished frame drawn over itself.

Texture2D<float4> frame : register(t0);
SamplerState frameSampler_point : register(s0);

static float exposure = c[0].x;
static float glowsFrom = c[0].y; // the brightness from which the alpha gets some for the bloom
static float glowAmount = c[0].z;
static const uint kToneCurve = 1; // the constants with its ten points in x, from black to white
static const float kToneSteps = 9.0;
static const float kGreatest = 3.402823e+38;

static const bool kAdaptsExposure = Switch(128);
static const bool kMarksGlow = Switch(129);
static const bool kUsesToneCurve = Switch(130);

float3 ToneMapped(float3 colour)
{
    const float brightness = saturate(dot(colour, kLuminance));
    const float at = brightness * kToneSteps;
    const uint step = uint(at);
    const float wanted = lerp(c[kToneCurve + step].x, c[kToneCurve + step + 1].x, frac(at));
    return colour * min(1.0 / brightness, kGreatest) * wanted;
}

float4 HdrAndBloomFinalRender(PixelInput input) : SV_Target0
{
    float4 colour = Arranged(frame.Sample(frameSampler_point, input.texcoord0.xy), 0);
    if (kAdaptsExposure)
        colour.xyz *= exposure / (1.5 - colour.xyz);
    if (kUsesToneCurve)
        colour.xyz = ToneMapped(colour.xyz);
    if (kMarksGlow)
        colour.w += glowAmount * saturate(dot(colour.xyz, kLuminance) - glowsFrom);
    return Tested(saturate(colour));
}
