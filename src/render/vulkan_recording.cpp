#include "render/vulkan_recording.h"

#include <algorithm>
#include <cstring>

#include "render/vulkan_states.h"

namespace render::vulkan
{
void CopyImage(VkCommandBuffer commands, VkImage to, VkImage from, const ImageShape& shape)
{
    constexpr uint32_t kMostLevels = 16;
    std::array<VkImageCopy, kMostLevels> regions{};
    const uint32_t levels = std::min(shape.levels, kMostLevels);
    for (uint32_t level = 0; level < levels; ++level)
    {
        VkImageCopy& region = regions[level];
        region.srcSubresource = region.dstSubresource = {shape.aspects, level, 0, shape.layers};
        region.extent = {std::max(shape.extent.width >> level, 1u), std::max(shape.extent.height >> level, 1u),
                         std::max(shape.extent.depth >> level, 1u)};
    }
    vkCmdCopyImage(commands, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   levels, regions.data());
}

VkImageMemoryBarrier2 ImageBarrier(VkImage image, const VkImageSubresourceRange& range, uint32_t before, uint32_t after)
{
    const bool isDepth = (range.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    const Access from = AccessOf(before);
    const Access to = AccessOf(after);
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = from.stages;
    barrier.srcAccessMask = from.access;
    barrier.dstStageMask = to.stages;
    barrier.dstAccessMask = to.access;
    barrier.oldLayout = LayoutOf(before, isDepth);
    barrier.newLayout = LayoutOf(after, isDepth);
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = range;
    return barrier;
}

void AddBarriers(VkCommandBuffer commands, std::span<const VkImageMemoryBarrier2> images, const VkMemoryBarrier2* memory)
{
    if (images.empty() && !memory)
        return;
    VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    info.memoryBarrierCount = memory ? 1 : 0;
    info.pMemoryBarriers = memory;
    info.imageMemoryBarrierCount = static_cast<uint32_t>(images.size());
    info.pImageMemoryBarriers = images.data();
    vkCmdPipelineBarrier2(commands, &info);
}

void Recording::SetTargets(const Targets& targets)
{
    if (targets == m_targets)
        return;
    if (m_isRendering)
    {
        vkCmdEndRendering(m_commands);
        m_isRendering = false;
    }
    m_targets = targets;
}

// One that isn't as big as what's drawn to is left, as it'd only be cleared in part.
bool Recording::TakeClear(const TargetView& target, const VkExtent2D& area, PendingClear* taken)
{
    for (uint32_t i = 0; i < m_clearCount; ++i)
    {
        if (m_clears[i].target.view != target.view)
            continue;
        if (target.width != area.width || target.height != area.height || target.layers != 1)
            return false;
        *taken = m_clears[i];
        m_clears[i] = m_clears[--m_clearCount];
        return true;
    }
    return false;
}

void Recording::Begin()
{
    VkExtent2D area{UINT32_MAX, UINT32_MAX};
    const auto shrink = [&](const TargetView& target)
    {
        if (!target.view)
            return;
        area.width = std::min(area.width, target.width);
        area.height = std::min(area.height, target.height);
    };
    for (uint32_t i = 0; i < m_targets.count; ++i)
        shrink(m_targets.colors[i]);
    shrink(m_targets.depth);
    if (area.width == UINT32_MAX)
        area = {1, 1};

    std::array<VkRenderingAttachmentInfo, kMaxTargets> colors;
    PendingClear clear;
    for (uint32_t i = 0; i < m_targets.count; ++i)
    {
        colors[i] = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        colors[i].imageView = m_targets.colors[i].view;
        colors[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colors[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        colors[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        if (m_clearCount && TakeClear(m_targets.colors[i], area, &clear))
        {
            colors[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colors[i].clearValue = clear.value;
        }
    }
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = m_targets.depth.view;
    depth.imageLayout = m_targets.readsDepth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                             : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.storeOp = m_targets.readsDepth ? VK_ATTACHMENT_STORE_OP_NONE : VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo stencil = depth;
    if (m_clearCount && depth.imageView && TakeClear(m_targets.depth, area, &clear))
    {
        if (clear.aspects & VK_IMAGE_ASPECT_DEPTH_BIT)
            depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        if (clear.aspects & VK_IMAGE_ASPECT_STENCIL_BIT)
            stencil.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.clearValue = stencil.clearValue = clear.value;
    }
    if (m_clearCount)
        End(); // the ones of other textures
    if (m_clock)
        m_clock->BeginDraws();

    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = area;
    info.layerCount = 1;
    info.colorAttachmentCount = m_targets.count;
    info.pColorAttachments = colors.data();
    info.pDepthAttachment = depth.imageView ? &depth : nullptr;
    info.pStencilAttachment = depth.imageView ? &stencil : nullptr;
    vkCmdBeginRendering(m_commands, &info);
    m_isRendering = true;
}

void Recording::End()
{
    if (m_isRendering)
        vkCmdEndRendering(m_commands);
    m_isRendering = false;
    for (uint32_t i = 0; i < m_clearCount; ++i)
        ClearAlone(m_clears[i]);
    m_clearCount = 0;
}

void Recording::ClearAlone(const PendingClear& clear) const
{
    const bool isDepth = !(clear.aspects & VK_IMAGE_ASPECT_COLOR_BIT);
    VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    attachment.imageView = clear.target.view;
    attachment.imageLayout =
        isDepth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.clearValue = clear.value;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {clear.target.width, clear.target.height};
    info.layerCount = clear.target.layers;
    info.colorAttachmentCount = isDepth ? 0 : 1;
    info.pColorAttachments = &attachment;
    info.pDepthAttachment = clear.aspects & VK_IMAGE_ASPECT_DEPTH_BIT ? &attachment : nullptr;
    info.pStencilAttachment = clear.aspects & VK_IMAGE_ASPECT_STENCIL_BIT ? &attachment : nullptr;
    vkCmdBeginRendering(m_commands, &info);
    vkCmdEndRendering(m_commands);
}

void Recording::Clear(const TargetView& target, VkImageAspectFlags aspects, const VkClearValue& value)
{
    if (m_isRendering)
    {
        vkCmdEndRendering(m_commands);
        m_isRendering = false;
    }
    for (uint32_t i = 0; i < m_clearCount; ++i)
    {
        PendingClear& pending = m_clears[i];
        if (pending.target.view != target.view)
            continue;
        if (aspects & VK_IMAGE_ASPECT_COLOR_BIT)
            pending.value.color = value.color;
        if (aspects & VK_IMAGE_ASPECT_DEPTH_BIT)
            pending.value.depthStencil.depth = value.depthStencil.depth;
        if (aspects & VK_IMAGE_ASPECT_STENCIL_BIT)
            pending.value.depthStencil.stencil = value.depthStencil.stencil;
        pending.aspects |= aspects;
        return;
    }
    if (m_clearCount == m_clears.size())
        End();
    m_clears[m_clearCount++] = {target, aspects, value};
}

void Recording::SetRaster(const RasterState& state)
{
    const bool isFirst = !m_hasRaster;
    const RasterState before = m_raster;
    m_raster = state;
    m_hasRaster = true;
    if (isFirst || before.topology != state.topology)
        vkCmdSetPrimitiveTopology(m_commands, state.topology);
    if (isFirst || before.cutsStrips != state.cutsStrips)
        vkCmdSetPrimitiveRestartEnable(m_commands, state.cutsStrips);
    if (isFirst || before.cull != state.cull)
        vkCmdSetCullMode(m_commands, state.cull);
    if (isFirst || before.testsDepth != state.testsDepth)
        vkCmdSetDepthTestEnable(m_commands, state.testsDepth);
    if (isFirst || before.writesDepth != state.writesDepth)
        vkCmdSetDepthWriteEnable(m_commands, state.writesDepth);
    if (isFirst || before.depthCompare != state.depthCompare)
        vkCmdSetDepthCompareOp(m_commands, state.depthCompare);
    if (isFirst || before.depthBias != state.depthBias || before.slopeDepthBias != state.slopeDepthBias)
    {
        vkCmdSetDepthBiasEnable(m_commands, state.depthBias || state.slopeDepthBias != 0.0f);
        vkCmdSetDepthBias(m_commands, static_cast<float>(state.depthBias), 0.0f, state.slopeDepthBias);
    }
    if (isFirst || before.testsStencil != state.testsStencil)
        vkCmdSetStencilTestEnable(m_commands, state.testsStencil);
    if (isFirst || before.stencilReadMask != state.stencilReadMask)
        vkCmdSetStencilCompareMask(m_commands, VK_STENCIL_FACE_FRONT_AND_BACK, state.stencilReadMask);
    if (isFirst || before.stencilWriteMask != state.stencilWriteMask)
        vkCmdSetStencilWriteMask(m_commands, VK_STENCIL_FACE_FRONT_AND_BACK, state.stencilWriteMask);
    const auto setFace = [&](VkStencilFaceFlags face, const StencilFace& ops, const StencilFace& opsBefore)
    {
        if (isFirst || std::memcmp(&ops, &opsBefore, sizeof(ops)) != 0)
            vkCmdSetStencilOp(m_commands, face, StencilOf(ops.fail), StencilOf(ops.pass), StencilOf(ops.depthFail),
                              CompareOf(ops.func));
    };
    setFace(VK_STENCIL_FACE_FRONT_BIT, state.front, before.front);
    setFace(VK_STENCIL_FACE_BACK_BIT, state.back, before.back);
}
} // namespace render::vulkan
