#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "render/backend.h"
#include "render/card_clock.h"
#include "render/vulkan_api.h"

namespace render::vulkan
{
// A texture that's drawn to: its most detailed level.
struct TargetView
{
    VkImageView view = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t layers = 0;
    uint32_t unused = 0;

    bool operator==(const TargetView&) const = default;
};

struct Targets
{
    std::array<TargetView, kMaxTargets> colors{};
    TargetView depth;
    uint32_t count = 0;        // of colors, with the missing ones between them
    uint32_t readsDepth = 0;   // it's only tested, as a shader reads it too

    bool operator==(const Targets&) const = default;
};

// What a pipeline leaves open.
struct RasterState
{
    VkPrimitiveTopology topology;
    VkCullModeFlags cull;
    VkCompareOp depthCompare;
    int32_t depthBias;
    float slopeDepthBias;
    uint8_t cutsStrips;
    uint8_t testsDepth;
    uint8_t writesDepth;
    uint8_t testsStencil;
    uint8_t stencilReadMask;
    uint8_t stencilWriteMask;
    uint8_t unused[2];
    StencilFace front;
    StencilFace back;
};

// All levels and layers of an image.
struct ImageShape
{
    VkExtent3D extent;
    uint32_t levels;
    uint32_t layers;
    VkImageAspectFlags aspects;
};
void CopyImage(VkCommandBuffer commands, VkImage to, VkImage from, const ImageShape& shape);

VkImageMemoryBarrier2 ImageBarrier(VkImage image, const VkImageSubresourceRange& range, uint32_t before, uint32_t after);
void AddBarriers(VkCommandBuffer commands, std::span<const VkImageMemoryBarrier2> images, const VkMemoryBarrier2* memory);

// A command buffer while it's being filled. Rendering is only begun once something is drawn, and a clear waits for that
// too, as it costs least together with it.
class Recording
{
public:
    explicit Recording(VkCommandBuffer commands, ListClock* clock = nullptr) : m_commands(commands), m_clock(clock) {}

    // For what goes outside of rendering, which is ended and goes on with the next draw.
    VkCommandBuffer Apart()
    {
        if (m_isRendering || m_clearCount)
            End();
        if (m_clock)
            m_clock->EndDraws();
        return m_commands;
    }
    // For what changes nothing but the state of the draws.
    VkCommandBuffer State() const { return m_commands; }
    // For a draw into the targets.
    VkCommandBuffer Drawing()
    {
        if (!m_isRendering)
            Begin();
        return m_commands;
    }

    void SetTargets(const Targets& targets);
    void SetRaster(const RasterState& state);
    void Clear(const TargetView& target, VkImageAspectFlags aspects, const VkClearValue& value);

private:
    struct PendingClear
    {
        TargetView target;
        VkImageAspectFlags aspects;
        VkClearValue value;
    };

    void Begin();
    void End();
    bool TakeClear(const TargetView& target, const VkExtent2D& area, PendingClear* taken);
    void ClearAlone(const PendingClear& clear) const;

    VkCommandBuffer m_commands;
    ListClock* m_clock; // or null
    Targets m_targets;
    bool m_isRendering = false;
    bool m_hasRaster = false;
    RasterState m_raster{};
    std::array<PendingClear, kMaxTargets + 1> m_clears;
    uint32_t m_clearCount = 0;
};
} // namespace render::vulkan
