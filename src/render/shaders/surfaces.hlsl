#include "stencil.hlsli"

// What surfaces.cpp does with whole targets: fills, copies and the window's picture. render::PassConstants is b0.
cbuffer PassConstants : register(b0)
{
    float4 colour; // Show has the picture's left, its top, and one over its width and height here
    int4 offset;   // from the target's pixels to the source's; z is set for floating point depth
    float fullDepth;
    int dotSize; // the rest is for the text that Show puts over the picture: the size of its dots in pixels
    int lines;   // 0 for no text
    int columns;
    uint4 text[8]; // 4 lines of 16 letters, two to a number with the first in the lower half
};

Texture2D<float4> source : register(t0);
Texture2DMS<float4> sampledSource : register(t0);
Texture2D<uint2> stencilSource : register(t1);
Texture2DMS<uint2> sampledStencilSource : register(t1);
Texture2D<float4> ramp : register(t1);
SamplerState stretch : register(s0);

// A triangle over the whole viewport.
float4 FullVertex(uint number : SV_VertexID) : SV_Position
{
    return float4(number == 1 ? 3.0 : -1.0, number == 2 ? -3.0 : 1.0, fullDepth, 1.0);
}

float4 Fill() : SV_Target0
{
    return colour;
}

float4 Copy(float4 position : SV_Position) : SV_Target0
{
    return source.Load(int3(int2(position.xy) + offset.xy, 0));
}

float4 Average(float4 position : SV_Position) : SV_Target0
{
    uint width, height, samples;
    sampledSource.GetDimensions(width, height, samples);
    float4 sum = 0.0;
    for (uint i = 0; i < samples; ++i)
        sum += sampledSource.Load(int2(position.xy) + offset.xy, i);
    return sum / float(samples);
}

float4 FirstSample(float4 position : SV_Position) : SV_Target0
{
    return sampledSource.Load(int2(position.xy) + offset.xy, 0);
}

// The Xbox's 32-bit depth words, seen as A8R8G8B8: 24 bits of depth from alpha down and the stencil in blue. The
// floating point kind has 4 bits of exponent and 20 of mantissa.
float4 Packed(float depth, uint stencil)
{
    depth = saturate(depth);
    uint bits = uint(depth * 16777215.0 + 0.5);
    if (offset.z != 0)
        bits = depth >= 0.00006103515625 ? (asuint(depth) >> 3) - (112u << 20) : uint(depth * 17179869184.0 + 0.5);
    return float4(uint4(bits >> 8, bits, stencil, bits >> 16) & 0xFF) / 255.0;
}

float4 PackDepth(float4 position : SV_Position) : SV_Target0
{
    const int3 place = int3(int2(position.xy) + offset.xy, 0);
    return Packed(source.Load(place).x, stencilSource.Load(place).STENCIL);
}

float4 PackFirstDepth(float4 position : SV_Position) : SV_Target0
{
    const int2 place = int2(position.xy) + offset.xy;
    return Packed(sampledSource.Load(place, 0).x, sampledStencilSource.Load(place, 0).STENCIL);
}

// Puts the text in the picture's top left corner, on a darker box. A letter has 3 dots across and 5 down, from the top
// left in the highest of 15 bits, and its place 4 across and 7 down.
float3 WithText(float3 shown, uint2 pixel)
{
    const int2 spot = int2(pixel / uint(max(dotSize, 1))) - 3;
    float3 result = shown;
    if (lines > 0 && all(spot >= -1) && spot.x < columns * 4 && spot.y < lines * 7 - 1)
    {
        const uint2 inside = uint2(max(spot, 0));
        const uint2 letter = inside / uint2(4, 7);
        const uint2 at = inside - letter * uint2(4, 7);
        const uint number = min(letter.y * 16 + letter.x, 63u);
        const uint dots = text[number >> 3][(number >> 1) & 3] >> ((number & 1) * 16);
        const bool isLit = all(spot >= 0) && at.x < 3 && at.y < 5 && ((dots >> (14 - min(at.y * 3 + at.x, 14u))) & 1) != 0;
        result = isLit ? float3(1.0, 0.9, 0.2) : shown * 0.3;
    }
    return result;
}

float4 Show(float4 position : SV_Position) : SV_Target0
{
    const float2 place = position.xy - colour.xy;
    const float3 shown = source.SampleLevel(stretch, place * colour.zw, 0.0).xyz;
    const uint3 entries = uint3(saturate(shown) * 255.0 + 0.5);
    const float3 corrected = float3(ramp.Load(int3(entries.x, 0, 0)).x, ramp.Load(int3(entries.y, 0, 0)).y,
                                    ramp.Load(int3(entries.z, 0, 0)).z);
    return float4(WithText(corrected, uint2(place)), 1.0);
}
