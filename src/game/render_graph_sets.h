#pragma once

#include <cstddef>
#include <cstdint>

// The sets a RenderGraphDrawItem's addresses lead to. Offsets are the Xbox's.

// 16 bytes of a render graph texture set, after its count and a word.
struct GraphTextureBinding
{
    uint32_t sampler;
    uint16_t texture;         // 0x04, a graph texture
    uint16_t fallbackTexture; // 0x06, the graph texture used unless texture's has as many levels
    uint32_t addressU;        // 0x08, sampler fetch bits 10 to 12
    uint32_t addressV;        // 0x0C, bits 13 to 15
};

// 12 bytes of a render graph constant set: count registers from reg.
struct GraphConstantBinding
{
    uint32_t reg;
    uint32_t data; // the values, or for the indirect ones a word holding their offset into the instance data
    uint32_t count;
};

constexpr uint32_t kGraphConstantBindings = 8; // of each kind

struct GraphConstantSet
{
    uint32_t vertexCount;
    uint32_t vertexIndirectCount;
    uint32_t pixelCount;
    uint32_t pixelIndirectCount;
    GraphConstantBinding vertex[kGraphConstantBindings];         // 0x10
    GraphConstantBinding vertexIndirect[kGraphConstantBindings]; // 0x70
    GraphConstantBinding pixel[kGraphConstantBindings];          // 0xD0
    GraphConstantBinding pixelIndirect[kGraphConstantBindings];  // 0x130
};
static_assert(offsetof(GraphConstantSet, pixelIndirect) == 0x130);

constexpr uint32_t kFrameListTexture = 4; // the TextureAsset kind whose frame the instance picks
