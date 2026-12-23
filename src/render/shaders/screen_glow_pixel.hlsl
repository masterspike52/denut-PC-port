#include "screen_pixel.hlsli"

// Glows and outlines that swell every second, around what's marked with the stencil's highest bit.

Texture2D<float4> image : register(t0);
Texture2D<float4> stencils : register(t1);
SamplerState imageSampler_point : register(s0);
SamplerState imageSampler_linear : register(s0);
SamplerState stencilSampler_point : register(s1);
SamplerState markSampler : register(s0); // for Outline, whose image is the stencil

bool IsMarked(float stencil)
{
    return stencil > 0.5;
}

// The scene where it's marked, in the glow's colour.
float4 GlowBuffer(PixelInput input) : SV_Target0
{
    const float3 glowColour = c[192].xyz;
    const float stencil = Arranged(stencils.Sample(stencilSampler_point, input.texcoord0.xy), 1).z;
    const float3 colour = Arranged(image.Sample(imageSampler_point, input.texcoord0.xy), 0).xyz;
    return Tested(float4(IsMarked(stencil) ? colour * glowColour : 0.0, 1.0));
}

float3 GlowAt(float2 coordinates, int2 away)
{
    return Arranged(image.Sample(imageSampler_linear, coordinates, away), 0).xyz;
}

float4 GlowBufferBlur(PixelInput input) : SV_Target0
{
    // Rings of four, each farther out.
    static const uint kPlaces = 16;
    static const int2 places[kPlaces] = {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}, {-2, 0}, {2, 0}, {0, -2}, {0, 2},
                                         {-3, -3}, {3, -3}, {-3, 3}, {3, 3}, {-4, 0}, {4, 0}, {0, -4}, {0, 4}};
    static const float weights[kPlaces / 4] = {0.05, 0.05, 0.0375, 0.05};

    float3 sum = GlowAt(input.texcoord0.xy, int2(0, 0)) * 0.25;
    [unroll]
    for (uint i = 0; i < kPlaces; ++i)
        sum += GlowAt(input.texcoord0.xy, places[i]) * weights[i / 4];
    return Tested(float4(sum, 1.0));
}

float4 GlowBlend(PixelInput input) : SV_Target0
{
    const float time = c[192].x;
    const float2 coordinates = input.texcoord0.xy;
    const float3 glow = GlowAt(coordinates, int2(0, 0)) * 0.5 + GlowAt(coordinates, int2(1, 0)) * 0.2 +
                        GlowAt(coordinates, int2(0, 1)) * 0.2 + GlowAt(coordinates, int2(1, 1)) * 0.1;
    return Tested(float4(glow * Pulse(time), 1.0));
}

// Everywhere but inside, where all four pixels around are marked.
float4 Outline(PixelInput input) : SV_Target0
{
    static const float2 places[4] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}};
    const float4 colour = c[192];
    const float time = c[193].x;

    float2 size;
    image.GetDimensions(size.x, size.y);
    bool isInside = true;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const float2 coordinates = (input.position.xy + 0.5 + places[i]) / size;
        isInside = isInside && IsMarked(Arranged(image.Sample(markSampler, coordinates), 0).z);
    }
    return Tested(isInside ? 0.0 : float4(colour.xyz, colour.w * Pulse(time)));
}
