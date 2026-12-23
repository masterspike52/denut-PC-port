#include "vertex.hlsli"

// A movie, whose corners are in clip space already.
VertexOutput Movie(float3 place : POSITION0, float2 texturePlace : TEXCOORD0)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(place, 1.0));
    output.texcoord0.xy = texturePlace;
    return output;
}

// The sprites of Klungo's game. The matrix is packed by columns: each constant is what one component is multiplied by.
VertexOutput KlungoSprite(float4 place : POSITION0, float2 texturePlace : TEXCOORD0)
{
    VertexOutput output = (VertexOutput)0;
    Place(output, mul(place, Rows4(0)));
    output.texcoord0.xy = texturePlace;
    return output;
}
