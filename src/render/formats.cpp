#include "render/formats.h"

namespace render
{
namespace
{
constexpr uint32_t kGpuFormatMask = 0x3F;
constexpr uint32_t kSignedX = 1; // of the four 2-bit fields from bit 9
constexpr uint32_t kDepth24 = 22;
constexpr uint32_t kDepth24Float = 23;

// The DXGI_FORMATs used here that assets/d3d_texture.h doesn't have.
constexpr uint32_t kR32G32B32A32Float = 2;
constexpr uint32_t kR32G32B32Float = 6;
constexpr uint32_t kR16G16B16A16Float = 10;
constexpr uint32_t kR16G16B16A16Unorm = 11;
constexpr uint32_t kR16G16B16A16Uint = 12;
constexpr uint32_t kR16G16B16A16Snorm = 13;
constexpr uint32_t kR16G16B16A16Sint = 14;
constexpr uint32_t kR32G32Float = 16;
constexpr uint32_t kR10G10B10A2Unorm = 24;
constexpr uint32_t kR10G10B10A2Uint = 25;
constexpr uint32_t kR8G8B8A8Unorm = 28;
constexpr uint32_t kR8G8B8A8Uint = 30;
constexpr uint32_t kR8G8B8A8Snorm = 31;
constexpr uint32_t kR8G8B8A8Sint = 32;
constexpr uint32_t kR16G16Float = 34;
constexpr uint32_t kR16G16Unorm = 35;
constexpr uint32_t kR16G16Uint = 36;
constexpr uint32_t kR16G16Snorm = 37;
constexpr uint32_t kR16G16Sint = 38;
constexpr uint32_t kR32Float = 41;
constexpr uint32_t kR32Uint = 42;
constexpr uint32_t kR8G8Unorm = 49;
constexpr uint32_t kR8G8Snorm = 51;
constexpr uint32_t kR16Float = 54;
constexpr uint32_t kR16Unorm = 56;
constexpr uint32_t kR8Unorm = 61;
constexpr uint32_t kBc1Unorm = 71;
constexpr uint32_t kBc2Unorm = 74;
constexpr uint32_t kBc3Unorm = 77;
constexpr uint32_t kBc4Unorm = 80;
constexpr uint32_t kBc5Unorm = 83;
constexpr uint32_t kB5G6R5Unorm = 85;
constexpr uint32_t kB5G5R5A1Unorm = 86;
constexpr uint32_t kB8G8R8A8Unorm = 87;
constexpr uint32_t kB4G4R4A4Unorm = 115;

constexpr uint32_t kComponentZero = 4;
constexpr uint32_t kComponentsSet = 1u << 31; // so that four reds aren't the 0 that means the texture's own
constexpr uint32_t kOwnComponents = 0 | 1 << 3 | 2 << 6 | 3 << 9;
} // namespace

bool GetFormatInfo(uint32_t d3dFormat, FormatInfo* info)
{
    const bool isSigned = ((d3dFormat >> 9) & 3) == kSignedX;
    switch (d3dFormat & kGpuFormatMask)
    {
    case 2:
        *info = {kR8Unorm, 1, 1, 1, false};
        return true;
    case 3:
        *info = {kB5G5R5A1Unorm, 2, 1, 1, true};
        return true;
    case 4:
        *info = {kB5G6R5Unorm, 2, 1, 1, true};
        return true;
    case 6:
        *info = {kB8G8R8A8Unorm, 4, 1, 1, true};
        return true;
    case 7:
        *info = {kR10G10B10A2Unorm, 4, 1, 1, false};
        return true;
    case 10:
        *info = {isSigned ? kR8G8Snorm : kR8G8Unorm, 2, 1, 1, false};
        return true;
    case 15:
        *info = {kB4G4R4A4Unorm, 2, 1, 1, true};
        return true;
    case 18:
        *info = {kBc1Unorm, 8, 4, 4, false};
        return true;
    case 19:
        *info = {kBc2Unorm, 16, 4, 4, false};
        return true;
    case 20:
        *info = {kBc3Unorm, 16, 4, 4, false};
        return true;
    case kDepth24:
    case kDepth24Float:
    case 36:
        *info = {kR32Float, 4, 1, 1, false};
        return true;
    case 24:
        *info = {kR16Unorm, 2, 1, 1, false};
        return true;
    case 25:
        *info = {isSigned ? kR16G16Snorm : kR16G16Unorm, 4, 1, 1, false};
        return true;
    case 26:
        *info = {isSigned ? kR16G16B16A16Snorm : kR16G16B16A16Unorm, 8, 1, 1, false};
        return true;
    case 30:
        *info = {kR16Float, 2, 1, 1, false};
        return true;
    case 31:
        *info = {kR16G16Float, 4, 1, 1, false};
        return true;
    case 32:
    case 63: // four bytes a texel in the Xbox's EDRAM only
        *info = {kR16G16B16A16Float, 8, 1, 1, false};
        return true;
    case 37:
        *info = {kR32G32Float, 8, 1, 1, false};
        return true;
    case 38:
        *info = {kR32G32B32A32Float, 16, 1, 1, false};
        return true;
    case 49:
        *info = {kBc5Unorm, 16, 4, 4, false};
        return true;
    case 59:
        *info = {kBc4Unorm, 8, 4, 4, false};
        return true;
    default:
        return false;
    }
}

bool IsDepthFormat(uint32_t d3dFormat)
{
    const uint32_t format = d3dFormat & kGpuFormatMask;
    return format == kDepth24 || format == kDepth24Float;
}

bool IsFloatDepthFormat(uint32_t d3dFormat)
{
    return (d3dFormat & kGpuFormatMask) == kDepth24Float;
}

uint32_t TargetFormat(uint32_t d3dFormat)
{
    FormatInfo info = {};
    if (IsDepthFormat(d3dFormat) || !GetFormatInfo(d3dFormat, &info) || info.blockWidth != 1)
        return 0;
    return info.dxgi;
}

uint32_t PackComponents(uint32_t x, uint32_t y, uint32_t z, uint32_t w)
{
    const uint32_t packed = x | (y << 3) | (z << 6) | (w << 9);
    return packed == kOwnComponents ? 0 : kComponentsSet | packed;
}

uint32_t UnpackComponent(uint32_t packed, uint32_t place)
{
    return packed ? packed >> (3 * place) & 7 : place;
}

uint32_t TextureComponents(uint32_t d3dFormat)
{
    constexpr uint32_t kSwapped[4] = {2, 1, 0, 3};
    FormatInfo info = {};
    const bool swizzled = GetFormatInfo(d3dFormat, &info) && info.swizzled;
    uint32_t components[4];
    for (uint32_t i = 0; i < 4; ++i)
    {
        components[i] = (d3dFormat >> (18 + 3 * i)) & 7;
        if (swizzled && components[i] < kComponentZero)
            components[i] = kSwapped[components[i]];
        // The Xbox reads the depth in all four, and the game's shaders use the first, the third and the last.
        if (IsDepthFormat(d3dFormat) && components[i] < kComponentZero)
            components[i] = 0;
    }
    return PackComponents(components[0], components[1], components[2], components[3]);
}

uint32_t VertexFormat(uint32_t declType)
{
    const bool isSigned = (declType & 0x100) != 0;
    const bool integer = (declType & 0x200) != 0;
    const bool blueFirst = ((declType >> 10) & 7) == 2;
    switch (declType & kGpuFormatMask)
    {
    case 6:
        if (blueFirst)
            return kB8G8R8A8Unorm;
        if (integer)
            return isSigned ? kR8G8B8A8Sint : kR8G8B8A8Uint;
        return isSigned ? kR8G8B8A8Snorm : kR8G8B8A8Unorm;
    case 7:
        if (integer)
            return 0;
        return isSigned ? kR10G10B10A2Uint : kR10G10B10A2Unorm;
    case 17:
        return isSigned && !integer ? kR32Uint : 0;
    case 25:
        if (integer)
            return isSigned ? kR16G16Sint : kR16G16Uint;
        return isSigned ? kR16G16Snorm : kR16G16Unorm;
    case 26:
        if (integer)
            return isSigned ? kR16G16B16A16Sint : kR16G16B16A16Uint;
        return isSigned ? kR16G16B16A16Snorm : kR16G16B16A16Unorm;
    case 31:
        return kR16G16Float;
    case 32:
        return kR16G16B16A16Float;
    case 36:
        return kR32Float;
    case 37:
        return kR32G32Float;
    case 38:
        return kR32G32B32A32Float;
    case 57:
        return kR32G32B32Float;
    default:
        return 0;
    }
}
} // namespace render
