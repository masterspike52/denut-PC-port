#include "screen_pixel.hlsli"

// Small effects of a step or two.

Texture2D<float4> image : register(t0);
Texture2D<float4> frame : register(t1);
SamplerState imageSampler : register(s0);
SamplerState imageSampler_point : register(s0);
SamplerState imageSampler_linear : register(s0);
SamplerState frameSampler_point : register(s1);

float4 TextureOnly(PixelInput input) : SV_Target0
{
    return Tested(float4(Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0).xyz, 1.0));
}

struct DepthOutput
{
    float4 colour : SV_Target0;
    float depth : SV_Depth;
};

DepthOutput DepthCopy(PixelInput input)
{
    DepthOutput output;
    output.colour = Tested(0.0);
    output.depth = TexelAt(image, imageSampler_point, 0, input.texcoord0.xy).x;
    return output;
}

// The last frame over this one, more of it towards the screen's edges.
float4 MotionBlur(PixelInput input) : SV_Target0
{
    const float amount = c[192].x;
    const float4 viewport = c[193]; // its size and its place, as parts of the screen

    const float2 coordinates = input.texcoord0.xy;
    const float3 now = TexelAt(frame, frameSampler_point, 1, coordinates).xyz;
    const float3 last = TexelAt(image, imageSampler_point, 0, coordinates * viewport.xy + viewport.zw).xyz;
    const float2 fromMiddle = coordinates * 2.0 - 1.0;
    return Tested(float4(lerp(now, last, dot(fromMiddle, fromMiddle) * 0.5 * amount), 1.0));
}

// Black while the camera is in smoke.
float4 SmokeSphere() : SV_Target0
{
    const float density = c[192].x;
    return Tested(float4(0.0, 0.0, 0.0, density));
}

// The texture of FxCAO's quads, which darken what they lie on.
float4 CAO(PixelInput input) : SV_Target0
{
    return Tested(Arranged(image.Sample(imageSampler_linear, input.texcoord0.xy), 0).yyyy);
}
