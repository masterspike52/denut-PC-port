#include "pixel.hlsli"

// A pump that raises or lowers the simulated water around it, less towards the edge of its circle.

static float strength = c[192].x;
static float2 mapToHeight = c[192].yz; // a scale and an offset, which is the least height
static float greatestHeight = c[192].w;

Texture2D<float4> heights : register(t0);
SamplerState heightSampler_point : register(s0);

float4 Pump(PixelInput input) : SV_Target0
{
    float2 size;
    heights.GetDimensions(size.x, size.y);
    float value = Arranged(heights.Sample(heightSampler_point, input.texcoord0.xy + 0.5 / size), 0).x;
    const float share = 1.0 - dot(input.texcoord0.zw, input.texcoord0.zw);
    if (share > 0.0)
    {
        const float height = value * mapToHeight.x + mapToHeight.y + share * strength;
        value = height > mapToHeight.y ? (min(height, greatestHeight) - mapToHeight.y) / mapToHeight.x : 0.0;
    }
    return Tested(float4(value, 0.0, 0.0, 0.0));
}
