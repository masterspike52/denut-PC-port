#include "render/vulkan_states.h"

#include <algorithm>
#include <cstdint>

#include "render/d3d_values.h"

namespace render::vulkan
{
Access AccessOf(uint32_t state)
{
    constexpr VkPipelineStageFlags2 kDepthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkPipelineStageFlags2 kConstantStages =
        VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    struct Row
    {
        uint32_t state;
        Access access;
    };
    static constexpr Row kRows[] = {
        {kSampled,
         {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT}},
        {kCopySource, {VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT}},
        {kCopyDest, {VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT}},
        {kColorTarget,
         {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
          VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT}},
        {kDepthTarget,
         {kDepthStages,
          VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT}},
        {kDepthTest, {kDepthStages, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT}},
        {kVertexOrConstant,
         {VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT | kConstantStages,
          VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_UNIFORM_READ_BIT}},
        {kIndex, {VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT}},
        {kRawRead, {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT}},
        {kRawWrite,
         {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
          VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT}},
    };
    Access all{};
    for (const Row& row : kRows)
    {
        if (!(state & row.state))
            continue;
        all.stages |= row.access.stages;
        all.access |= row.access.access;
    }
    return all;
}

VkImageLayout LayoutOf(uint32_t state, bool isDepth)
{
    if (state & kColorTarget)
        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    if (state & kDepthTarget)
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if (state & kCopyDest)
        return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    if (state & kCopySource)
        return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    if (state & (kSampled | kDepthTest))
        return isDepth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return VK_IMAGE_LAYOUT_UNDEFINED;
}

VkFormat FormatOf(Format format)
{
    switch (format)
    {
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
        return VK_FORMAT_R32G32B32A32_SFLOAT;
    case DXGI_FORMAT_R32G32B32A32_UINT:
        return VK_FORMAT_R32G32B32A32_UINT;
    case DXGI_FORMAT_R32G32B32A32_SINT:
        return VK_FORMAT_R32G32B32A32_SINT;
    case DXGI_FORMAT_R32G32B32_FLOAT:
        return VK_FORMAT_R32G32B32_SFLOAT;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case DXGI_FORMAT_R16G16B16A16_UNORM:
        return VK_FORMAT_R16G16B16A16_UNORM;
    case DXGI_FORMAT_R16G16B16A16_UINT:
        return VK_FORMAT_R16G16B16A16_UINT;
    case DXGI_FORMAT_R16G16B16A16_SNORM:
        return VK_FORMAT_R16G16B16A16_SNORM;
    case DXGI_FORMAT_R16G16B16A16_SINT:
        return VK_FORMAT_R16G16B16A16_SINT;
    case DXGI_FORMAT_R32G32_FLOAT:
        return VK_FORMAT_R32G32_SFLOAT;
    case DXGI_FORMAT_R32G32_UINT:
        return VK_FORMAT_R32G32_UINT;
    case kDepthFormat:
        return VK_FORMAT_D32_SFLOAT_S8_UINT;
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case DXGI_FORMAT_R10G10B10A2_UINT:
        return VK_FORMAT_A2B10G10R10_UINT_PACK32;
    case DXGI_FORMAT_R11G11B10_FLOAT:
        return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        return VK_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return VK_FORMAT_R8G8B8A8_SRGB;
    case DXGI_FORMAT_R8G8B8A8_UINT:
        return VK_FORMAT_R8G8B8A8_UINT;
    case DXGI_FORMAT_R8G8B8A8_SNORM:
        return VK_FORMAT_R8G8B8A8_SNORM;
    case DXGI_FORMAT_R8G8B8A8_SINT:
        return VK_FORMAT_R8G8B8A8_SINT;
    case DXGI_FORMAT_R16G16_FLOAT:
        return VK_FORMAT_R16G16_SFLOAT;
    case DXGI_FORMAT_R16G16_UNORM:
        return VK_FORMAT_R16G16_UNORM;
    case DXGI_FORMAT_R16G16_UINT:
        return VK_FORMAT_R16G16_UINT;
    case DXGI_FORMAT_R16G16_SNORM:
        return VK_FORMAT_R16G16_SNORM;
    case DXGI_FORMAT_R16G16_SINT:
        return VK_FORMAT_R16G16_SINT;
    case DXGI_FORMAT_R32_FLOAT:
        return VK_FORMAT_R32_SFLOAT;
    case DXGI_FORMAT_R32_UINT:
        return VK_FORMAT_R32_UINT;
    case DXGI_FORMAT_R32_SINT:
        return VK_FORMAT_R32_SINT;
    case DXGI_FORMAT_R8G8_UNORM:
        return VK_FORMAT_R8G8_UNORM;
    case DXGI_FORMAT_R8G8_UINT:
        return VK_FORMAT_R8G8_UINT;
    case DXGI_FORMAT_R8G8_SNORM:
        return VK_FORMAT_R8G8_SNORM;
    case DXGI_FORMAT_R16_FLOAT:
        return VK_FORMAT_R16_SFLOAT;
    case DXGI_FORMAT_R16_UNORM:
        return VK_FORMAT_R16_UNORM;
    case DXGI_FORMAT_R16_UINT:
        return VK_FORMAT_R16_UINT;
    case DXGI_FORMAT_R8_UNORM:
        return VK_FORMAT_R8_UNORM;
    case DXGI_FORMAT_R8_UINT:
        return VK_FORMAT_R8_UINT;
    case DXGI_FORMAT_A8_UNORM:
        return VK_FORMAT_A8_UNORM;
    case DXGI_FORMAT_BC1_UNORM:
        return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case DXGI_FORMAT_BC1_UNORM_SRGB:
        return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case DXGI_FORMAT_BC2_UNORM:
        return VK_FORMAT_BC2_UNORM_BLOCK;
    case DXGI_FORMAT_BC2_UNORM_SRGB:
        return VK_FORMAT_BC2_SRGB_BLOCK;
    case DXGI_FORMAT_BC3_UNORM:
        return VK_FORMAT_BC3_UNORM_BLOCK;
    case DXGI_FORMAT_BC3_UNORM_SRGB:
        return VK_FORMAT_BC3_SRGB_BLOCK;
    case DXGI_FORMAT_BC4_UNORM:
        return VK_FORMAT_BC4_UNORM_BLOCK;
    case DXGI_FORMAT_BC4_SNORM:
        return VK_FORMAT_BC4_SNORM_BLOCK;
    case DXGI_FORMAT_BC5_UNORM:
        return VK_FORMAT_BC5_UNORM_BLOCK;
    case DXGI_FORMAT_BC5_SNORM:
        return VK_FORMAT_BC5_SNORM_BLOCK;
    case DXGI_FORMAT_B5G6R5_UNORM:
        return VK_FORMAT_R5G6B5_UNORM_PACK16;
    case DXGI_FORMAT_B5G5R5A1_UNORM:
        return VK_FORMAT_A1R5G5B5_UNORM_PACK16;
    case DXGI_FORMAT_B4G4R4A4_UNORM:
        return VK_FORMAT_A4R4G4B4_UNORM_PACK16;
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return VK_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return VK_FORMAT_B8G8R8A8_SRGB;
    default:
        return VK_FORMAT_UNDEFINED;
    }
}

VkImageAspectFlags AspectsOf(Format format)
{
    return format == kDepthFormat ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
}

BlockLayout BlockLayoutOf(Format format)
{
    switch (format)
    {
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
    case DXGI_FORMAT_R32G32B32A32_UINT:
    case DXGI_FORMAT_R32G32B32A32_SINT:
        return {16, 1};
    case DXGI_FORMAT_R32G32B32_FLOAT:
        return {12, 1};
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R16G16B16A16_UINT:
    case DXGI_FORMAT_R16G16B16A16_SNORM:
    case DXGI_FORMAT_R16G16B16A16_SINT:
    case DXGI_FORMAT_R32G32_FLOAT:
    case DXGI_FORMAT_R32G32_UINT:
        return {8, 1};
    case DXGI_FORMAT_R8G8_UNORM:
    case DXGI_FORMAT_R8G8_UINT:
    case DXGI_FORMAT_R8G8_SNORM:
    case DXGI_FORMAT_R16_FLOAT:
    case DXGI_FORMAT_R16_UNORM:
    case DXGI_FORMAT_R16_UINT:
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_B4G4R4A4_UNORM:
        return {2, 1};
    case DXGI_FORMAT_R8_UNORM:
    case DXGI_FORMAT_R8_UINT:
    case DXGI_FORMAT_A8_UNORM:
        return {1, 1};
    case DXGI_FORMAT_BC1_UNORM:
    case DXGI_FORMAT_BC1_UNORM_SRGB:
    case DXGI_FORMAT_BC4_UNORM:
    case DXGI_FORMAT_BC4_SNORM:
        return {8, 4};
    case DXGI_FORMAT_BC2_UNORM:
    case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_UNORM:
    case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC5_UNORM:
    case DXGI_FORMAT_BC5_SNORM:
        return {16, 4};
    default:
        return {4, 1};
    }
}

VkPrimitiveTopology TopologyOf(uint8_t topology)
{
    switch (topology)
    {
    case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST:
        return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST:
        return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP:
        return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST_ADJ:
        return VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ:
        return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST_ADJ:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY;
    default:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}

VkPrimitiveTopology TopologyClassOf(uint8_t topology)
{
    switch (topology)
    {
    case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST:
        return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST:
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP:
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST_ADJ:
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ:
        return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    default:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
}

bool IsStrip(uint8_t topology)
{
    return topology == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP || topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP ||
           topology == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP_ADJ || topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ;
}

VkCompareOp CompareOf(uint8_t func)
{
    return func ? static_cast<VkCompareOp>(func - D3D11_COMPARISON_NEVER) : VK_COMPARE_OP_ALWAYS;
}

VkCullModeFlags CullOf(uint8_t cull)
{
    return cull == D3D11_CULL_FRONT ? VK_CULL_MODE_FRONT_BIT
           : cull == D3D11_CULL_BACK ? VK_CULL_MODE_BACK_BIT
                                     : VK_CULL_MODE_NONE;
}

VkPipelineColorBlendAttachmentState BlendOf(const BlendTarget& blend)
{
    const auto factor = [](uint8_t value)
    {
        switch (value)
        {
        case D3D11_BLEND_ONE:
            return VK_BLEND_FACTOR_ONE;
        case D3D11_BLEND_SRC_COLOR:
            return VK_BLEND_FACTOR_SRC_COLOR;
        case D3D11_BLEND_INV_SRC_COLOR:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case D3D11_BLEND_SRC_ALPHA:
            return VK_BLEND_FACTOR_SRC_ALPHA;
        case D3D11_BLEND_INV_SRC_ALPHA:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        case D3D11_BLEND_DEST_ALPHA:
            return VK_BLEND_FACTOR_DST_ALPHA;
        case D3D11_BLEND_INV_DEST_ALPHA:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
        case D3D11_BLEND_DEST_COLOR:
            return VK_BLEND_FACTOR_DST_COLOR;
        case D3D11_BLEND_INV_DEST_COLOR:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case D3D11_BLEND_SRC_ALPHA_SAT:
            return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
        case D3D11_BLEND_BLEND_FACTOR:
            return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case D3D11_BLEND_INV_BLEND_FACTOR:
            return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        default:
            return VK_BLEND_FACTOR_ZERO;
        }
    };
    const auto operation = [](uint8_t value)
    { return value ? static_cast<VkBlendOp>(value - D3D11_BLEND_OP_ADD) : VK_BLEND_OP_ADD; };

    VkPipelineColorBlendAttachmentState state{};
    state.colorWriteMask = blend.writeMask;
    if (blend.enable)
    {
        state.blendEnable = VK_TRUE;
        state.srcColorBlendFactor = factor(blend.source);
        state.dstColorBlendFactor = factor(blend.dest);
        state.colorBlendOp = operation(blend.op);
        state.srcAlphaBlendFactor = factor(blend.sourceAlpha);
        state.dstAlphaBlendFactor = factor(blend.destAlpha);
        state.alphaBlendOp = operation(blend.opAlpha);
    }
    return state;
}

uint32_t SamplesOf(uint32_t wanted, const VkPhysicalDeviceLimits& limits)
{
    const VkSampleCountFlags offered = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts &
                                       limits.sampledImageColorSampleCounts & limits.sampledImageDepthSampleCounts;
    if (wanted <= 1 || (offered & wanted))
        return std::max(wanted, 1u);
    for (uint32_t count = wanted * 2; count <= VK_SAMPLE_COUNT_64_BIT; count *= 2)
    {
        if (offered & count)
            return count;
    }
    uint32_t count = wanted / 2;
    while (count > 1 && !(offered & count))
        count /= 2;
    return count;
}

VkSamplerCreateInfo SamplerInfoOf(const SamplerState& state, const VkPhysicalDeviceLimits& limits)
{
    const auto addressMode = [](uint8_t mode)
    {
        switch (mode)
        {
        case D3D11_TEXTURE_ADDRESS_MIRROR:
            return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case D3D11_TEXTURE_ADDRESS_CLAMP:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case D3D11_TEXTURE_ADDRESS_BORDER:
            return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        case D3D11_TEXTURE_ADDRESS_MIRROR_ONCE:
            return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
        default:
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        }
    };
    const uint32_t filter = state.filter;
    const auto linear = [](uint32_t type) { return type == D3D11_FILTER_TYPE_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; };

    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = linear(D3D11_DECODE_MAG_FILTER(filter));
    info.minFilter = linear(D3D11_DECODE_MIN_FILTER(filter));
    info.mipmapMode = D3D11_DECODE_MIP_FILTER(filter) == D3D11_FILTER_TYPE_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                                                  : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = addressMode(state.address[0]);
    info.addressModeV = addressMode(state.address[1]);
    info.addressModeW = addressMode(state.address[2]);
    info.mipLodBias = std::clamp(state.bias, -limits.maxSamplerLodBias, limits.maxSamplerLodBias);
    info.anisotropyEnable = D3D11_DECODE_IS_ANISOTROPIC_FILTER(filter) ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = std::clamp(static_cast<float>(state.anisotropy), 1.0f, limits.maxSamplerAnisotropy);
    info.compareOp = VK_COMPARE_OP_NEVER;
    info.maxLod = state.maxLevel == UINT8_MAX ? VK_LOD_CLAMP_NONE : static_cast<float>(state.maxLevel);
    info.borderColor = state.border == 2   ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE
                       : state.border == 1 ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK
                                           : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    return info;
}
} // namespace render::vulkan
