#include "model_vertex.hlsli"

// Shows how large a model's triangles are on the screen. It's drawn without indices, and reads those of the model itself.

ByteAddressBuffer indices : register(t75);

static const uint kOwnWorldRow = 0;
static const uint kScreenRow = 3;
static const uint kLongIndices = 0; // the bool constant that says the indices have 32 bits

uint IndexOf(uint number)
{
    if (Switch(kLongIndices))
        return indices.Load(number * 4);
    return indices.Load(number / 2 * 4) >> (number % 2 * 16) & 0xFFFF;
}

// A corner on the screen, for which the model's way to the world is left out.
float2 Corner(uint number, float3x4 skin)
{
    const float4 position = float4(mul(skin, ReadHalf4(vertices, IndexOf(number) * stride)), 1.0);
    return float2(dot(position, c[kScreenRow]), dot(position, c[kScreenRow + 1])) / dot(position, c[kScreenRow + 3]);
}

VertexOutput main(uint id : SV_VertexID)
{
    VertexOutput output = (VertexOutput)0;
    const uint number = id + baseVertex;
    at = IndexOf(number) * stride;
    const float3x4 skin = Skin();
    const float4 own = ReadHalf4(vertices, at);
    const float3x4 toWorld = Rows3(kOwnWorldRow);
    precise float4 world = float4(mul(toWorld, float4(mul(skin, own), own.w)), own.w);
    Place(output, mul(Rows4(kScreenRow), world));

    const uint first = number / 3 * 3;
    const float2 a = Corner(first, skin);
    const float2 b = Corner(first + 1, skin) - a;
    const float2 d = Corner(first + 2, skin) - a;
    output.texcoord0.x = abs(b.x * d.y - b.y * d.x) * 0.125;
    output.texcoord1.xyz =
        Normalized(mul((float3x3)toWorld, mul((float3x3)skin, ReadDirection(vertices, at + normalOffset).xyz)));
    return output;
}
