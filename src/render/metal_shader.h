#pragma once

#include <cstdint>

#include "render/backend.h"

// What tools/metal makes of a shader: a header with what it declares, then a Metal library with just that one function.
namespace render::metal
{
constexpr uint32_t kShaderMagic = 0x314C544D; // "MTL1"
constexpr const char* kFunctionName = "shade";
constexpr uint32_t kSamplesConstant = 0; // the function constant with how many samples the target has

// Textures and samplers have their registers' numbers. So do constants, but the other buffers come right after them.
constexpr uint32_t kPictureConstants = 4; // the vertex shader's b4
constexpr uint32_t kStreams = 5;          // from kFirstRawSlot
constexpr uint32_t kStreamCount = 12;
constexpr uint32_t kModelVertices = 17;
constexpr uint32_t kModelBones = 18;
constexpr uint32_t kElements = 19; // from kFirstElementSlot
constexpr uint32_t kFirstElementSlot = 96;
constexpr uint32_t kElementCount = 4;
constexpr uint32_t kMemory = 23; // from kFirstMemorySlot
constexpr uint32_t kMemoryCount = 2;
constexpr uint32_t kBufferCount = 31; // those that a shader leaves are for vertex buffers, from the last one down

// kBufferCount for a slot that no shader has.
constexpr uint32_t RawBufferOf(uint32_t slot)
{
    if (slot - kFirstRawSlot < kStreamCount)
        return kStreams + slot - kFirstRawSlot;
    if (slot - kFirstElementSlot < kElementCount)
        return kElements + slot - kFirstElementSlot;
    return slot == kModelVertexSlot ? kModelVertices : slot == kModelBoneSlot ? kModelBones : kBufferCount;
}

enum class InputType : uint32_t
{
    Float,
    Int,
    Uint,
};

struct ShaderInput // a vertex shader's
{
    char semantic[16];
    uint32_t index;
    uint32_t location;
    InputType type;
    uint32_t unused;
};
constexpr uint32_t kMostInputs = 16;

struct ShaderHeader
{
    uint32_t magic;
    uint32_t librarySize; // after which the file goes on to the next eight bytes
    uint64_t textures; // a bit for each that it has, like the next two
    uint32_t samplers;
    uint32_t buffers;
    uint32_t outputs;           // a bit for each colour that a pixel shader writes
    uint32_t doesMoreThanColor; // it leaves pixels out or sets their depth or samples, so it counts without a colour too
    uint32_t hasSamplesConstant;
    uint32_t inputCount;
    ViewKind views[kMaxTextureSlot];
    ShaderInput inputs[kMostInputs];
};
static_assert(sizeof(ShaderHeader) % 8 == 0);
} // namespace render::metal
