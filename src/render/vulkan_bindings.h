#pragma once

#include <cstdint>

#include "render/backend.h"

// Where Vulkan's shaders have the registers of the HLSL, which cmake/shaders.cmake tells the compiler.
namespace render::vulkan
{
enum DescriptorSet : uint32_t
{
    kBufferSet,       // the buffers of all stages, given with each draw
    kVertexSet,       // the vertex shader's textures and samplers
    kPixelSet,        // the pixel shader's, which a kept model has a set of its own for
    kPixelSharedSet,  // but not these, from kFirstSharedSlot on
    kDescriptorSetCount,
};

// In kBufferSet.
constexpr uint32_t kVertexConstants = 0;
constexpr uint32_t kModelPlaceConstants = kConstantSlots; // the vertex shader's b3
constexpr uint32_t kPictureConstants = 4;                 // b4 of the vertex and the geometry shader
constexpr uint32_t kGeometryConstants = 5;
constexpr uint32_t kPixelConstants = 8;
constexpr uint32_t kModelVertices = 11;
constexpr uint32_t kModelBones = 12;
constexpr uint32_t kStreams = 13; // from kFirstRawSlot
constexpr uint32_t kStreamCount = 12;
constexpr uint32_t kFirstElementSlot = 96;
constexpr uint32_t kElements = 25; // from kFirstElementSlot
constexpr uint32_t kElementCount = 4;
constexpr uint32_t kMemory = 29; // from kFirstMemorySlot
constexpr uint32_t kMemoryCount = 2;
constexpr uint32_t kBufferCount = 31;
constexpr uint32_t kRawBuffers = (1u << kBufferCount) - (1u << kModelVertices); // a bit for each that isn't constants

constexpr uint32_t kVertexTextureCount = 32;
constexpr uint32_t kVertexSamplers = 32; // in kVertexSet, behind the textures
constexpr uint32_t kPixelTextureCount = kMaxModelTextureSlot;
constexpr uint32_t kPixelSamplers = 48;               // in kPixelSet
constexpr uint32_t kPixelSamplerCount = kFirstSharedSlot;
constexpr uint32_t kSharedSamplers = kSharedSlots;    // in kPixelSharedSet, behind its textures

constexpr uint32_t kSamplesConstant = 0; // the specialization constant with how many samples the target has

constexpr uint32_t ConstantsOf(Stage stage)
{
    return stage == Stage::Vertex ? kVertexConstants : stage == Stage::Geometry ? kGeometryConstants : kPixelConstants;
}

// kBufferCount for a slot that no shader has.
constexpr uint32_t RawBindingOf(uint32_t slot)
{
    if (slot - kFirstRawSlot < kStreamCount)
        return kStreams + slot - kFirstRawSlot;
    return slot - kFirstElementSlot < kElementCount ? kElements + slot - kFirstElementSlot : kBufferCount;
}
} // namespace render::vulkan
