#ifndef DENUT_MODEL_VERTEX_HLSLI
#define DENUT_MODEL_VERTEX_HLSLI

#include "vertex.hlsli"

// How the vertex shaders of the models read their vertices, by src/render/model_vertex.h.

static const uint kNone = 0xFF;
static const uint kBoneStride = 64; // three rows, then what the shaders don't read
static const uint kMostShapes = 8;
static const uint kOutputs = 11;
static const uint kWorldRow = 120;
static const uint kFirstCopy = 133; // three rows a copy
static const float kPi = 3.14159;

// ModelOutputKind
static const uint kPlaces = 1;
static const uint kWorld = 2;
static const uint kNormal = 3;
static const uint kFrame = 4;
static const uint kEyeInFrame = 5;
static const uint kColour = 6;
static const uint kDirection = 7;
static const uint kProjected = 8;
static const uint kShadowed = 9;

// render::ModelVertexData
cbuffer ModelVertex : register(b2)
{
    uint batched;
    uint bonesOffset;
    uint shapeCount;
    uint shapeWeights;

    uint clipRow;
    uint push;
    uint pushUnturned;
    float depthOffset;

    float lean;
    float duck;
    uint stride;
    uint wholeFloats;

    uint weightsOffset;
    uint normalOffset;
    uint tangentOffset;
    uint binormalOffset;

    uint4 placesOffsets[2];
    uint4 colourOffsets;
    uint4 outputs[kOutputs]; // kind, index, places of x and y, places of w and z
};

ByteAddressBuffer vertices : register(t64);
ByteAddressBuffer shapes[kMostShapes] : register(t65);
ByteAddressBuffer boneMatrices : register(t74);

static float4 batch = c[132]; // 1 / the copies, minus the copies, unused, the constants of each

static uint at = 0; // the vertex's address

float3 ReadPoint(ByteAddressBuffer from, uint address)
{
    return wholeFloats ? asfloat(from.Load3(address)) : ReadHalf4(from, address).xyz;
}

float3x4 BoneMatrix(int bone)
{
    const uint from = bone * kBoneStride;
    return float3x4(asfloat(boneMatrices.Load4(from)), asfloat(boneMatrices.Load4(from + 16)),
                    asfloat(boneMatrices.Load4(from + 32)));
}

float3x4 Skin()
{
    const int4 bones = ReadShort4(vertices, at + bonesOffset);
    const float4 weights = ReadUnits4(vertices, at + weightsOffset);
    float3x4 sum = BoneMatrix(bones.x) * weights.x;
    [unroll]
    for (uint i = 1; i < 4; ++i)
    {
        if (weights[i] != 0.0)
            sum += BoneMatrix(bones[i]) * weights[i];
    }
    return sum;
}

// In a batch every vertex is there once for each copy before the next one comes. Returns where the copy is.
float3x4 FindCopy(inout uint number)
{
    if (!batched)
        return float3x4(1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0);
    const float all = float(number);
    const float read = floor(all * batch.x);
    number = uint(read);
    return Rows3(min(kFirstCopy + uint(floor((read * batch.y + all) * batch.w + 0.5)), 253));
}

float2 ReadPlaces(uint set)
{
    return ReadHalf2(vertices, at + placesOffsets[set / 4][set % 4]);
}

// The offset of something that waves in the wind, back and forth over the world.
float2 Wave(float2 place, float2 start, float scale)
{
    return sin(frac(place * scale + start) * (2.0 * kPi) - kPi);
}

void SetOutputs(inout VertexOutput output, float4 values[kOutputs])
{
    output.texcoord0 = values[0];
    output.texcoord1 = values[1];
    output.texcoord2 = values[2];
    output.texcoord3 = values[3];
    output.texcoord4 = values[4];
    output.texcoord5 = values[5];
    output.texcoord6 = values[6];
    output.texcoord7 = values[7];
    output.texcoord8 = values[8];
    output.texcoord9 = values[9];
    output.colour0 = values[10];
}

#endif
