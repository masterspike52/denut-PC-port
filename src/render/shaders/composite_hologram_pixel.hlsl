#include "composite.hlsli"

// HologramEffect: a picture that hangs over a thing, and the ray that throws it.

Texture2D<float4> picture : register(t0);
Texture2D<float4> scanLines : register(t1);
Texture2D<float4> edgeMask : register(t2);
SamplerState pictureSampler : register(s0);
SamplerState scanLinesSampler : register(s1);
SamplerState edgeMaskSampler : register(s2);

static float3 darkColour = c[0].xyz;
static float3 addedColour = c[1].xyz; // where it's bright
static float2 rayOffsets = c[2].xy;   // the flicker's, of two reads
static float4 rayEnds = c[3];         // a scale and an offset along the ray for each end
static float pictureOpacity = c[4].x;
static float rayOpacity = c[4].y;

float4 Hologram(PixelInput input) : SV_Target0
{
    static const float kOwnColours = 0.3;
    const float4 shown = Arranged(picture.Sample(pictureSampler, input.texcoord0.xy), 0);
    const float lit = Arranged(scanLines.Sample(scanLinesSampler, input.texcoord1.xy), 1).x;
    const float mask = Arranged(edgeMask.Sample(edgeMaskSampler, input.texcoord0.xy), 2).x;
    const float3 tinted = dot(shown.xyz, kLuminance) * addedColour + darkColour;
    return Tested(float4(lerp(tinted, shown.xyz, kOwnColours), pictureOpacity * shown.w * mask * lit));
}

// The ray is a triangle from its point, where y is 0, so x / y goes the same way across all of it.
float4 HologramRays(PixelInput input) : SV_Target0
{
    const float along = input.texcoord0.y;
    const float across = input.texcoord0.x / along;
    const float first = Arranged(picture.Sample(pictureSampler, float2(across + rayOffsets.x, along)), 0).x;
    const float second = Arranged(picture.Sample(pictureSampler, float2(across + rayOffsets.y, along)), 0).x;
    const float bright = (first + second) * 0.5;
    const float2 fades = saturate(along * rayEnds.xz + rayEnds.yw);
    return Tested(float4(bright * addedColour + darkColour, min(fades.x, fades.y) * bright * rayOpacity));
}
