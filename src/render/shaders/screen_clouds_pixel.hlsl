#include "screen_pixel.hlsli"

// Clouds in boxes, drawn to a small texture and blended over the scene, and the clouds' shadows on the ground.

Texture2D<float4> image : register(t0); // the texture that the entry point is about
SamplerState imageSampler_point : register(s0);
SamplerState imageSampler_linear : register(s0);

// ---- The small texture's depths, each the farthest of the scene's in its place.

struct DepthOutput
{
    float4 colour : SV_Target0;
    float depth : SV_Depth;
};

float DepthAt(float2 coordinates, int2 away)
{
    return Arranged(image.Sample(imageSampler_point, coordinates, away), 0).x;
}

DepthOutput CloudsClear(PixelInput input)
{
    const float2 coordinates = input.texcoord0.xy;
    const float above = min(DepthAt(coordinates, int2(0, 0)), DepthAt(coordinates, int2(4, 0)));
    const float below = min(DepthAt(coordinates, int2(0, 4)), DepthAt(coordinates, int2(4, 4)));
    DepthOutput output;
    output.colour = Tested(float4(1.0, 1.0, 1.0, 0.0));
    output.depth = min(above, below);
    return output;
}

// ---- A slice of a cloud.

Texture2DArray<float4> shape : register(t0); // how thick it is in w
Texture2DArray<float4> shapeNormals : register(t1);
Texture2D<float4> detailNormals : register(t2);
SamplerState shapeSampler_linear_miplinear_volumelinear : register(s0);
SamplerState shapeNormalSampler_linear_miplinear_volumelinear : register(s1);
SamplerState detailNormalSampler_linear_miplinear : register(s2);

float4 Cloud(PixelInput input) : SV_Target0
{
    const float opacity = c[192].y;
    const float3 lightDirection = c[193].xyz;

    const float3 inBox = input.texcoord0.xyz;
    const float thickness = SampleStack(shape, shapeSampler_linear_miplinear_volumelinear, inBox, 0).w;
    const float3 large =
        SampleStack(shapeNormals, shapeNormalSampler_linear_miplinear_volumelinear, inBox, 1).xyz;
    const float3 small =
        Arranged(detailNormals.Sample(detailNormalSampler_linear_miplinear, input.texcoord1.xy), 2).xyz;
    if (any(inBox <= 0.0) || any(inBox >= 1.0))
        return Tested(0.0);

    // Lit by the light, more so the farther from the box's middle, and half as much from one side.
    const float3 normal = Normalized(large + small - 1.0);
    const float3 fromMiddle = inBox * 2.0 - 1.0;
    float light = saturate(dot(normal, -lightDirection)) + saturate(saturate(dot(fromMiddle, fromMiddle)) - 0.5);
    light = saturate(saturate(light) + 0.5 * saturate(normal.z));
    return Tested(float4(max(light, 0.25).xxx, thickness * opacity));
}

// ---- What the small texture goes through.

// Where there's little cloud, the darkest and thickest of the pixels around.
float4 CloudsSpread(PixelInput input) : SV_Target0
{
    static const float2 places[4] = {{2, 0}, {-2, 0}, {0, -2}, {0, 2}};

    const float4 own = TexelAt(image, imageSampler_point, 0, input.texcoord0.xy);
    float4 spread = own;
    [unroll]
    for (uint i = 0; i < 4; ++i)
    {
        const float4 other = TexelAt(image, imageSampler_point, 0, input.texcoord0.xy, places[i]);
        spread = float4(min(spread.xyz, other.xyz), max(spread.w, other.w));
    }
    return Tested(own.w > 0.6 ? own : spread);
}

SamplerState smoothSampler_linear_t0 : register(s1);

// The outer four are read between texels, so each is four of them.
float4 CloudsBlur(PixelInput input) : SV_Target0
{
    static const int2 places[4] = {{2, -1}, {2, 2}, {-1, -1}, {-1, 2}};

    float4 sum = TexelAt(image, imageSampler_point, 0, input.texcoord0.xy);
    [unroll]
    for (uint i = 0; i < 4; ++i)
        sum += Arranged(image.Sample(smoothSampler_linear_t0, input.texcoord0.xy, places[i]), 0);
    return Tested(sum * 0.2);
}

Texture2D<float4> sceneDepths : register(t1);
SamplerState sceneDepthSampler_linear : register(s1);

// Over the scene, a little behind what's there.
DepthOutput CloudsBlend(PixelInput input)
{
    const float4 projection = c[192];
    const float4 toDepth = c[193]; // a scale and an offset for the depth's numerator, then its denominator
    const float4 share = c[194];   // of each of the three pixels

    const float2 coordinates = input.texcoord0.xy;
    const float4 sum = TexelAt(image, imageSampler_linear, 0, coordinates, float2(-0.5, -1.0)) +
                       TexelAt(image, imageSampler_linear, 0, coordinates, float2(-1.0, 0.0)) +
                       TexelAt(image, imageSampler_linear, 0, coordinates);

    const float depth = Arranged(sceneDepths.Sample(sceneDepthSampler_linear, coordinates), 1).x;
    const float viewDepth = ViewDepth(depth, projection);
    const float behind = viewDepth - (viewDepth > -2.0 ? 1.0 : 10.0);
    const float2 parts = behind * toDepth.xz + toDepth.yw;

    DepthOutput output;
    output.colour = Tested(sum * share);
    output.depth = 1.0 - parts.x / parts.y;
    return output;
}

// ---- Shadows. VolumeClouds_Render draws them seen from above, blurs them, then blends them over the scene.

float4 CloudShadow(PixelInput input) : SV_Target0
{
    const float fade = c[192].x;
    return Tested(float4(Arranged(image.Sample(imageSampler_linear, input.texcoord0.xy), 0).xyz * fade, 1.0));
}

Texture2D<float4> shadows : register(t1);
SamplerState shadowSampler_linear : register(s1);

float4 CloudShadowBlend(PixelInput input) : SV_Target0
{
    const float4 projection = c[192];
    const float2 scales = c[193].xy;
    const float strength = c[193].z;
    const float darkest = c[193].w;
    const uint viewToWorld = 194;
    const float range = c[197].x;
    const float worldToShadows = c[197].y;
    const float4 toViewDepth = c[198]; // what ViewDepth works out from the projection

    const float depth = TexelAt(image, imageSampler_point, 0, input.texcoord0.xy).x;
    const float2 parts = depth * toViewDepth.zw + toViewDepth.xy;
    const float3 view = ViewPlace(input.texcoord0.zw, parts.x / parts.y, projection, scales);
    const float3 world = mul(Rows3(viewToWorld), float4(view, 1.0));

    const float2 where = saturate(world.xz * worldToShadows + 0.5);
    const float shadow = saturate(Arranged(shadows.Sample(shadowSampler_linear, where), 1).x * strength);
    const float farthest = max(max(abs(world.x), abs(world.y)), abs(world.z));
    if (farthest > range)
        return Tested(0.0);
    return Tested(float4(0.0, 0.0, 0.0, min(shadow * saturate((range - farthest) * 0.01), darkest)));
}
