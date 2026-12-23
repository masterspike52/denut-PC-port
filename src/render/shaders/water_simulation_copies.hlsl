#include "pixel.hlsli"

// Textures copied from one format or size to another for the water's simulation, and its waves' crests.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

float4 ImageAt(float2 at)
{
    return Arranged(image.Sample(imageSampler, at), 0);
}

float4 Copy(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy));
}

float4 CopyScaled(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy) * c[32].x + c[32].y);
}

float4 CopyAlphaToAll(PixelInput input) : SV_Target0
{
    return Tested(ImageAt(input.texcoord0.xy).w);
}

// Shows values from -1 to 1 as colours.
float4 ShowSigned(PixelInput input) : SV_Target0
{
    const float4 value = ImageAt(input.texcoord0.xy);
    return Tested(float4(value.xy * 0.5 + 0.5, 0.5, value.w));
}

float4 Fill(PixelInput input) : SV_Target0
{
    return Tested(c[32]);
}

float4 Downsample(PixelInput input) : SV_Target0
{
    const float2 at = input.texcoord0.xy;
    float2 size;
    image.GetDimensions(size.x, size.y);
    const float3 sum = ImageAt(at + float2(-0.5, -0.5) / size).xyz + ImageAt(at + float2(-0.5, 0.5) / size).xyz +
                       ImageAt(at + float2(0.5, 0.5) / size).xyz + ImageAt(at + float2(0.5, -0.5) / size).xyz;
    return Tested(float4(sum * 0.25, 1.0));
}

// How opaque a crest is comes from the vertices.
float4 WaveCrest(PixelInput input) : SV_Target0
{
    return Tested(float4(0.0, 0.0, 1.0, ImageAt(input.texcoord0.xy).w * input.texcoord0.z));
}
