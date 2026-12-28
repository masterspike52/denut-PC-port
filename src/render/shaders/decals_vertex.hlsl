#include "effects_vertex.hlsli"

// Quads on the ground and the walls that fade after a while: ripples where a level ends, footprints and wheel tracks.

static const uint kScreenRow = 192;

static float time = c[196].x;
static float4 viewDepthRow = c[197];

struct DecalInput
{
    float3 position : POSITION0;
    uint along : TANGENT0;
    uint across : BINORMAL0;
    float4 corner : TEXCOORD0; // the texture's coordinates, half the decal's value, and its strength from -1 to 1
    float2 life : TEXCOORD1;   // when it was added and for how long it stays
};

struct WrappedDecalInput
{
    float3 position : POSITION0;
    float4 corner : TEXCOORD0; // here the third is the whole part of the second, in 127ths
    float2 life : TEXCOORD1;
};

struct BoundaryOutput
{
    VertexOutput vertex;
    float cullDistance : CULL_DISTANCE;
};

// Three components from -1 to 1 of 10, 11 and 11 bits, from the lowest.
float3 Unpack101111(uint packed)
{
    const int3 value = int3(packed << uint3(22, 11, 0)) >> int3(22, 21, 21);
    return max(float3(value) / float3(511.0, 1023.0, 1023.0), -1.0);
}

float TimeLeft(float2 life)
{
    return life.x + life.y - time;
}

float4 PlaceWhileItLasts(float3 position, float2 life)
{
    return TimeLeft(life) > 0.0 ? Projected(kScreenRow, position) : kOutOfSight;
}

BoundaryOutput HitLevelBoundary(DecalInput input)
{
    const float age = time - input.life.x;
    const float strength = input.corner.w * 0.5 + 0.5;
    const bool lasts = TimeLeft(input.life) > 0.0;

    BoundaryOutput output = (BoundaryOutput)0;
    Place(output.vertex, PlaceWhileItLasts(input.position, input.life));
    output.cullDistance = age < 0.0 ? kCulled : 1.0;
    output.vertex.texcoord0 = float4(input.position, input.life.y);
    output.vertex.normal0.x = 8.0 * input.corner.z;
    output.vertex.normal0.y = age;
    output.vertex.normal0.z = strength * (1.0 - age / (input.life.x + input.life.y));
    output.vertex.tangent0 = lasts ? float4(Unpack101111(input.along), input.corner.x) : kOutOfSight;
    output.vertex.binormal0 = lasts ? float4(Unpack101111(input.across), input.corner.y) : kOutOfSight;
    return output;
}

// Comes up in the first twentieth of its life, and goes from a tenth on.
float FootPrintFade(float shareLeft)
{
    if (shareLeft > 0.95)
        return 20.0 * (1.0 - shareLeft);
    return shareLeft > 0.9 ? 1.0 : shareLeft / 0.9;
}

VertexOutput FootPrint(DecalInput input)
{
    const float fade = FootPrintFade(TimeLeft(input.life) / input.life.y);
    const float depth = 2.0 * input.corner.z * fade;
    const float3 along = Unpack101111(input.along);
    const float3 across = Unpack101111(input.across);

    VertexOutput output = (VertexOutput)0;
    Place(output, PlaceWhileItLasts(input.position, input.life));
    output.texcoord0 = float4(input.position, saturate(fade));
    output.tangent0 = float4(along, input.corner.x);
    output.binormal0 = float4(across, input.corner.y);
    output.normal0 = float4(cross(along, across), 1.0 / depth);
    return output;
}

// Wheel tracks, whose texture goes on from one quad to the next.
VertexOutput ColourWrappedCoordinates(WrappedDecalInput input)
{
    const float4 clip = Projected(kScreenRow, input.position);
    const float strength = input.corner.w * 0.5 + 0.5;
    const float farFade = saturate(dot(viewDepthRow, float4(input.position, 1.0)) * 0.02 + 1.4);

    VertexOutput output = (VertexOutput)0;
    Place(output, PlaceWhileItLasts(input.position, input.life));
    output.texcoord0.x = input.corner.x;
    output.texcoord0.y = input.corner.z * 127.0 + input.corner.y;
    output.texcoord0.z = strength * farFade;
    output.texcoord0.w = clip.w / clip.z;
    return output;
}
