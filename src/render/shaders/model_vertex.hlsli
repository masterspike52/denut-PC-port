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
static const uint kFixedConstants = 16;
static const uint kPlaceRows = 160;
static const uint kInPlaceRows = 0x200;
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
#ifdef KEPT_MODEL
    float4 fixedConstants[kFixedConstants]; // render::KeptVertexData's
#endif
};

#ifdef KEPT_MODEL
// What differs between the draws of a kept model, by src/render/kept_models.h: the rows to the world, those to the
// screen, batch, its motion, then its own constants and the copies of a batch.
cbuffer ModelPlace : register(b3)
{
    float4 placeRows[kPlaceRows];
};

ByteAddressBuffer vertices : register(t120);
ByteAddressBuffer boneMatrices : register(t121);

static float4 batch = placeRows[7]; // as below, but with the first copy's row

// The model's numbers for these say which of the two has them.
float4 OwnConstant(uint number)
{
    return number & kInPlaceRows ? placeRows[number & 0x7F] : fixedConstants[number & 0xF];
}

float3x4 ToWorld()
{
    return float3x4(placeRows[0], placeRows[1], placeRows[2]);
}

float4x4 ToClip()
{
    return float4x4(placeRows[3], placeRows[4], placeRows[5], placeRows[6]);
}

float3x4 CopyRows(uint constant)
{
    const uint row = min(uint(batch.z) + constant, kPlaceRows - 3);
    return float3x4(placeRows[row], placeRows[row + 1], placeRows[row + 2]);
}
#else
ByteAddressBuffer vertices : register(t64);
ByteAddressBuffer shapes[kMostShapes] : register(t65);
ByteAddressBuffer boneMatrices : register(t74);

static float4 batch = c[132]; // 1 / the copies, minus the copies, unused, the constants of each

float4 OwnConstant(uint number)
{
    return c[number];
}

float3x4 ToWorld()
{
    return Rows3(kWorldRow);
}

float4x4 ToClip()
{
    return Rows4(clipRow);
}

float3x4 CopyRows(uint constant)
{
    return Rows3(min(kFirstCopy + constant, 253));
}
#endif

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
    return CopyRows(uint(floor((read * batch.y + all) * batch.w + 0.5)));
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
