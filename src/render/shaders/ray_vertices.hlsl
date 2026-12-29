// What the graphics card has to know of models before rays can hit them, by src/render/ray_scene_d3d12.cpp.

cbuffer Work : register(b0)
{
    uint count;       // of vertices or indices
    uint writeAt;     // where the results go
    uint stride;
    uint wholeFloats; // or how many bytes an index has
    uint boneNumbers; // or the copies of each vertex
    uint boneWeights;
};

ByteAddressBuffer source : register(t0);
ByteAddressBuffer boneMatrices : register(t1);
RWByteAddressBuffer results : register(u0);

static const uint kBoneStride = 64;

float3 ReadPosition(uint at)
{
    if (wholeFloats)
        return asfloat(source.Load3(at));
    const uint2 packed = source.Load2(at);
    return f16tof32(uint3(packed.x & 0xFFFF, packed.x >> 16, packed.y & 0xFFFF));
}

float3x4 BoneMatrix(uint bone)
{
    const uint from = bone * kBoneStride;
    return float3x4(asfloat(boneMatrices.Load4(from)), asfloat(boneMatrices.Load4(from + 16)),
                    asfloat(boneMatrices.Load4(from + 32)));
}

// Moves each vertex as the vertex shader does, by up to four bones.
[numthreads(64, 1, 1)]
void Bend(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= count)
        return;
    const uint at = id.x * stride;
    const uint2 numbers = source.Load2(at + boneNumbers);
    const uint4 bones = uint4(numbers.x & 0xFFFF, numbers.x >> 16, numbers.y & 0xFFFF, numbers.y >> 16);
    const float4 weights = float4(source.Load(at + boneWeights) >> uint4(0, 8, 16, 24) & 0xFF) / 255.0;
    float3x4 skin = BoneMatrix(bones.x) * weights.x;
    [unroll]
    for (uint i = 1; i < 4; ++i)
    {
        if (weights[i] != 0.0)
            skin += BoneMatrix(bones[i]) * weights[i];
    }
    results.Store3(writeAt + id.x * 12, asuint(mul(skin, float4(ReadPosition(at), 1.0))));
}

// A batch has each vertex once for each of its copies, and its indices mean those. Here they get to mean the vertex.
[numthreads(64, 1, 1)]
void Divide(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= count)
        return;
    uint index;
    if (wholeFloats == 4)
        index = source.Load(id.x * 4);
    else
        index = source.Load(id.x / 2 * 4) >> (id.x % 2 * 16) & 0xFFFF;
    results.Store(writeAt + id.x * 4, index / boneNumbers);
}
