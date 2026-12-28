#pragma once

#include "render/backend.h"
#include "render/vulkan_api.h"

// What the numbers of formats and states, which are Direct3D's, are for Vulkan.
namespace render::vulkan
{
// What a texture or a buffer is ready for. Reads can be had together.
enum State : uint32_t
{
    kNoState = 0, // new, or a buffer that nothing has used since the list began
    kSampled = 1 << 0,
    kCopySource = 1 << 1, // or for blits and resolves, like the next
    kCopyDest = 1 << 2,
    kColorTarget = 1 << 3,
    kDepthTarget = 1 << 4,
    kDepthTest = 1 << 5, // without writing it
    kVertexOrConstant = 1 << 6,
    kIndex = 1 << 7,
    kRawRead = 1 << 8,
    kRawWrite = 1 << 9,
};
constexpr uint32_t kBufferReads = kVertexOrConstant | kIndex | kRawRead | kCopySource;

struct Access
{
    VkPipelineStageFlags2 stages;
    VkAccessFlags2 access;
};
Access AccessOf(uint32_t state);
VkImageLayout LayoutOf(uint32_t state, bool isDepth);

VkFormat FormatOf(Format format); // undefined when none stands for it
VkImageAspectFlags AspectsOf(Format format);

// How a buffer has texels, in blocks of so many texels to a side. Of the depth format it's the depth alone.
struct BlockLayout
{
    uint32_t bytes;
    uint32_t side;
};
BlockLayout BlockLayoutOf(Format format);

VkPrimitiveTopology TopologyOf(uint8_t topology);
VkPrimitiveTopology TopologyClassOf(uint8_t topology); // the one that a pipeline for all of its kind is made with
bool IsStrip(uint8_t topology);

VkCompareOp CompareOf(uint8_t func);
VkCullModeFlags CullOf(uint8_t cull);
VkPipelineColorBlendAttachmentState BlendOf(const BlendTarget& blend);
VkSamplerCreateInfo SamplerInfoOf(const SamplerState& state, const VkPhysicalDeviceLimits& limits);
// The count itself where the card has it for every target, or else the next one that it has, higher ones first.
uint32_t SamplesOf(uint32_t wanted, const VkPhysicalDeviceLimits& limits);

inline VkStencilOp StencilOf(uint8_t op)
{
    return op ? static_cast<VkStencilOp>(op - 1) : VK_STENCIL_OP_KEEP;
}
} // namespace render::vulkan
