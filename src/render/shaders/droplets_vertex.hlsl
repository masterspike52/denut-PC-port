#include "effects_vertex.hlsli"

// Drops of water on the camera: the trails that they leave, the drops at their ends, and splats.

struct TrailInput
{
    float3 position : POSITION0; // z goes across the trail, from -1 to 1
    float4 colour : COLOR0;
};

struct EndInput
{
    float4 position : POSITION0; // z and w are the place in the drop, from -1 to 1
    float4 colour : COLOR0;
};

struct SplatInput
{
    float4 position : POSITION0;    // the centre, and the corner from -1 to 1
    float3 angleAndSize : TEXCOORD0;
    float4 colour : COLOR0;
};

VertexOutput DropletTrail(TrailInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position.xy, 1.0, 1.0));
    output.texcoord0.xyz = input.position;
    output.colour0 = input.colour;
    return output;
}

VertexOutput DropletEnd(EndInput input)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(input.position.xy, 1.0, 1.0));
    output.texcoord0 = input.position;
    output.texcoord1 = input.colour;
    return output;
}

VertexOutput DropletSplat(SplatInput input)
{
    float s, co;
    sincos(input.angleAndSize.x, s, co);
    const float2 corner = input.position.zw * input.angleAndSize.yz;
    const float2 turned = float2(corner.x * co + corner.y * s, corner.y * co - corner.x * s);
    const float2 onScreen = input.position.xy + turned;

    VertexOutput output = (VertexOutput)0;
    Place(output, float4(onScreen, 0.0, 1.0));
    output.texcoord0.xy = TextureCoordinates(input.position.zw);
    output.texcoord0.zw = TextureCoordinates(onScreen);
    output.texcoord1.xy = float2(s, co);
    output.colour0 = input.colour;
    return output;
}
