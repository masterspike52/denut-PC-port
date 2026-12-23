#include "particles_pixel.hlsli"

// Particles that are drawn as points with a whole texture.

Texture2D<float4> image : register(t0);
SamplerState imageSampler : register(s0);

float4 ImageAt(float2 where)
{
    return Arranged(image.Sample(imageSampler, where), 0);
}

// For what only writes memory from its vertex shader.
float4 White() : SV_Target0
{
    return Tested(1.0);
}

float4 PosVelAccel(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return Tested(ImageAt(place) * float4(LightOn(input.texcoord0.x), input.texcoord0.w));
}

float4 Theta(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    return Tested(ImageAt(Turned(place, input.texcoord0.xyz)) *
                  float4(LightOn(input.texcoord1.x), input.texcoord0.w));
}

float4 ThetaColoured(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float4 lit = input.texcoord0.w * c[196] + c[195];
    return Tested(ImageAt(Turned(place, input.texcoord0.xyz)) * lit * input.colour0);
}

float4 PosVelAccelSoftEdged(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float4 colour = ImageAt(place) * float4(LightOn(input.texcoord0.z), input.texcoord0.y);
    return Tested(colour * float4(1.0, 1.0, 1.0, SoftEdge(input.position, input.texcoord0.x)));
}

float4 ThetaSoftEdged(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float3 turn = float3(-input.texcoord0.y, input.texcoord0.yz);
    const float4 colour = ImageAt(Turned(place, turn)) * float4(LightOn(input.texcoord1.x), input.texcoord0.w);
    return Tested(colour * float4(1.0, 1.0, 1.0, SoftEdge(input.position, input.texcoord0.x)));
}

float4 ThetaColouredSoftEdged(PixelInput input, float2 place : POINTCOORD) : SV_Target0
{
    const float4 colour = ImageAt(Turned(place, input.texcoord0.xyz)) * input.colour0;
    return Tested(colour * float4(LightOn(input.texcoord1.x), SoftEdge(input.position, input.texcoord0.w)));
}
