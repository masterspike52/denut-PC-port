#include "effects_pixel.hlsli"

// Drops of water on the camera, which bend the scene and gleam at one side.

static const float3 kGleamSide = float3(-0.57735, -0.57735, 0.57735);

Texture2D<float4> scene : register(t0);
SamplerState sceneSampler_linear : register(s0);
Texture2D<float4> shape : register(t1);
SamplerState shapeSampler_linear : register(s1);

float3 SceneAt(float2 place)
{
    return Arranged(scene.Sample(sceneSampler_linear, place), 0).xyz;
}

float4 ShapeAt(float2 place)
{
    return Arranged(shape.Sample(shapeSampler_linear, place), 1);
}

float4 DropletTrail(PixelInput input) : SV_Target0
{
    const float across = input.texcoord0.z;
    const float3 behind = SceneAt(TextureCoordinates(input.texcoord0.xy) + float2(across * 0.3, 0.0));
    const float cover = ShapeAt(float2(across * 0.5 + 0.5, 0.5)).y;
    const float gleam = Square(saturate(-0.5 * across));
    return Tested(float4(behind * input.colour0.xyz + gleam, input.colour0.w * cover));
}

float4 DropletEnd(PixelInput input) : SV_Target0
{
    const float2 inDrop = input.texcoord0.zw;
    const float4 colour = input.texcoord1;
    const float3 behind = SceneAt(TextureCoordinates(input.texcoord0.xy) + inDrop * 0.5);
    const float cover = ShapeAt(inDrop * 0.5 + 0.5).y;
    const float2 sides = saturate(-0.5 * inDrop);
    return Tested(float4(behind * colour.xyz + dot(sides, sides), colour.w * cover));
}

float4 DropletSplat(PixelInput input) : SV_Target0
{
    const float4 splat = ShapeAt(input.texcoord0.xy);
    const float3 normal = splat.xyz * float3(2.0, -2.0, 2.0) + float3(-1.0, 1.0, -1.0);
    const float gleam = Square(saturate(dot(normal, kGleamSide)));

    // The splat is turned, and so is the way in which it bends the scene.
    const float s = input.texcoord1.x;
    const float co = input.texcoord1.y;
    const float2 turned = float2(normal.x * co + normal.y * s, normal.y * co - normal.x * s);
    const float3 behind = SceneAt(input.texcoord0.zw + 0.5 * turned);
    return Tested(float4(behind * input.colour0.xyz + gleam, splat.w * input.colour0.w));
}
