#include "pixel.hlsli"

// Textures and colours without lighting.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

static float4 colour = c[0];

float4 ImageAt(float2 coordinates)
{
    return Arranged(image.Sample(imageSampler, coordinates), 0);
}

// ---- Without a texture.

float4 VertexColour(PixelInput input) : SV_Target0
{
    return Tested(saturate(input.colour0));
}

float4 SolidConstant(PixelInput input) : SV_Target0
{
    return Tested(saturate(colour));
}

float4 SolidWhite(PixelInput input) : SV_Target0
{
    return Tested(1.0);
}

float4 SolidBlack(PixelInput input) : SV_Target0
{
    return Tested(float4(0.0, 0.0, 0.0, 1.0));
}

// ---- With one.

// The game's texture3d, which reads a flat texture all the same.
float4 TextureOnly(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy));
}

float4 TextureTimesColour(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy) * input.colour0);
}

float4 TextureTimesConstant(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy) * colour);
}

float4 TextureTimesColourAndConstant(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy) * input.colour0 * colour);
}

float4 PointSprite(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return Tested(ImageAt(place) * input.colour0);
}

// The game's textureconstantalpha, for the picture that a movie fades into. That one was for a volume, but got a flat one.
float4 TextureWithConstantAlpha(PixelInput input) : SV_Target0
{
    return Tested(saturate(float4(ImageAt(input.texcoord0.xy).xyz * colour.xyz, colour.w)));
}

// ---- With one that only says how much there is of a colour.

float4 ColourWithRedAsAlpha(PixelInput input) : SV_Target0
{
    return Tested(float4(input.colour0.xyz, input.colour0.w * ImageAt(input.texcoord0.xy).x));
}

float4 ConstantWithTextureAlpha(PixelInput input) : SV_Target0
{
    return Tested(float4(colour.xyz, colour.w * ImageAt(input.texcoord0.xy).w));
}

// The walls round a region, where the same texture scrolls over itself.
float4 LightRingTexture(PixelInput input) : SV_Target0
{
    const float much = ImageAt(input.texcoord0.xy).x + ImageAt(input.texcoord1.xy).x;
    return Tested(float4(colour.xyz, colour.w * much));
}

float4 LightRingTop(PixelInput input) : SV_Target0
{
    const float brightness = lerp(0.6, 1.0, ImageAt(input.texcoord0.xy).x);
    return Tested(float4(colour.xyz * brightness, 1.0));
}
