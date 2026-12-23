#include "vertex.hlsli"

// The boxes that volume clouds are drawn in, and their shadows seen from above.

struct CloudInput
{
    float3 position : POSITION0;
    float2 coordinates : TEXCOORD0;
};

VertexOutput Cloud(CloudInput input)
{
    const uint toScreen = 192;
    const uint toBox = 196;
    const float3 halfSize = c[199].xyz;

    VertexOutput output = (VertexOutput)0;
    Place(output, mul(Rows4(toScreen), float4(input.position, 1.0)));
    // From 0 to 1 through the box.
    output.texcoord0.xyz = (mul(Rows3(toBox), float4(input.position, 1.0)) + halfSize) * 0.5 / halfSize;
    output.texcoord1.xy = input.coordinates;
    return output;
}

// ---- The box in small pieces, so that none of it is lost in front of the near plane.

ByteAddressBuffer element_POSITION0_float3 : register(t96);

struct PatchInput
{
    float3 place : REGISTER0;       // in the patch, and in z the number of its first corner
    float3 otherCorners : REGISTER1; // their numbers
};

float3 CornerAt(float number)
{
    return asfloat(element_POSITION0_float3.Load3(ElementAt(0, uint(number))));
}

VertexOutput CloudHullTessellated(PatchInput input)
{
    const uint toView = 192;
    const uint viewToScreen = 196;

    const float3 firstSide = lerp(CornerAt(input.place.z), CornerAt(input.otherCorners.x), input.place.x);
    const float3 secondSide = lerp(CornerAt(input.otherCorners.z), CornerAt(input.otherCorners.y), input.place.x);
    float3 view = mul(Rows3(toView), float4(lerp(firstSide, secondSide, input.place.y), 1.0));
    view.z = min(view.z, -1.0);

    VertexOutput output = (VertexOutput)0;
    Place(output, mul(Rows4(viewToScreen), float4(view, 1.0)));
    return output;
}

// ---- Shadows, for DrawShadow in volume_clouds.cpp.

struct ShadowInput
{
    float2 position : POSITION0;
};

VertexOutput CloudShadow(ShadowInput input)
{
    const float2 halfSize = c[195].xy;
    const float2 worldToShadows = c[195].zw;

    const float2 corner = input.position * halfSize;
    const float3 world = mul(Rows3(192), float4(corner.x, 0.0, corner.y, 1.0));
    VertexOutput output = (VertexOutput)0;
    Place(output, float4(world.xz * worldToShadows, 0.0, 1.0));
    output.texcoord0.xy = input.position * 0.5 + 0.5;
    return output;
}
