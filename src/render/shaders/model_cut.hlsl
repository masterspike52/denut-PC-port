#include "model_constants.hlsli"

// Which pixels of a model with holes are there, for the depths that rays start from. Any model is drawn with it, with
// only what render::WorkOutRaySurface leaves of its material.
static const uint kReads = 10;
static const uint kNone = 0xFF;
static const uint kIsPainted = 0x10000;

Texture2D<float4> flatTextures[kReads] : register(t0);
SamplerState materialSamplers[kReads] : register(s0);

// The opacity's render::RayPart.
cbuffer Cut : register(b2)
{
    float3 scale;
    uint read;
    float3 number;
    uint place;
    float4 unused[2];
};

void main(PixelInput input)
{
    const float4 inputs[10] = {input.texcoord0, input.texcoord1, input.texcoord2, input.texcoord3, input.texcoord4,
                               input.texcoord5, input.texcoord6, input.texcoord7, input.texcoord8, input.texcoord9};
    const uint slot = read & 0xFF;
    const uint which = place >> 8 & 0xFF;
    float4 from = inputs[9];
    [unroll]
    for (uint k = 0; k < 9; ++k)
        from = which == k ? inputs[k] : from;
    const float2 at = float2(from[place >> 16 & 3], from[place >> 18 & 3]);
    const float2 across = ddx(at);
    const float2 down = ddy(at);
    float opacity = number.x;
    [unroll]
    for (uint i = 0; i < kReads; ++i)
    {
        [branch]
        if (slot == i)
            opacity += scale.x * flatTextures[i].SampleGrad(materialSamplers[i], at, across, down)[read >> 8 & 3];
    }
    if (read & kIsPainted)
        opacity *= input.colour0[read >> 17 & 3];
    Tested(opacity);
}
