#include "composite.hlsli"

// A sprite that fades out where the scene is close behind it, so that it doesn't cut into it.

Texture2D<float4> image : register(t0);
Texture2D<float4> sceneDepth : register(t4);
SamplerState imageSampler_linear_miplinear : register(s0);
SamplerState sceneDepthSampler_point : register(s4);

float4 SoftSprite(PixelInput input) : SV_Target0
{
    static const float kFadeRate = 1428.57; // over a depth of 0.0007
    const float opacity = input.texcoord0.z;
    const float depth = 1.0 / input.texcoord0.w;
    const float4 colour = Arranged(image.Sample(imageSampler_linear_miplinear, input.texcoord0.xy), 0);
    const float2 depthPlace = input.position.xy / SizeOf(sceneDepth);
    const float behind = 1.0 - Arranged(sceneDepth.Sample(sceneDepthSampler_point, depthPlace), 4).x;
    return Tested(float4(colour.xyz, colour.w * saturate(opacity + (depth - behind) * kFadeRate)));
}
