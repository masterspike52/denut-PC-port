#include "model_constants.hlsli"

// Small models that are drawn in large numbers, with little light, and the shadows of others.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

static float3 shadePlace = c[70].xyz; // the middle of what keeps the sun from them, and how large it is
static float shadeSize = c[70].w;     // one over its radius squared
static float4 shadeTurn = c[71];      // from the world's x and z to its own
static float3 leastLight = c[49].xyz;

// 0 inside the shade, and all of the sun from a little outside it on.
float Sunlit(float3 position)
{
    const float3 offset = shadePlace - position;
    const float3 own = float3(dot(offset.xz, shadeTurn.xy), offset.y, dot(offset.xz, shadeTurn.zw));
    return saturate(dot(own, own) * shadeSize - 1.0);
}

float4 Lit(float2 place, float3 position, float facing, float4 colour)
{
    const float3 light = abs(facing * Sunlit(position)) * sunColour + leastLight;
    return Tested(Arranged(image.Sample(imageSampler, place), 0) * float4(light * colour.xyz, 1.0));
}

float4 Flat(PixelInput input) : SV_Target0
{
    return Lit(input.texcoord0.xy, input.texcoord1.xyz, sunDirection.y, input.colour0);
}

float4 WithNormal(PixelInput input) : SV_Target0
{
    return Lit(input.texcoord0.xy, input.texcoord2.xyz, dot(sunDirection, input.texcoord1.xyz), input.colour0);
}

// A shadow that disappears with the distance: where it ends, and how quickly.
float4 Shadow(PixelInput input) : SV_Target0
{
    const float strength = c[0].w;
    const float2 end = c[48].xy;
    const float dark = 1.0 - Arranged(image.Sample(imageSampler, input.texcoord0.xy), 0).y;
    const float near = saturate((end.x - distance(input.texcoord1.xyz, eye)) * end.y);
    return Tested(float4(0.0, 0.0, 0.0, dark * strength * near));
}
