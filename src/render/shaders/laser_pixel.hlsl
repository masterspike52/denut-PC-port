#include "effects_pixel.hlsli"

// A laser's beam, its muzzle flash and pulses, and the red light that it throws on the scene around it.

static float4 projectionTerms = c[192];
static float2 viewScales = c[193].xy;
static float pulsePhase = c[193].z;
static const uint kWorldRow = 194; // from the view
static float3 beamAxis = c[197].xyz;
static float pulseAlpha = c[197].x;
static float3 beamStart = c[198].xyz;

Texture2D<float4> depth : register(t0);
SamplerState depthSampler_point : register(s0);
Texture2D<float4> beam : register(t0);
SamplerState beamSampler_linear : register(s0);
Texture2D<float4> muzzle : register(t1);
SamplerState muzzleSampler_linear : register(s1);

// From what the depth buffer shows at the pixel to the beam's start.
float3 ToBeamStart(PixelInput input)
{
    const float4 clip = input.texcoord1;
    const float seen = TexelAt(depth, depthSampler_point, 0, input.texcoord0.xy / clip.w).x;
    const float3 inView = PlaceInView(clip.xy / clip.w, seen, projectionTerms, viewScales);
    return beamStart - mul(Rows3(kWorldRow), float4(inView, 1.0));
}

float4 GlowAt(float squaredDistance)
{
    const float swell = 0.5 + 0.5 * Wave(pulsePhase);
    return float4(saturate(0.7 - squaredDistance / 16.0 / swell), 0.0, 0.0, 0.0);
}

float4 LaserGlow(PixelInput input) : SV_Target0
{
    const float3 toStart = ToBeamStart(input);
    if (dot(toStart, beamAxis) > 0.0) // behind the start
        discard;

    const float3 fromAxis = cross(beamAxis, toStart);
    return Tested(GlowAt(dot(fromAxis, fromAxis)));
}

float4 LaserGlowCap(PixelInput input) : SV_Target0
{
    const float3 toStart = ToBeamStart(input);
    return Tested(GlowAt(dot(toStart, toStart)));
}

float4 LaserBeam(PixelInput input) : SV_Target0
{
    return Tested(Arranged(beam.Sample(beamSampler_linear, input.texcoord0.xy), 0));
}

float4 LaserBeamMuzzle(PixelInput input) : SV_Target0
{
    return Tested(Arranged(muzzle.Sample(muzzleSampler_linear, input.texcoord0.xy), 1));
}

float4 LaserPulse(PixelInput input) : SV_Target0
{
    const float4 colour = Arranged(beam.Sample(beamSampler_linear, input.texcoord0.xy), 0);
    return Tested(float4(colour.xyz, colour.w * pulseAlpha));
}
