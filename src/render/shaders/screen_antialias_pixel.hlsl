#include "screen_pixel.hlsli"

// Antialiasing: finds edges in the depths, then blurs the scene along them.

Texture2D<float4> image : register(t0);
Texture2D<float4> edges : register(t1);
SamplerState imageSampler_point : register(s0);
SamplerState edgeSampler_point : register(s1);

static const float kSideways = 0.75; // what the edge buffer has in x for a step between columns,
static const float kUpright = 0.25;  // and for one between rows. With both it's their sum.

// Evens out the depths, which are close to 0 nearly everywhere.
float EvenDepthAt(float2 coordinates, float2 away = 0.0)
{
    return pow(max(TexelAt(image, imageSampler_point, 0, coordinates, away).x, 0.0), 0.1);
}

// Which edges there are in x, and how near they are in the others.
float4 AntialiasEdges(PixelInput input) : SV_Target0
{
    const float2 coordinates = input.texcoord0.xy;
    const float depth = EvenDepthAt(coordinates);
    const float2 after = depth - float2(EvenDepthAt(coordinates, float2(1, 0)), EvenDepthAt(coordinates, float2(0, 1)));
    const float2 before =
        depth - float2(EvenDepthAt(coordinates, float2(-1, 0)), EvenDepthAt(coordinates, float2(0, -1)));

    // Steps, or where there are none, creases: the slope isn't the same on both sides.
    float2 found = saturate(abs(after) - 0.003) + saturate(abs(before) - 0.003);
    if (found.x + found.y <= 0.0)
        found = saturate(abs(after + before) - 0.00013);
    const float which = (found.x > 0.0 ? kSideways : 0.0) + (found.y > 0.0 ? kUpright : 0.0);
    return Tested(float4(which, (depth == 0.0 ? 1.0 : depth).xxx * 1.42694));
}

// The direction changes from pixel to pixel, so the level is given: the scene only has one.
float3 SceneAt(float2 coordinates, float2 away)
{
    float2 size;
    image.GetDimensions(size.x, size.y);
    return Arranged(image.SampleLevel(imageSampler_point, coordinates + (away + 0.5) / size, 0.0), 0).xyz;
}

float4 Antialias(PixelInput input) : SV_Target0
{
    const float2 coordinates = input.texcoord0.xy;
    const float2 edge = TexelAt(edges, edgeSampler_point, 1, coordinates).xy;
    if (edge.x == 0.0)
        discard;
    const float2 along = edge.x > 0.5 ? float2(0.0, 1.0) : float2(1.0, 0.0);

    // The nearer the edge, the farther it reaches: from one pixel to four on both sides.
    const float4 weights = float4(1.0, saturate(edge.y * 2.0), saturate((edge.y - 0.5) * 5.257732),
                                  saturate((edge.y - 0.6901961) * 7.96875));
    float3 sum = SceneAt(coordinates, 0.0);
    [unroll]
    for (uint i = 0; i < 4; ++i)
        sum += (SceneAt(coordinates, along * (i + 1.0)) + SceneAt(coordinates, along * -(i + 1.0))) * weights[i];
    return Tested(float4(sum / (1.0 + 2.0 * dot(weights, 1.0)), 1.0));
}
