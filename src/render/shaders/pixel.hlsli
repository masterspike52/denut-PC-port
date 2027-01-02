#ifndef DENUT_PIXEL_HLSLI
#define DENUT_PIXEL_HLSLI

#include "natural_light.hlsli"

// What every pixel shader of the game gets. The numbers of the constants are the game's registers.
cbuffer FloatConstants : register(b0)
{
    float4 c[256];
};

// render::PixelDrawConstants
cbuffer DrawConstants : register(b1)
{
    uint4 boolConstants[2];
    uint4 stacks[8]; // by the fetch constant, or model.hlsl's reads: how a stack of pictures is read
    float alphaReference;
    uint alphaTest; // a D3DCMPFUNC
    uint shadowSoftness; // a render::ShadowSoftness
    uint smoothsCutOuts; // only with an alpha test that values above the reference pass
    uint4 rayLight; // what FindRays in model_lighting.hlsli reads, or zeros
    NaturalLight natural;
    float glowing; // what Shining in model.hlsl takes, or 0
    float3 unusedConstants;
};

struct PixelInput
{
    float4 texcoord0 : TEXCOORD0;
    float4 texcoord1 : TEXCOORD1;
    float4 texcoord2 : TEXCOORD2;
    float4 texcoord3 : TEXCOORD3;
    float4 texcoord4 : TEXCOORD4;
    float4 texcoord5 : TEXCOORD5;
    float4 texcoord6 : TEXCOORD6;
    float4 texcoord7 : TEXCOORD7;
    float4 texcoord8 : TEXCOORD8;
    float4 texcoord9 : TEXCOORD9;
    float4 colour0 : COLOR0;
    float4 colour1 : COLOR1;
    float4 normal0 : NORMAL0;
    float4 normal1 : NORMAL1;
    float4 normal2 : NORMAL2;
    float4 tangent0 : TANGENT0;
    float4 binormal0 : BINORMAL0;
    float4 position : SV_Position;
};

// Bool constants 128 and up, the pixel shaders'.
bool Switch(uint number)
{
    return (boolConstants[1][(number - 128) / 32] >> (number % 32) & 1) != 0;
}

#include "components.hlsli"

// The alpha test, which Direct3D 11 and 12 leave to the shader. It's in its own variant, as it keeps depth tests late.
float4 Tested(float4 colour)
{
#ifdef ALPHA_TEST
    const float a = colour.w;
    const bool passes = (alphaTest & 1 && a < alphaReference) || (alphaTest & 2 && a == alphaReference) ||
                        (alphaTest & 4 && a > alphaReference);
    if (!passes)
        discard;
#endif
    return colour;
}

#ifdef ALPHA_TEST
#ifdef __spirv__
[[vk::constant_id(0)]] const uint kTargetSamples = 1; // from the pipeline, as Vulkan's shaders can't ask
#else
#define kTargetSamples GetRenderTargetSampleCount()
#endif

// The same, or with smoothsCutOuts a pixel at the edge keeps as many samples as the part of it that passes.
float4 TestedSmoothly(float4 colour, out uint coverage)
{
    coverage = 0xFFFFFFFF;
    const float change = max(fwidth(colour.w), 1e-4);
    [branch]
    if (smoothsCutOuts)
    {
        const float share = saturate((colour.w - alphaReference) / change + 0.5);
        const uint count = uint(share * float(kTargetSamples) + 0.5);
        if (count == 0)
            discard;
        coverage = (1u << count) - 1;
    }
    else
    {
        Tested(colour);
    }
    return colour;
}
#endif

#endif
