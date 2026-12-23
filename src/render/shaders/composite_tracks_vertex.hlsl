#include "vertex.hlsli"

// The tracks that wheels leave, a quad of the world's quad lists for each piece.

static const uint kScreenRow = 192;
static float time = c[196].x;

struct TrackInput
{
    float3 position : POSITION0;
    uint along : TANGENT0;
    uint across : BINORMAL0;
    float4 corner : TEXCOORD0; // the texture's coordinates, how deep it is, and how much it shows from -1 to 1
    float2 times : TEXCOORD1;  // when it was made and how long it lasts
};

// Three components from -1 to 1 of 10, 11 and 11 bits, from the lowest.
float3 Unpack101111(uint packed)
{
    const int3 value = int3(packed << uint3(22, 11, 0)) >> int3(22, 21, 21);
    return max(float3(value) / float3(511.0, 1023.0, 1023.0), -1.0);
}

VertexOutput WheelTrack(TrackInput input)
{
    static const float kFadesOver = 0.9; // of its time, before it's gone
    static const float kLeastDepth = 1e-4;
    const float left = input.times.x + input.times.y - time;
    const float fade = saturate(left / input.times.y / kFadesOver);
    const float shown = input.corner.w * 0.5 + 0.5;
    const float3 along = Unpack101111(input.along);
    const float3 across = Unpack101111(input.across);

    VertexOutput output = (VertexOutput)0;
    output.texcoord0 = float4(input.position, saturate(shown * fade));
    output.tangent0 = float4(along, input.corner.x);
    output.binormal0 = float4(across, input.corner.y);
    output.normal0.xyz = cross(across, along);
    output.normal0.w = max(input.corner.z * 2.0 * shown * fade, kLeastDepth);
    if (left > 0.0)
        Place(output, mul(Rows4(kScreenRow), float4(input.position, 1.0)));
    else
        Place(output, float4(0.0, 0.0, -1.0, 1.0));
    return output;
}
