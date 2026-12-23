#include "pixel.hlsli"

// Shows how well a model's detail suits the screen instead of how it looks.

float Shade(float3 normal)
{
    return saturate(0.5 + saturate(normal.z));
}

// Only its form.
float4 Form(PixelInput input) : SV_Target0
{
    return Tested(Shade(input.texcoord0.xyz));
}

// Triangles that are almost too small to see are red; model_vertex_area.hlsl gives their area.
float4 TriangleArea(PixelInput input) : SV_Target0
{
    const float shade = Shade(input.texcoord1.xyz);
    const bool large = input.texcoord0.x >= 2.17e-06;
    return Tested(float4(large ? shade.xxx : float3(shade * 100.0, 0.0, 0.0), shade));
}

// Blue where a texture has more texels than the screen can show, else white; red with levels that no texture has.
float4 TexelDensity(float level, float3 normal)
{
    level = max(level, 0.0);
    const float shade = Shade(normal);
    const float3 colour = level > 90.0 ? float3(1.0, 0.0, 0.0) : float3(level < 1.0, level < 1.0, 1.0);
    return Tested(float4(colour * shade, shade));
}

Texture2D<float4> images[6] : register(t0);
SamplerState imageSamplers[6] : register(s0);

float Level(uint image, float4 place)
{
    return images[image].CalculateLevelOfDetailUnclamped(imageSamplers[image], place.xy);
}

float4 DensityOf0(PixelInput input) : SV_Target0
{
    return TexelDensity(Level(0, input.texcoord0), input.texcoord1.xyz);
}

float4 DensityOf0Bumped(PixelInput input) : SV_Target0
{
    return TexelDensity(Level(0, input.texcoord5), input.texcoord0.xyz);
}

float4 DensityOf0Twice(PixelInput input) : SV_Target0
{
    return TexelDensity(max(Level(0, input.texcoord2), Level(0, input.texcoord3)), input.texcoord0.xyz);
}

float4 DensityOf01(PixelInput input) : SV_Target0
{
    return TexelDensity(max(Level(0, input.texcoord0), Level(1, input.texcoord0)), input.texcoord1.xyz);
}

float4 DensityOf02(PixelInput input) : SV_Target0
{
    return TexelDensity(max(Level(0, input.texcoord0), Level(2, input.texcoord4)), input.texcoord1.xyz);
}

float4 DensityOf02Bumped(PixelInput input) : SV_Target0
{
    return TexelDensity(max(Level(0, input.texcoord1), Level(2, input.texcoord6)), input.texcoord0.xyz);
}

float4 DensityOf012(PixelInput input) : SV_Target0
{
    const float level = max(Level(0, input.texcoord0), Level(1, input.texcoord4));
    return TexelDensity(max(level, Level(2, input.texcoord0)), input.texcoord1.xyz);
}

float4 DensityOf023(PixelInput input) : SV_Target0
{
    const float level = max(Level(0, input.texcoord0), Level(2, input.texcoord4));
    return TexelDensity(max(level, Level(3, input.texcoord0)), input.texcoord1.xyz);
}

float4 DensityOf0123(PixelInput input) : SV_Target0
{
    const float level = max(Level(0, input.texcoord0), Level(1, input.texcoord4));
    return TexelDensity(max(level, max(Level(2, input.texcoord0), Level(3, input.texcoord0))), input.texcoord1.xyz);
}

float4 DensityOf0124(PixelInput input) : SV_Target0
{
    const float level = max(Level(0, input.texcoord0), Level(1, input.texcoord4));
    return TexelDensity(max(level, max(Level(2, input.texcoord0), Level(4, input.texcoord0))), input.texcoord1.xyz);
}

float LevelOf02345(PixelInput input, float4 placeOf34)
{
    const float level = max(Level(0, input.texcoord0), Level(2, input.texcoord4));
    const float others = max(Level(3, placeOf34), Level(4, placeOf34));
    return max(max(level, others), Level(5, input.texcoord0));
}

float4 DensityOf02345(PixelInput input) : SV_Target0
{
    return TexelDensity(LevelOf02345(input, input.texcoord0), input.texcoord1.xyz);
}

float4 DensityOf02345Apart(PixelInput input) : SV_Target0
{
    return TexelDensity(LevelOf02345(input, input.texcoord9), input.texcoord1.xyz);
}
