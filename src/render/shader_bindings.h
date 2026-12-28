#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "render/backend.h"

// What a draw has to give a compiled shader, from the registers and names that its HLSL has for them.
namespace render
{
constexpr int8_t kFetchDecides = -1;
constexpr const char kTessellatorSemantic[] = "REGISTER";

// SamplerState <name>_<what it overrides> : register(s<fetch constant % 16>). The overrides are point, linear, mippoint,
// miplinear, volumelinear and aniso<samples>, and t<n> for a sampler that isn't in its own constant's register.
struct SamplerUse
{
    uint8_t slot;
    uint8_t constant;
    // What replaces the fetch constant's: 0 point, 1 linear, or kFetchDecides.
    int8_t mag = kFetchDecides;
    int8_t min = kFetchDecides;
    int8_t mip = kFetchDecides;
    int8_t volume = kFetchDecides;
    int8_t anisotropy = kFetchDecides; // the most samples
};

// Texture2D <name> : register(t<fetch constant>), or 32 more where a constant's texture is read as two kinds.
struct TextureUse
{
    uint8_t slot;
    uint8_t constant;
    ViewKind view; // not Stencil, which looks like Flat here
};

struct VertexInput
{
    std::string semantic; // of the vertex declaration's usages, or REGISTER for the tessellator's values
    uint32_t index;
    uint32_t usage; // D3DDECLUSAGE
};

// ByteAddressBuffer <name> : register(t<64 + stream>)
struct StreamUse
{
    uint32_t slot;
    uint32_t stream;
};

// ByteAddressBuffer element_<usage><index> : register(t<96 + place>), the stream that has that element.
struct ElementUse
{
    uint32_t slot;
    uint32_t place; // in VertexDrawConstants::vertexElements
    uint32_t usage;
    uint32_t usageIndex;
};

// RWByteAddressBuffer memory<constant> : register(u4...), at the address that the constant has.
struct MemoryUse
{
    uint32_t slot;
    uint32_t constant;
};

struct ShaderBindings
{
    uint32_t floatConstants = 0; // how many of b0's it can read, from the first
    std::vector<SamplerUse> samplers;
    std::vector<TextureUse> textures;
    std::vector<VertexInput> inputs;
    std::vector<StreamUse> streams;
    std::vector<ElementUse> elements;
    std::vector<MemoryUse> memory;
    bool pointSize = false; // the vertex shader makes a square of each point, see vertex.hlsli
    bool tessellated = false;
    uint32_t targets = 0; // a bit for each colour a pixel shader writes
};

extern const ShaderCode kDescribedCode; // the kind that ReadShaderBindings takes on this system
bool ReadShaderBindings(std::span<const uint8_t> code, ShaderBindings* out);
} // namespace render
