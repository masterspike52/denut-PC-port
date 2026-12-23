#include "composite.hlsli"

// BlueprintPreview: the vehicle drawn on its paper.

Texture2D<float4> paper : register(t0);
Texture2D<float4> picture : register(t1);
Texture2D<float4> pictureLines : register(t2);
Texture2D<float4> colourMap : register(t3); // the paper's colours by the picture's brightness
Texture2D<float4> pictureDepth : register(t4); // as a colour
SamplerState paperSampler : register(s0);
SamplerState pictureSampler : register(s1);
SamplerState pictureLinesSampler : register(s2);
SamplerState colourMapSampler : register(s3);
SamplerState pictureDepthSampler_point : register(s4);

// Parts with a stencil keep their own colours, the others are lines on what the colour map makes of them.
float4 BlueprintCompose(PixelInput input) : SV_Target0
{
    const float2 place = input.texcoord1.xy;
    const float4 blank = Arranged(paper.Sample(paperSampler, input.texcoord0.xy), 0);
    const float4 drawn = Arranged(picture.Sample(pictureSampler, place), 1);
    const float4 lines = Arranged(pictureLines.Sample(pictureLinesSampler, place), 2);
    const float stencil = Arranged(pictureDepth.Sample(pictureDepthSampler_point, place), 4).z;
    const float2 mapPlace = float2(dot(drawn.xyz, kLuminance), 0.0);
    const float4 mapped = Arranged(colourMap.Sample(colourMapSampler, mapPlace), 3);
    return Tested(stencil > 0.0 ? drawn : lines + (drawn.w > 0.0 ? mapped : blank));
}
