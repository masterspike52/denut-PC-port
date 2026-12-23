#include "particles_pixel.hlsli"

// Particles that are drawn as points, whose textures have four frames that go over into each other.

Texture2D<float4> image : register(t0);
Texture2D<float4> normals : register(t2);
SamplerState imageSampler_linear : register(s0);
SamplerState normalSampler_linear : register(s2);

struct Frames
{
    float2 current;
    float2 next;
    float between;
};

// The frames are the vertex shader's FourFrames.
Frames PlaceFrames(float2 place, float3 turn, float4 frames)
{
    const float2 inFrame = saturate(Turned(place, turn)) * 0.5 + 0.25;
    Frames result;
    result.current = inFrame + frames.yz;
    result.next = inFrame + float2(-frames.y, frames.w);
    result.between = frames.x;
    return result;
}

float4 ImageAt(Frames frames)
{
    const float4 current = Arranged(image.Sample(imageSampler_linear, frames.current), 0);
    const float4 next = Arranged(image.Sample(imageSampler_linear, frames.next), 0);
    return lerp(current, next, frames.between);
}

float4 FourFrameTheta(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    float4 colour = ImageAt(PlaceFrames(place, input.texcoord0.xyz, input.texcoord1));
    colour.w *= input.texcoord0.w;
    return Tested(colour);
}

float4 FourFrameThetaColoured(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return Tested(ImageAt(PlaceFrames(place, input.texcoord0.xyz, input.texcoord1)) * input.colour0);
}

float4 FourFrameThetaSoftEdged(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float3 turn = float3(-input.texcoord0.y, input.texcoord0.yz);
    float4 colour = ImageAt(PlaceFrames(place, turn, input.texcoord1));
    colour.w *= input.texcoord0.w * SoftEdge(input.position, input.texcoord0.x);
    return Tested(colour);
}

float4 FourFrameThetaColouredSoftEdged(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float3 turn = float3(-input.texcoord0.y, input.texcoord0.yz);
    float4 colour = ImageAt(PlaceFrames(place, turn, input.texcoord1)) * input.colour0;
    colour.w *= SoftEdge(input.position, input.texcoord0.x);
    return Tested(colour);
}

// The game takes these normals as they are in the texture, without making them go from -1 to 1.
float4 FourFrameNormalMappedSoftEdgedTheta(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float3 turn = float3(-input.texcoord0.y, input.texcoord0.yz);
    const Frames frames = PlaceFrames(place, turn, input.texcoord1);
    const float3 current = Arranged(normals.Sample(normalSampler_linear, frames.current), 2).xyz;
    const float3 next = Arranged(normals.Sample(normalSampler_linear, frames.next), 2).xyz;
    const float3 normal = Normalized(lerp(current, next, frames.between));

    // Unlike the others' soft edges, this one takes the sign of the distance to the scene.
    const float softEdge = saturate(edgeSharpness * (input.texcoord0.x - SceneDepth(input.position)));
    float4 colour = ImageAt(frames);
    colour.xyz *= particleColour * DiffuseLight(normal, 1.0);
    colour.w = abs(colour.w * input.texcoord0.w) * softEdge;
    return Tested(colour);
}
