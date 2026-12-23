// What surfaces.cpp does with whole targets: fills, copies and the window's picture. render::PassConstants is b0.
cbuffer PassConstants : register(b0)
{
    float4 colour; // Show has the picture's left, its top, and one over its width and height here
    int4 offset;   // from the target's pixels to the source's; z is set for floating point depth
    float fullDepth;
    int frameRate; // for Show, which leaves it out when it's negative
    int dotSize;   // of the frame rate's digits, in pixels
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
    return Packed(source.Load(place).x, stencilSource.Load(place).y);
}

float4 PackFirstDepth(float4 position : SV_Position) : SV_Target0
{
    const int2 place = int2(position.xy) + offset.xy;
    return Packed(sampledSource.Load(place, 0).x, sampledStencilSource.Load(place, 0).y);
}

// The digits, F, P, S and a space, 3 dots wide and 5 high, from the top left in the highest of 15 bits.
static const uint kGlyphs[14] = {0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF,
                                 0x7249, 0x7BEF, 0x7BCF, 0x79A4, 0x7BE4, 0x388E, 0x0000};

// Puts "60 FPS" in the picture's top left corner, on a darker box.
float3 WithFrameRate(float3 shown, uint2 pixel)
{
    const uint rate = uint(max(frameRate, 0));
    const int digits = rate > 999 ? 4 : rate > 99 ? 3 : rate > 9 ? 2 : 1;
    const int2 spot = int2(pixel / uint(max(dotSize, 1))) - 3;
    float3 result = shown;
    if (frameRate >= 0 && spot.x >= -1 && spot.y >= -1 && spot.x < digits * 4 + 16 && spot.y < 6)
    {
        const int column = spot.x & 3;
        const int letter = spot.x >> 2;
        const int after = digits - 1 - letter;
        const uint unit = after == 3 ? 1000 : after == 2 ? 100 : after == 1 ? 10 : 1;
        const uint glyph = letter < digits ? (rate / unit) % 10 : letter == digits ? 13 : uint(9 + letter - digits);
        const uint bits = kGlyphs[min(glyph, 13u)] >> uint(max(14 - spot.y * 3 - column, 0));
        const bool isInside = spot.x >= 0 && spot.y >= 0 && spot.y < 5 && column < 3;
        result = isInside && (bits & 1) != 0 ? float3(1.0, 0.9, 0.2) : shown * 0.3;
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
    return float4(WithFrameRate(corrected, uint2(place)), 1.0);
}
