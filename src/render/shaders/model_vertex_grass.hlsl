#include "model_vertex.hlsli"

// Grass, whose copies stand on the ground that two textures describe from above: its colours, and its height.

Texture2D<float4> groundColours : register(t16);
Texture2D<float4> groundHeights : register(t17);
SamplerState colourSampler_t16 : register(s0);
SamplerState heightSampler_t17 : register(s1);

static float4 wind = c[24]; // where the wave is, how far it goes by the height, and its size
static float groundHeight = c[118].x;
static float4 ground = c[119]; // from the world to the textures

struct GrassOutput
{
    VertexOutput vertex;
    float cullDistance : CULL_DISTANCE;
};

GrassOutput main(uint id : SV_VertexID)
{
    GrassOutput output = (GrassOutput)0;
    uint number = id + baseVertex;
    const float3x4 copy = FindCopy(number);
    at = number * stride;
    const float3 own = ReadPoint(vertices, at);
    float3 world = mul(copy, float4(own, 1.0));

    float2 size;
    groundHeights.GetDimensions(size.x, size.y);
    const float2 where = world.xz * ground.zw + ground.xy;
    const float height = Arranged(groundHeights.SampleLevel(heightSampler_t17, where + 0.5 / size, 0.0), 17).w;
    const float4 colour = Arranged(groundColours.SampleLevel(colourSampler_t16, where, 0.0), 16);
    world.xz += Wave(world.xz, wind.xy, wind.w) * own.y * wind.z;
    world.y += groundHeight * height;
    Place(output.vertex, mul(Rows4(clipRow), float4(world, 1.0)));

    const float4 ownColour = ReadUnits4(vertices, at + colourOffsets.x);
    output.vertex.texcoord0.xy = ReadPlaces(0);
    output.vertex.colour0.xyz = ownColour.xyz * colour.xyz;
    if (normalOffset == kNone)
    {
        output.vertex.texcoord1.xyz = world;
    }
    else
    {
        output.vertex.texcoord1.xyz = ReadDirection(vertices, at + normalOffset).xyz;
        output.vertex.texcoord2.xyz = world;
    }
    // Less of it grows where the ground's alpha is lower.
    output.cullDistance = ownColour.w > colour.w ? kCulled : 1.0;
    return output;
}
