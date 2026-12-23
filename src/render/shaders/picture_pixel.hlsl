#include "pixel.hlsli"

// Movies, whose pictures come as brightness and two colour differences, and the sprites of Klungo's game.

Texture2D<float4> brightness : register(t0);
Texture2D<float4> blueDifference : register(t1);
Texture2D<float4> redDifference : register(t2);
SamplerState brightnessSampler : register(s0);
SamplerState blueSampler : register(s1);
SamplerState redSampler : register(s2);

// What the red difference adds to red, the two to green, and the blue one to blue.
static const float4 kBt601 = float4(1.59602737, -0.813390613, -0.393316418, 2.01623821);
static const float4 kBt709 = float4(1.79265237, -0.533003926, -0.213238284, 2.11241794);

float4 MovieColour(float2 place, float4 shares)
{
    const float y = (brightness.Sample(brightnessSampler, place).x - 0.0625) * 1.16438282;
    const float blue = blueDifference.Sample(blueSampler, place).x - 0.5;
    const float red = redDifference.Sample(redSampler, place).x - 0.5;
    return float4(y + shares.x * red, y + shares.y * red + shares.z * blue, y + shares.w * blue, 1.0);
}

float4 Movie601(PixelInput input) : SV_Target0
{
    return Tested(saturate(MovieColour(input.texcoord0.xy, kBt601)));
}

float4 Movie709(PixelInput input) : SV_Target0
{
    return Tested(saturate(MovieColour(input.texcoord0.xy, kBt709)));
}

// The menus' movies, with a colour of their own.
float4 MenuMovie601(PixelInput input) : SV_Target0
{
    return Tested(MovieColour(input.texcoord0.xy, kBt601) * c[0]);
}

float4 MenuMovie709(PixelInput input) : SV_Target0
{
    return Tested(MovieColour(input.texcoord0.xy, kBt709) * c[0]);
}

Texture2D<float4> sprite : register(t0);
SamplerState spriteSampler : register(s0);

float4 KlungoSprite(PixelInput input) : SV_Target0
{
    return Tested(Arranged(sprite.Sample(spriteSampler, input.texcoord0.xy), 0) * c[0]);
}
