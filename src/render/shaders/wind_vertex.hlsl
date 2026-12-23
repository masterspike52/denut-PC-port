#include "effects_vertex.hlsli"
#include "wind_quaternion.hlsli"

// The leaves and scraps that the wind carries. Four vertices share the place and the rotation of one.

static const uint kScreenRow = 192;

ByteAddressBuffer element_POSITION0_float4 : register(t96);
ByteAddressBuffer element_TEXCOORD0_half4 : register(t97);

struct SpriteInput
{
    float2 corner : TEXCOORD1;
    float2 place : TEXCOORD2;
    uint id : SV_VertexID;
};

VertexOutput WindRender(SpriteInput input)
{
    const uint sprite = (input.id + baseVertex) / 4;
    const float3 centre = asfloat(element_POSITION0_float4.Load3(ElementAt(0, sprite)));
    const float4 turn = ReadHalf4(element_TEXCOORD0_half4, ElementAt(1, sprite));
    const float4 back = Conjugate(turn);
    const float3 corner = Product(Product(turn, float4(input.corner, 0.0, 0.0)), back).xyz;

    VertexOutput output = (VertexOutput)0;
    Place(output, Projected(kScreenRow, centre + corner));
    output.texcoord0.xy = input.place;

    // As the game has it: these products of the rotation and an axis have their real part first, unlike the others.
    output.tangent0.xyz = Product(float4(-turn.x, turn.w, turn.z, -turn.y), back).xyz;
    output.binormal0.xyz = Product(float4(-turn.y, -turn.z, turn.w, turn.x), back).xyz;
    output.normal0.xyz = Product(float4(-turn.z, turn.y, -turn.x, turn.w), back).xyz;
    return output;
}
