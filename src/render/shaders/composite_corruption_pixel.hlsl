#include "pixel.hlsli"

// ScreenCorruptionEffect: the frame with its colours mixed up, in all of it and in blocks.

Texture2D<float4> frame : register(t0);
SamplerState frameSampler : register(s0);

static float4 tint = c[0];

float4 CorruptFullscreen(PixelInput input) : SV_Target0
{
    return Tested(Arranged(frame.Sample(frameSampler, input.texcoord0.xy), 0).yzxw * tint);
}

// A block whose colour has any alpha is a negative too.
float4 CorruptBlock(PixelInput input) : SV_Target0
{
    const float4 seen = Arranged(frame.Sample(frameSampler, input.texcoord0.xy), 0);
    const float3 colour = input.colour0.xyz * 1.5;
    const float3 mixed = input.colour0.w > 0.0 ? 1.1 - seen.yxz * colour : seen.zxy * colour;
    return Tested(float4(mixed, seen.w));
}
