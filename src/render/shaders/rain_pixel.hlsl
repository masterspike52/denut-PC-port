#include "effects_pixel.hlsli"

// The rain is white, and its texture says how much of it there is.

Texture2D<float4> rain : register(t0);
SamplerState rainSampler_linear : register(s0);

float RainAt(float2 place)
{
    return Arranged(rain.Sample(rainSampler_linear, place), 0).y;
}

float4 RainBillboard(PixelInput input) : SV_Target0
{
    const float strength = saturate(input.texcoord0.z);
    return Tested(float4(1.0, 1.0, 1.0, RainAt(input.texcoord0.xy) * 0.5 * strength));
}

float4 RainCompositeBillboard(PixelInput input) : SV_Target0
{
    const float strength = saturate(input.texcoord1.x);
    const float layers = RainAt(input.texcoord0.xy) + RainAt(input.texcoord0.zw);
    return Tested(float4(1.0, 1.0, 1.0, layers * 0.5 * strength));
}
