#include "screen_pixel.hlsli"

// What's drawn over a vehicle's blocks, which are marked in the stencil: ghosts and chameleons.

static const float kBlockBit = 4.0;

Texture2D<float4> scene : register(t0);

// ---- Ghosts: tinted red by how bright they are, with a white outline.

Texture2D<float4> ghostStencils : register(t1);
SamplerState sceneSampler_point : register(s0);
SamplerState ghostStencilSampler_point : register(s1);

bool IsGhost(float2 coordinates, float2 away = 0.0)
{
    return HasBit(TexelAt(ghostStencils, ghostStencilSampler_point, 1, coordinates, away).z, kBlockBit);
}

float4 GhostBlocks(PixelInput input) : SV_Target0
{
    // The first four count whole, the others a quarter.
    static const uint kPlaces = 12;
    static const float2 places[kPlaces] = {{0, -2}, {0, 2}, {-2, 0}, {2, 0}, {-3, -2}, {3, -2},
                                           {-3, 2}, {3, 2}, {-2, -3}, {2, -3}, {-2, 3}, {2, 3}};

    const float2 coordinates = input.texcoord0.xy;
    if (!IsGhost(coordinates))
        discard;
    float outline = 0.0;
    [unroll]
    for (uint i = 0; i < kPlaces; ++i)
        outline += IsGhost(coordinates, places[i]) ? 0.0 : i < 4 ? 1.0 : 0.25;
    outline = saturate(outline);

    const float3 colour = TexelAt(scene, sceneSampler_point, 0, coordinates).xyz;
    const float brightness = dot(colour, float3(0.299, 0.587, 0.114));
    const float3 ghost = float3(saturate(outline + brightness), outline, outline);
    return Tested(float4(colour * 0.6 + ghost * 0.4, 0.75));
}

// ---- Chameleons: the scene behind, bent by a texture that goes round. More so the nearer they are.

Texture2D<float4> depths : register(t1);
Texture2D<float4> chameleonStencils : register(t2);
Texture2D<float4> perturbation : register(t3);
SamplerState sceneSampler_linear : register(s0);
SamplerState depthSampler_point : register(s1);
SamplerState chameleonStencilSampler_point : register(s2);
SamplerState perturbationSampler_linear : register(s3);

float4 Chameleon(PixelInput input) : SV_Target0
{
    const float strength = c[192].x;
    const float time = c[192].y;
    const float brighter = c[192].z;
    const float4 viewport = c[193]; // its size and its place, as parts of the screen

    const float2 coordinates = input.texcoord0.xy;
    const float2 onScreen = coordinates * viewport.xy + viewport.zw;
    if (!HasBit(TexelAt(chameleonStencils, chameleonStencilSampler_point, 2, onScreen).z, kBlockBit))
        discard;

    float2 circle;
    sincos(kTwoPi * frac(time), circle.x, circle.y);
    const float2 bend = Arranged(perturbation.Sample(perturbationSampler_linear, coordinates - circle * 0.2), 3).xy;
    const float depth = TexelAt(depths, depthSampler_point, 1, coordinates).x;
    const float2 bent = coordinates + (bend - 0.5) * strength * depth;
    return Tested(float4(TexelAt(scene, sceneSampler_linear, 0, bent).xyz + brighter, 1.0));
}
