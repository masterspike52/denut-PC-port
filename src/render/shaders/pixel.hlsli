#ifndef DENUT_PIXEL_HLSLI
#define DENUT_PIXEL_HLSLI

// What every pixel shader of the game gets. The numbers of the constants are the game's registers.
cbuffer FloatConstants : register(b0)
{
    float4 c[256];
};

// render::PixelDrawConstants
cbuffer DrawConstants : register(b1)
{
    uint4 boolConstants[2];
    uint4 textureComponents[8]; // by the fetch constant, or model.hlsl's reads: what a texture's components are
    float alphaReference;
    uint alphaTest; // a D3DCMPFUNC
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

#endif
