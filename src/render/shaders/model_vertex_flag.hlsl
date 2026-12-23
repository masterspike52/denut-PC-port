#include "model_vertex.hlsli"

// Cloth that hangs from its top and waves in the wind.

// Where the wave is, how far it goes, and its size. What has bones waves more.
static float4 wind = c[32] * (bonesOffset == kNone ? float4(0.075, 0.075, 0.05, 0.05) : float4(0.15, 0.15, 0.2, 0.1));
static const uint kScreenRow = 114;

VertexOutput main(uint id : SV_VertexID)
{
    VertexOutput output = (VertexOutput)0;
    at = (id + baseVertex) * stride;
    float3 position = ReadPoint(vertices, at);
    float3 normal = ReadDirection(vertices, at + normalOffset).xyz;
    if (bonesOffset != kNone)
    {
        const float3x4 skin = Skin();
        position = mul(skin, float4(position, 1.0));
        normal = Normalized(mul((float3x3)skin, normal));
    }
    const float2 places = ReadPlaces(0);
    const float3x4 toWorld = Rows3(kWorldRow);
    precise float3 world = mul(toWorld, float4(position, 1.0));
    world.xz += Wave(world.xz, wind.xy, wind.w) * (1.0 - places.y) * wind.z;
    Place(output, mul(Rows4(kScreenRow), float4(world, 1.0)));

    output.texcoord0.xy = places;
    output.texcoord1 = float4(world, 1.0);
    output.texcoord2.xyz = mul((float3x3)toWorld, normal);
    if (colourOffsets.x != kNone && bonesOffset == kNone)
        output.colour0 = ReadUnits4(vertices, at + colourOffsets.x);
    return output;
}
