#include "effects_pixel.hlsli"

// The surface of a portal, and the picture of its waves' heights. No C++ that draws with these is known.

static float opacity = c[192].y;
static float bendStrength = c[192].z;
static float solidUntil = c[192].w; // the squared distance from the centre at which it starts to fade
static float glowPhase = c[193].y;
static float glowStrength = c[193].z;

static float shimmerPhase = c[192].x; // in the shimmer's own pass
static float noiseStrength = c[193].x;

Texture2D<float4> waves : register(t0);
SamplerState wavesSampler_linear : register(s0);
SamplerState wavesSampler_point : register(s0);
Texture2D<float4> destination : register(t1);
SamplerState destinationSampler_linear : register(s1);
Texture2D<float4> glow : register(t2);
SamplerState glowSampler_linear : register(s2);
Texture2D<float4> noise : register(t1);
SamplerState noiseSampler_linear : register(s1);

float4 Portal(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float2 fromCentre = input.texcoord0.zw;

    const float height = Arranged(waves.Sample(wavesSampler_linear, place), 0).x;
    const float right = Arranged(waves.Sample(wavesSampler_linear, place, int2(1, 0)), 0).x;
    const float below = Arranged(waves.Sample(wavesSampler_linear, place, int2(0, 1)), 0).x;
    const float2 bent = place + float2(height - right, height - below) * bendStrength;

    const float3 picture = Arranged(destination.Sample(destinationSampler_linear, bent), 1).xyz;
    const float3 shine = Arranged(glow.Sample(glowSampler_linear, bent), 2).xyz;
    const float fade = saturate((1.0 - dot(fromCentre, fromCentre)) / (1.0 - solidUntil));
    return Tested(float4(picture + shine * Wave(glowPhase) * glowStrength, opacity * fade));
}

// Of the waves' last picture: x is the height, and y the phase that each pixel is in.
float4 WaveTexel(float2 place, float2 away)
{
    return Arranged(waves.Sample(wavesSampler_point, place + (away + 0.5) / SizeOf(waves)), 0);
}

float4 PortalShimmerBuffer(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord0.xy;
    const float2 last = WaveTexel(place, float2(0.0, 0.0)).xy;
    const float right = WaveTexel(place, float2(1.0, 0.0)).x;
    const float below = WaveTexel(place, float2(0.0, 1.0)).x;
    const float random = Arranged(noise.Sample(noiseSampler_linear, place), 1).z;

    const float phase = frac(shimmerPhase + last.y + noiseStrength * random);
    const float height = Wave(phase) + 0.25 * shimmerPhase * (right + below - 2.0 * last.x);
    return Tested(float4(height * 0.5 + 0.5, phase, 0.0, 0.0));
}
