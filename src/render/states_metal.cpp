#include "render/states_metal.h"

#include <algorithm>
#include <cfloat>
#include <cstring>

#include "render/d3d_values.h"

namespace render::metal
{
MTL::PixelFormat PixelFormatOf(Format format)
{
    switch (format)
    {
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
        return MTL::PixelFormatRGBA32Float;
    case DXGI_FORMAT_R32G32B32A32_UINT:
        return MTL::PixelFormatRGBA32Uint;
    case DXGI_FORMAT_R32G32B32A32_SINT:
        return MTL::PixelFormatRGBA32Sint;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return MTL::PixelFormatRGBA16Float;
    case DXGI_FORMAT_R16G16B16A16_UNORM:
        return MTL::PixelFormatRGBA16Unorm;
    case DXGI_FORMAT_R16G16B16A16_UINT:
        return MTL::PixelFormatRGBA16Uint;
    case DXGI_FORMAT_R16G16B16A16_SNORM:
        return MTL::PixelFormatRGBA16Snorm;
    case DXGI_FORMAT_R16G16B16A16_SINT:
        return MTL::PixelFormatRGBA16Sint;
    case DXGI_FORMAT_R32G32_FLOAT:
        return MTL::PixelFormatRG32Float;
    case DXGI_FORMAT_R32G32_UINT:
        return MTL::PixelFormatRG32Uint;
    case kDepthFormat:
        return MTL::PixelFormatDepth32Float_Stencil8;
    case DXGI_FORMAT_R10G10B10A2_UNORM:
        return MTL::PixelFormatRGB10A2Unorm;
    case DXGI_FORMAT_R10G10B10A2_UINT:
        return MTL::PixelFormatRGB10A2Uint;
    case DXGI_FORMAT_R11G11B10_FLOAT:
        return MTL::PixelFormatRG11B10Float;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        return MTL::PixelFormatRGBA8Unorm;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return MTL::PixelFormatRGBA8Unorm_sRGB;
    case DXGI_FORMAT_R8G8B8A8_UINT:
        return MTL::PixelFormatRGBA8Uint;
    case DXGI_FORMAT_R8G8B8A8_SNORM:
        return MTL::PixelFormatRGBA8Snorm;
    case DXGI_FORMAT_R8G8B8A8_SINT:
        return MTL::PixelFormatRGBA8Sint;
    case DXGI_FORMAT_R16G16_FLOAT:
        return MTL::PixelFormatRG16Float;
    case DXGI_FORMAT_R16G16_UNORM:
        return MTL::PixelFormatRG16Unorm;
    case DXGI_FORMAT_R16G16_UINT:
        return MTL::PixelFormatRG16Uint;
    case DXGI_FORMAT_R16G16_SNORM:
        return MTL::PixelFormatRG16Snorm;
    case DXGI_FORMAT_R16G16_SINT:
        return MTL::PixelFormatRG16Sint;
    case DXGI_FORMAT_R32_FLOAT:
        return MTL::PixelFormatR32Float;
    case DXGI_FORMAT_R32_UINT:
        return MTL::PixelFormatR32Uint;
    case DXGI_FORMAT_R32_SINT:
        return MTL::PixelFormatR32Sint;
    case DXGI_FORMAT_R8G8_UNORM:
        return MTL::PixelFormatRG8Unorm;
    case DXGI_FORMAT_R8G8_UINT:
        return MTL::PixelFormatRG8Uint;
    case DXGI_FORMAT_R8G8_SNORM:
        return MTL::PixelFormatRG8Snorm;
    case DXGI_FORMAT_R16_FLOAT:
        return MTL::PixelFormatR16Float;
    case DXGI_FORMAT_R16_UNORM:
        return MTL::PixelFormatR16Unorm;
    case DXGI_FORMAT_R16_UINT:
        return MTL::PixelFormatR16Uint;
    case DXGI_FORMAT_R8_UNORM:
        return MTL::PixelFormatR8Unorm;
    case DXGI_FORMAT_R8_UINT:
        return MTL::PixelFormatR8Uint;
    case DXGI_FORMAT_A8_UNORM:
        return MTL::PixelFormatA8Unorm;
    case DXGI_FORMAT_BC1_UNORM:
        return MTL::PixelFormatBC1_RGBA;
    case DXGI_FORMAT_BC1_UNORM_SRGB:
        return MTL::PixelFormatBC1_RGBA_sRGB;
    case DXGI_FORMAT_BC2_UNORM:
        return MTL::PixelFormatBC2_RGBA;
    case DXGI_FORMAT_BC2_UNORM_SRGB:
        return MTL::PixelFormatBC2_RGBA_sRGB;
    case DXGI_FORMAT_BC3_UNORM:
        return MTL::PixelFormatBC3_RGBA;
    case DXGI_FORMAT_BC3_UNORM_SRGB:
        return MTL::PixelFormatBC3_RGBA_sRGB;
    case DXGI_FORMAT_BC4_UNORM:
        return MTL::PixelFormatBC4_RUnorm;
    case DXGI_FORMAT_BC4_SNORM:
        return MTL::PixelFormatBC4_RSnorm;
    case DXGI_FORMAT_BC5_UNORM:
        return MTL::PixelFormatBC5_RGUnorm;
    case DXGI_FORMAT_BC5_SNORM:
        return MTL::PixelFormatBC5_RGSnorm;
    case DXGI_FORMAT_B5G6R5_UNORM:
    case DXGI_FORMAT_B5G5R5A1_UNORM:
    case DXGI_FORMAT_B4G4R4A4_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return MTL::PixelFormatBGRA8Unorm;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return MTL::PixelFormatBGRA8Unorm_sRGB;
    default:
        return MTL::PixelFormatInvalid;
    }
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

bool IsWidened(Format format)
{
    return format == DXGI_FORMAT_B5G6R5_UNORM || format == DXGI_FORMAT_B5G5R5A1_UNORM ||
           format == DXGI_FORMAT_B4G4R4A4_UNORM;
}

void WidenRow(Format format, const std::byte* from, std::byte* to, uint32_t count)
{
    struct Component
    {
        uint32_t shift;
        uint32_t bits;
    };
    static constexpr Component k565[] = {{0, 5}, {5, 6}, {11, 5}, {0, 0}};
    static constexpr Component k5551[] = {{0, 5}, {5, 5}, {10, 5}, {15, 1}};
    static constexpr Component k4444[] = {{0, 4}, {4, 4}, {8, 4}, {12, 4}};
    const Component* const components = format == DXGI_FORMAT_B5G6R5_UNORM     ? k565
                                       : format == DXGI_FORMAT_B5G5R5A1_UNORM ? k5551
                                                                              : k4444;
    for (uint32_t i = 0; i < count; ++i)
    {
        uint16_t texel = 0;
        std::memcpy(&texel, from + size_t{i} * 2, sizeof(texel));
        for (uint32_t c = 0; c < 4; ++c)
        {
            const uint32_t most = (1u << components[c].bits) - 1;
            const uint32_t value = texel >> components[c].shift & most;
            to[size_t{i} * 4 + c] = static_cast<std::byte>(most ? (value * 255 + most / 2) / most : 255);
        }
    }
}

MTL::VertexFormat VertexFormatOf(Format format, InputType type)
{
    // One of 32 bits can be any type. An element that the vertices lack is said to be such a float.
    if (format == DXGI_FORMAT_R32_FLOAT || format == DXGI_FORMAT_R32_UINT || format == DXGI_FORMAT_R32_SINT)
        return type == InputType::Float ? MTL::VertexFormatFloat
               : type == InputType::Int ? MTL::VertexFormatInt
                                        : MTL::VertexFormatUInt;
    struct Row
    {
        Format format;
        MTL::VertexFormat vertex;
        InputType type;
    };
    static constexpr Row kRows[] = {
        {DXGI_FORMAT_R32G32B32A32_FLOAT, MTL::VertexFormatFloat4, InputType::Float},
        {DXGI_FORMAT_R32G32B32_FLOAT, MTL::VertexFormatFloat3, InputType::Float},
        {DXGI_FORMAT_R32G32_FLOAT, MTL::VertexFormatFloat2, InputType::Float},
        {DXGI_FORMAT_R16G16B16A16_FLOAT, MTL::VertexFormatHalf4, InputType::Float},
        {DXGI_FORMAT_R16G16B16A16_UNORM, MTL::VertexFormatUShort4Normalized, InputType::Float},
        {DXGI_FORMAT_R16G16B16A16_SNORM, MTL::VertexFormatShort4Normalized, InputType::Float},
        {DXGI_FORMAT_R16G16B16A16_UINT, MTL::VertexFormatUShort4, InputType::Uint},
        {DXGI_FORMAT_R16G16B16A16_SINT, MTL::VertexFormatShort4, InputType::Int},
        {DXGI_FORMAT_R16G16_FLOAT, MTL::VertexFormatHalf2, InputType::Float},
        {DXGI_FORMAT_R16G16_UNORM, MTL::VertexFormatUShort2Normalized, InputType::Float},
        {DXGI_FORMAT_R16G16_SNORM, MTL::VertexFormatShort2Normalized, InputType::Float},
        {DXGI_FORMAT_R16G16_UINT, MTL::VertexFormatUShort2, InputType::Uint},
        {DXGI_FORMAT_R16G16_SINT, MTL::VertexFormatShort2, InputType::Int},
        {DXGI_FORMAT_R8G8B8A8_UNORM, MTL::VertexFormatUChar4Normalized, InputType::Float},
        {DXGI_FORMAT_R8G8B8A8_SNORM, MTL::VertexFormatChar4Normalized, InputType::Float},
        {DXGI_FORMAT_R8G8B8A8_UINT, MTL::VertexFormatUChar4, InputType::Uint},
        {DXGI_FORMAT_R8G8B8A8_SINT, MTL::VertexFormatChar4, InputType::Int},
        {DXGI_FORMAT_B8G8R8A8_UNORM, MTL::VertexFormatUChar4Normalized_BGRA, InputType::Float},
        {DXGI_FORMAT_R10G10B10A2_UNORM, MTL::VertexFormatUInt1010102Normalized, InputType::Float},
        // Metal has no whole numbers in this one, see PackedDirection in vertex.hlsli.
        {DXGI_FORMAT_R10G10B10A2_UINT, MTL::VertexFormatUInt1010102Normalized, InputType::Float},
    };
    const Row* const found = std::find_if(std::begin(kRows), std::end(kRows),
                                          [&](const Row& row) { return row.format == format && row.type == type; });
    return found == std::end(kRows) ? MTL::VertexFormatInvalid : found->vertex;
}

MTL::PrimitiveType PrimitiveOf(uint8_t topology)
{
    switch (topology)
    {
    case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST:
        return MTL::PrimitiveTypePoint;
    case D3D11_PRIMITIVE_TOPOLOGY_LINELIST:
        return MTL::PrimitiveTypeLine;
    case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP:
        return MTL::PrimitiveTypeLineStrip;
    case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:
        return MTL::PrimitiveTypeTriangleStrip;
    default:
        return MTL::PrimitiveTypeTriangle;
    }
}

MTL::CompareFunction CompareOf(uint8_t func)
{
    return func ? static_cast<MTL::CompareFunction>(MTL::CompareFunctionNever + func - D3D11_COMPARISON_NEVER)
                : MTL::CompareFunctionAlways;
}

MTL::StencilOperation StencilOf(uint8_t op)
{
    switch (op)
    {
    case D3D11_STENCIL_OP_ZERO:
        return MTL::StencilOperationZero;
    case D3D11_STENCIL_OP_REPLACE:
        return MTL::StencilOperationReplace;
    case D3D11_STENCIL_OP_INCR_SAT:
        return MTL::StencilOperationIncrementClamp;
    case D3D11_STENCIL_OP_DECR_SAT:
        return MTL::StencilOperationDecrementClamp;
    case D3D11_STENCIL_OP_INVERT:
        return MTL::StencilOperationInvert;
    case D3D11_STENCIL_OP_INCR:
        return MTL::StencilOperationIncrementWrap;
    case D3D11_STENCIL_OP_DECR:
        return MTL::StencilOperationDecrementWrap;
    default:
        return MTL::StencilOperationKeep;
    }
}

MTL::CullMode CullOf(uint8_t cull)
{
    return cull == D3D11_CULL_FRONT  ? MTL::CullModeFront
           : cull == D3D11_CULL_BACK ? MTL::CullModeBack
                                     : MTL::CullModeNone;
}

void SetBlend(MTL::RenderPipelineColorAttachmentDescriptor* target, const BlendTarget& blend)
{
    const auto factor = [](uint8_t value)
    {
        switch (value)
        {
        case D3D11_BLEND_ONE:
            return MTL::BlendFactorOne;
        case D3D11_BLEND_SRC_COLOR:
            return MTL::BlendFactorSourceColor;
        case D3D11_BLEND_INV_SRC_COLOR:
            return MTL::BlendFactorOneMinusSourceColor;
        case D3D11_BLEND_SRC_ALPHA:
            return MTL::BlendFactorSourceAlpha;
        case D3D11_BLEND_INV_SRC_ALPHA:
            return MTL::BlendFactorOneMinusSourceAlpha;
        case D3D11_BLEND_DEST_ALPHA:
            return MTL::BlendFactorDestinationAlpha;
        case D3D11_BLEND_INV_DEST_ALPHA:
            return MTL::BlendFactorOneMinusDestinationAlpha;
        case D3D11_BLEND_DEST_COLOR:
            return MTL::BlendFactorDestinationColor;
        case D3D11_BLEND_INV_DEST_COLOR:
            return MTL::BlendFactorOneMinusDestinationColor;
        case D3D11_BLEND_SRC_ALPHA_SAT:
            return MTL::BlendFactorSourceAlphaSaturated;
        case D3D11_BLEND_BLEND_FACTOR:
            return MTL::BlendFactorBlendColor;
        case D3D11_BLEND_INV_BLEND_FACTOR:
            return MTL::BlendFactorOneMinusBlendColor;
        default:
            return MTL::BlendFactorZero;
        }
    };
    const auto operation = [](uint8_t value)
    {
        return value ? static_cast<MTL::BlendOperation>(MTL::BlendOperationAdd + value - D3D11_BLEND_OP_ADD)
                     : MTL::BlendOperationAdd;
    };

    // The mask's bits are in the other order.
    MTL::ColorWriteMask mask = MTL::ColorWriteMaskNone;
    mask |= blend.writeMask & 1 ? MTL::ColorWriteMaskRed : MTL::ColorWriteMaskNone;
    mask |= blend.writeMask & 2 ? MTL::ColorWriteMaskGreen : MTL::ColorWriteMaskNone;
    mask |= blend.writeMask & 4 ? MTL::ColorWriteMaskBlue : MTL::ColorWriteMaskNone;
    mask |= blend.writeMask & 8 ? MTL::ColorWriteMaskAlpha : MTL::ColorWriteMaskNone;
    target->setWriteMask(mask);
    target->setBlendingEnabled(blend.enable != 0);
    if (!blend.enable)
        return;
    target->setSourceRGBBlendFactor(factor(blend.source));
    target->setDestinationRGBBlendFactor(factor(blend.dest));
    target->setRgbBlendOperation(operation(blend.op));
    target->setSourceAlphaBlendFactor(factor(blend.sourceAlpha));
    target->setDestinationAlphaBlendFactor(factor(blend.destAlpha));
    target->setAlphaBlendOperation(operation(blend.opAlpha));
}

void SetSampler(MTL::SamplerDescriptor* sampler, const SamplerState& state)
{
    const auto addressMode = [](uint8_t mode)
    {
        switch (mode)
        {
        case D3D11_TEXTURE_ADDRESS_MIRROR:
            return MTL::SamplerAddressModeMirrorRepeat;
        case D3D11_TEXTURE_ADDRESS_CLAMP:
            return MTL::SamplerAddressModeClampToEdge;
        case D3D11_TEXTURE_ADDRESS_BORDER:
            return MTL::SamplerAddressModeClampToBorderColor;
        case D3D11_TEXTURE_ADDRESS_MIRROR_ONCE:
            return MTL::SamplerAddressModeMirrorClampToEdge;
        default:
            return MTL::SamplerAddressModeRepeat;
        }
    };
    const uint32_t filter = state.filter;
    const auto linear = [](uint32_t type)
    { return type == D3D11_FILTER_TYPE_LINEAR ? MTL::SamplerMinMagFilterLinear : MTL::SamplerMinMagFilterNearest; };
    sampler->setMagFilter(linear(D3D11_DECODE_MAG_FILTER(filter)));
    sampler->setMinFilter(linear(D3D11_DECODE_MIN_FILTER(filter)));
    sampler->setMipFilter(D3D11_DECODE_MIP_FILTER(filter) == D3D11_FILTER_TYPE_LINEAR ? MTL::SamplerMipFilterLinear
                                                                                      : MTL::SamplerMipFilterNearest);
    sampler->setSAddressMode(addressMode(state.address[0]));
    sampler->setTAddressMode(addressMode(state.address[1]));
    sampler->setRAddressMode(addressMode(state.address[2]));
    sampler->setMaxAnisotropy(
        D3D11_DECODE_IS_ANISOTROPIC_FILTER(filter) ? std::clamp<uint32_t>(state.anisotropy, 1, 16) : 1);
    sampler->setLodMaxClamp(state.maxLevel == UINT8_MAX ? FLT_MAX : static_cast<float>(state.maxLevel));
    sampler->setBorderColor(state.border == 2   ? MTL::SamplerBorderColorOpaqueWhite
                            : state.border == 1 ? MTL::SamplerBorderColorOpaqueBlack
                                                : MTL::SamplerBorderColorTransparentBlack);
}
} // namespace render::metal
