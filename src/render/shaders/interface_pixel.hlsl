#include "pixel.hlsli"

// The menus' shapes and pictures, and the text. xui/render.cpp and fontcache/font_draw.cpp set the constants.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

float4 ImageAt(float2 place)
{
    return Arranged(image.Sample(imageSampler, place), 0);
}

float4 Solid(PixelInput input) : SV_Target0
{
    return Tested(c[0] * c[1]);
}

float4 Picture(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy) * c[1]);
}

// The image is a line of colours from the middle to the edge.
float4 Radial(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(float2(2.0 * length(input.texcoord0.xy), 0.0)) * c[1]);
}

float3 ColumnAt(float2 place, float4 layer, float height)
{
    return float3(dot(ImageAt(place - float2(0.0, height)), layer), dot(ImageAt(place), layer),
                  dot(ImageAt(place + float2(0.0, height)), layer));
}

// Text with an outline or a shadow behind it, smoothed over the nine texels around each place.
float4 Text(PixelInput input) : SV_Target0
{
    static const float texelWidth = c[0].x;
    static const float darkening = c[0].y;
    static const float3 leftWeights = c[1].xyz;
    static const float3 middleWeights = c[2].xyz;
    static const float3 rightWeights = c[3].xyz;

    const float2 place = input.texcoord0.xy;
    const float4 layer = input.texcoord1;
    const float2 shadows = input.texcoord4.xy; // below and right, and around
    const float3 left = ColumnAt(place - float2(texelWidth, 0.0), layer, texelWidth);
    const float3 middle = ColumnAt(place, layer, texelWidth);
    const float3 right = ColumnAt(place + float2(texelWidth, 0.0), layer, texelWidth);

    const float sum = dot(left, leftWeights) + dot(middle, middleWeights) + dot(right, rightWeights);
    const float covered = saturate(sum / dot(leftWeights + middleWeights + rightWeights, 1.0));
    const float around = max(max(max(left.x, left.y), max(left.z, middle.x)),
                             max(max(middle.z, right.x), max(right.y, right.z)));
    const float shadow = max(left.x * shadows.x, around * shadows.y);
    float3 colour = input.texcoord2.xyz * (1.0 - darkening);
    float alpha = covered;
    if (shadow > middle.y)
    {
        alpha += shadow * input.texcoord3.w;
        colour = lerp(input.texcoord3.xyz, colour, covered);
    }
    return Tested(float4(colour, alpha * input.texcoord2.w));
}
