#include "model_vertex.hlsli"

// Characters' vertices whose shaders have the way to the world apart from the way to the screen.

static const uint kOwnWorldRow = 0;
static const uint kScreenRow = 3;

// Where a point of the world is in a cascade of the sun's shadows, as the texture that has it is read.
float4 Shadowed(float4 place, uint row)
{
    const float4 seen = mul(Rows4(row), place);
    return float4(0.5 * (seen.x + seen.w), 0.5 * (seen.w - seen.y), seen.zw);
}

VertexOutput main(uint id : SV_VertexID)
{
    VertexOutput output = (VertexOutput)0;
    at = (id + baseVertex) * stride;
    const float3x4 skin = Skin();
    const float4 own = ReadHalf4(vertices, at);
    const float4 position = float4(mul(skin, own), own.w);
    const float3x4 toWorld = Rows3(kOwnWorldRow);
    precise float4 world = float4(mul(toWorld, position), own.w);
    Place(output, mul(Rows4(kScreenRow), world));

    const float4 place = float4(mul(Rows3(kWorldRow), position), own.w);
    const uint3 offsets = uint3(normalOffset, tangentOffset, binormalOffset);
    float4 values[kOutputs];
    [unroll]
    for (uint i = 0; i < kOutputs; ++i)
    {
        const uint4 what = outputs[i];
        values[i] = 0.0;
        if (what.x == kPlaces)
        {
            values[i].xy = ReadPlaces(what.z & 0xFF);
        }
        else if (what.x == kProjected)
        {
            values[i].xyz = mul(Rows3(what.z >> 8), float4(ReadPlaces(what.z & 0xFF), 0.0, 1.0));
        }
        else if (what.x == kWorld)
        {
            values[i].xyz = world.xyz;
        }
        else if (what.x == kDirection)
        {
            // Only the normal is turned to the world.
            float3 direction = mul((float3x3)skin, ReadDirection(vertices, at + offsets[what.y]).xyz);
            if (what.y == 0)
                direction = mul((float3x3)toWorld, direction);
            values[i].xyz = Normalized(direction);
        }
        else if (what.x == kShadowed)
        {
            values[i] = Shadowed(place, what.y);
        }
    }
    SetOutputs(output, values);
    return output;
}
