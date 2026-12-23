#include "screen_pixel.hlsli"

// Ambient occlusion from the depth buffer, the game's fxSSAO: view depths, how hidden each is, then spread and blurred.

Texture2D<float4> image : register(t0); // of depths for the first and the last, or what the step before made
Texture2D<float4> viewDepths : register(t1);
SamplerState imageSampler_point : register(s0);
SamplerState imageSampler_linear : register(s0);
SamplerState viewDepthSampler_point : register(s1);

static float4 projection = c[192];
static const float kFarthest = 35.0; // beyond it nothing is hidden

float ViewDepthAt(float2 coordinates, float2 away = 0.0)
{
    return TexelAt(viewDepths, viewDepthSampler_point, 1, coordinates, away).x;
}

float4 ViewDepths(PixelInput input) : SV_Target0
{
    const float depth = Arranged(image.Sample(imageSampler_point, input.texcoord0.xy, int2(1, 1)), 0).x;
    return Tested(float4(ViewDepth(depth, projection).xxx, 1.0));
}

// What's a little nearer to the eye around a pixel hides it. What's much nearer is something else in front.
float4 Occlusion(PixelInput input) : SV_Target0
{
    static const uint kPlaces = 8;
    static const float2 places[kPlaces] = {{-1, -2}, {2, -1}, {1, 2}, {-2, 1}, {1, -4}, {3, 1}, {-1, 4}, {-3, -1}};

    const float depth = ViewDepthAt(input.texcoord0.xy);
    float hidden = depth * 0.06;
    [unroll]
    for (uint i = 0; i < kPlaces; ++i)
    {
        const float nearer = ViewDepthAt(input.texcoord0.xy, places[i]) - depth;
        hidden += 4.0 * nearer * saturate(1.0 - 3.0 * abs(nearer));
    }
    const float open = abs(depth) > kFarthest ? 1.0 : 1.0 - saturate(hidden * 0.5 + 0.5);
    return Tested(float4(open.xxx, 1.0));
}

// Darkens a pixel by the darkest one around it that's at nearly the same depth.
float4 OcclusionSpread(PixelInput input) : SV_Target0
{
    static const float2 places[4] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}};

    const float2 coordinates = input.texcoord0.xy;
    const float depth = ViewDepthAt(coordinates);
    const float open = TexelAt(image, imageSampler_point, 0, coordinates).x;
    float darkest = 1.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const bool apart = abs(ViewDepthAt(coordinates, places[i]) - depth) > 0.3;
        const float other = saturate(TexelAt(image, imageSampler_point, 0, coordinates, places[i]).x + apart);
        darkest = min(darkest, other);
    }
    const float spread = abs(depth) > kFarthest ? open : open * (1.0 + darkest - open);
    return Tested(float4(spread.xxx, 1.0));
}

float4 OcclusionBlur(PixelInput input) : SV_Target0
{
    const float2 coordinates = input.texcoord0.xy;
    const float sum = Arranged(image.Sample(imageSampler_linear, coordinates, int2(-1, -1)), 0).x +
                      Arranged(image.Sample(imageSampler_linear, coordinates, int2(1, -1)), 0).x +
                      Arranged(image.Sample(imageSampler_linear, coordinates, int2(-1, 1)), 0).x +
                      Arranged(image.Sample(imageSampler_linear, coordinates, int2(1, 1)), 0).x;
    return Tested(float4(saturate(sum * 0.25).xxx, 1.0));
}

// To multiply the scene by.
float4 OcclusionBlend(PixelInput input) : SV_Target0
{
    const float least = c[192].x;
    const float range = c[192].y;
    const float open = TexelAt(image, imageSampler_linear, 0, input.texcoord0.xy).x;
    return Tested(float4((open * range + least).xxx, 1.0));
}

// ---- All in one step, for debugging.

float DepthAt(float2 coordinates, float2 away = 0.0)
{
    return ViewDepth(TexelAt(image, imageSampler_point, 0, coordinates, away).x, projection);
}

// Most for a depth that's nearer by about 1 / the square root of twice the falloff.
float Hiding(float nearer, float falloff)
{
    return saturate(nearer * falloff * exp(-nearer * nearer * falloff));
}

float4 OcclusionDebug(PixelInput input) : SV_Target0
{
    static const float2 sides[4] = {{-6, 0}, {6, 0}, {0, -6}, {0, 6}};
    static const float2 corners[4] = {{-3, -3}, {3, -3}, {3, 3}, {-3, 3}};

    const float2 coordinates = input.texcoord0.xy;
    const float depth = DepthAt(coordinates);
    float hidden = 0.0;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        hidden += Hiding(DepthAt(coordinates, sides[i]) - depth, 0.1);
        hidden += Hiding(DepthAt(coordinates, corners[i]) - depth, 0.2);
    }
    const float strength = 0.5 * saturate(1.0 + 0.002 * depth);
    return Tested(float4((1.0 - strength * saturate(hidden)).xxx, 1.0));
}
