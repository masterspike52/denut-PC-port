#include "render/texture_memory.h"

#include <algorithm>
#include <bit>
#include <cstring>

#include "assets/d3d_texture.h"
#include "libraries/d3d.h"
#include "platform/low_address.h"
#include "render/formats.h"

namespace render
{
namespace
{
constexpr uint32_t kBlockAlignment = 32;
constexpr uint32_t kVolumeAlignment = 4;
constexpr uint32_t kPageBytes = 4096;
constexpr uint32_t kNoMipOffset = 0xFFFFFFFF; // the mips come right after the base
constexpr uint32_t kHeaderFormatBits = 0xFF;
constexpr uint32_t kComponents = 4;

constexpr uint32_t Align(uint32_t value, uint32_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

uint32_t LevelEdge(uint32_t edge, uint32_t level)
{
    return std::max(edge >> level, 1u);
}

struct LevelLayout
{
    uint32_t rowPitch;
    uint32_t slicePitch;
    uint32_t size; // of all its slices
};

LevelLayout LayOut(const FormatInfo& format, D3DTexture::Kind kind, uint32_t width, uint32_t height, uint32_t depth,
                   uint32_t level, uint32_t basePitch)
{
    const uint32_t columns = (LevelEdge(width, level) + format.blockWidth - 1) / format.blockWidth;
    const uint32_t rows = (LevelEdge(height, level) + format.blockHeight - 1) / format.blockHeight;
    LevelLayout layout = {};
    layout.rowPitch = !level && basePitch ? basePitch : Align(columns, kBlockAlignment) * format.bytesPerBlock;
    layout.slicePitch = layout.rowPitch * Align(rows, kBlockAlignment);
    if (kind == D3DTexture::Kind::Volume)
    {
        layout.size = Align(layout.slicePitch * Align(LevelEdge(depth, level), kVolumeAlignment), kPageBytes);
        return layout;
    }
    layout.slicePitch = Align(layout.slicePitch, kPageBytes);
    layout.size = layout.slicePitch * depth;
    return layout;
}

D3DTexture::Kind KindOf(uint32_t type)
{
    switch (type)
    {
    case kTypeVolumeTexture:
        return D3DTexture::Kind::Volume;
    case kTypeCubeTexture:
        return D3DTexture::Kind::Cube;
    case kTypeArrayTexture:
        return D3DTexture::Kind::Array;
    default:
        return D3DTexture::Kind::Flat;
    }
}

uint32_t AddressOf(const uint8_t* data)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
}

const uint8_t* AtOffset(uint32_t offset)
{
    return reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(offset));
}

void SetHeaderWords(D3DTexture* texture)
{
    texture->baseAddressWord = (AddressOf(texture->data) & ~(kPageBytes - 1)) | (texture->d3dFormat & kHeaderFormatBits);
    texture->lastLevelWord = (texture->levels - 1u) << 6;
    texture->mipAddressWord = AddressOf(texture->mips) & ~(kPageBytes - 1);
}

void MoveTexture(D3DTexture* texture, uintptr_t base, uintptr_t mips)
{
    texture->data += base;
    if (texture->levels > 1)
        texture->mips += mips;
    SetHeaderWords(texture);
}
} // namespace

bool GetTextureLevel(const D3DTexture& texture, uint32_t slice, uint32_t level, TextureLevel* out)
{
    if (level >= texture.levels)
        return false;
    *out = {};
    out->width = LevelEdge(texture.width, level);
    out->height = LevelEdge(texture.height, level);
    const bool volume = texture.kind == D3DTexture::Kind::Volume;
    out->depth = volume ? LevelEdge(texture.depth, level) : 1;
    if (slice >= (volume ? out->depth : texture.depth))
        return false;

    if (!texture.d3dFormat)
    {
        uint32_t edge = 0;
        uint32_t bytes = 0;
        if (!DxgiBlock(texture.format, &edge, &bytes))
            return false;
        out->rowBytes = (out->width + edge - 1) / edge * bytes;
        out->rows = (out->height + edge - 1) / edge;
        out->rowPitch = out->rowBytes;
        out->slicePitch = volume ? out->rowBytes * out->rows : 0;
        out->data = const_cast<uint8_t*>(D3DTexture_LevelData(&texture, slice, level));
        return out->data != nullptr;
    }

    FormatInfo format = {};
    if (!GetFormatInfo(texture.d3dFormat, &format) || !texture.data)
        return false;
    uint32_t at = 0;
    for (uint32_t i = 1; i < level; ++i)
        at += LayOut(format, texture.kind, texture.width, texture.height, texture.depth, i, texture.pitch).size;
    const LevelLayout layout =
        LayOut(format, texture.kind, texture.width, texture.height, texture.depth, level, texture.pitch);
    out->rowBytes = (out->width + format.blockWidth - 1) / format.blockWidth * format.bytesPerBlock;
    out->rows = (out->height + format.blockHeight - 1) / format.blockHeight;
    out->rowPitch = layout.rowPitch;
    out->slicePitch = layout.slicePitch;
    out->data = const_cast<uint8_t*>(level ? texture.mips : texture.data) + at + size_t{layout.slicePitch} * slice;
    return true;
}

uint32_t TextureFormatOf(const D3DTexture& texture)
{
    if (texture.d3dFormat)
        return texture.d3dFormat;
    switch (texture.format)
    {
    case kDxgiR8G8B8A8Unorm:
        return 0x1A200186;
    case kDxgiR8G8Unorm:
        return 0x2D20014A;
    case kDxgiR8Unorm:
        return 0x28000102;
    case kDxgiA8Unorm:
        return 0x04900102;
    case kDxgiBc1Unorm:
        return 0x1A200152;
    case kDxgiBc2Unorm:
        return 0x1A200153;
    case kDxgiBc3Unorm:
        return 0x1A200154;
    case kDxgiBc5Unorm:
        return 0x1A200171;
    default:
        return 0x18280186;
    }
}

uint32_t TextureTypeOf(const D3DTexture& texture)
{
    switch (texture.kind)
    {
    case D3DTexture::Kind::Volume:
        return kTypeVolumeTexture;
    case D3DTexture::Kind::Cube:
        return kTypeCubeTexture;
    case D3DTexture::Kind::Array:
        return kTypeArrayTexture;
    default:
        return kTypeTexture;
    }
}

void MakeTextureHeader(uint32_t type, uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t format,
                       uint32_t baseOffset, uint32_t mipOffset, uint32_t pitch, D3DTexture* texture,
                       uint32_t* baseSize, uint32_t* mipSize)
{
    const D3DTexture::Kind kind = KindOf(type);
    const bool volume = kind == D3DTexture::Kind::Volume;
    const uint32_t most = static_cast<uint32_t>(std::bit_width(std::max({width, height, volume ? depth : 1u, 1u})));
    levels = levels ? std::min(levels, most) : most;

    FormatInfo info = {};
    uint32_t size = 0;
    uint32_t sizeOfMips = 0;
    if (GetFormatInfo(format, &info))
    {
        size = LayOut(info, kind, width, height, depth, 0, pitch).size;
        for (uint32_t level = 1; level < levels; ++level)
            sizeOfMips += LayOut(info, kind, width, height, depth, level, pitch).size;
    }
    if (baseSize)
        *baseSize = size;
    if (mipSize)
        *mipSize = sizeOfMips;
    if (!texture)
        return;

    *texture = {};
    texture->format = info.dxgi;
    texture->width = static_cast<uint16_t>(width);
    texture->height = static_cast<uint16_t>(height);
    texture->depth = static_cast<uint16_t>(depth);
    texture->kind = kind;
    texture->levels = static_cast<uint8_t>(levels);
    const uint32_t components = TextureComponents(format);
    for (uint32_t i = 0; i < kComponents; ++i)
        texture->components[i] = static_cast<uint8_t>(UnpackComponent(components, i));
    texture->size = size;
    texture->mipSize = sizeOfMips;
    texture->d3dFormat = format;
    texture->pitch = pitch ? pitch : LayOut(info, kind, width, height, depth, 0, 0).rowPitch;
    texture->data = AtOffset(baseOffset);
    if (levels > 1)
        texture->mips = AtOffset(mipOffset == kNoMipOffset ? baseOffset + size : mipOffset);
    SetHeaderWords(texture);
}
} // namespace render

using namespace render;

// 0x8225C600
void XGSetTextureHeader(uint32_t width, uint32_t height, uint32_t levels, uint32_t, uint32_t format, uint32_t,
                        uint32_t baseOffset, uint32_t mipOffset, uint32_t pitch, D3DTexture* texture,
                        uint32_t* baseSize, uint32_t* mipSize)
{
    MakeTextureHeader(kTypeTexture, width, height, 1, levels, format, baseOffset, mipOffset, pitch, texture, baseSize,
                      mipSize);
}

// 0x827E2D00
void XGSetTextureHeaderEx(uint32_t width, uint32_t height, uint32_t levels, uint32_t, uint32_t format, int32_t,
                          uint32_t, uint32_t baseOffset, uint32_t mipOffset, uint32_t pitch, D3DTexture* texture,
                          uint32_t* baseSize, uint32_t* mipSize)
{
    MakeTextureHeader(kTypeTexture, width, height, 1, levels, format, baseOffset, mipOffset, pitch, texture, baseSize,
                      mipSize);
}

// 0x827E2D78
void TextureResource_util_827E2D78(uint32_t edge, uint32_t levels, uint32_t, uint32_t format, uint32_t,
                                   uint32_t baseOffset, uint32_t mipOffset, D3DTexture* texture, uint32_t* baseSize,
                                   uint32_t* mipSize)
{
    constexpr uint32_t kFaces = 6;
    MakeTextureHeader(kTypeCubeTexture, edge, edge, kFaces, levels, format, baseOffset, mipOffset, 0, texture, baseSize,
                      mipSize);
}

// 0x827E2E48
void XGSetTextureHeaderInternal_wrapper_827E2E48(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels,
                                                 uint32_t, uint32_t format, uint32_t, uint32_t baseOffset,
                                                 uint32_t mipOffset, D3DTexture* texture, uint32_t* baseSize,
                                                 uint32_t* mipSize)
{
    MakeTextureHeader(kTypeVolumeTexture, width, height, depth, levels, format, baseOffset, mipOffset, 0, texture,
                      baseSize, mipSize);
}

// 0x827E2DE8
void XGSetTextureHeaderInternal_wrapper(uint32_t width, uint32_t height, uint32_t slices, uint32_t levels, uint32_t,
                                        uint32_t format, uint32_t, uint32_t baseOffset, uint32_t mipOffset,
                                        uint32_t pitch, D3DTexture* texture, uint32_t* baseSize, uint32_t* mipSize)
{
    MakeTextureHeader(kTypeArrayTexture, width, height, slices, levels, format, baseOffset, mipOffset, pitch, texture,
                      baseSize, mipSize);
}

// 0x821B8048 for textures; buffers have their own in assets/buffers.cpp.
void XGOffsetResourceAddress(void* resource, void* baseAddress)
{
    const auto base = reinterpret_cast<uintptr_t>(baseAddress);
    MoveTexture(static_cast<D3DTexture*>(resource), base, base);
}

// 0x821BF510
void XGOffsetBaseTextureAddress(D3DTexture* texture, uint32_t baseAddress, uint32_t mipAddress)
{
    MoveTexture(texture, reinterpret_cast<uintptr_t>(platform::LowPointer(baseAddress)),
                reinterpret_cast<uintptr_t>(platform::LowPointer(mipAddress)));
}

// 0x827E3DB0. No caller asks for the regions.
void XGGetTextureLayout(D3DTexture* texture, uint32_t* baseData, uint32_t* baseSize, void*, uint32_t*, uint32_t,
                        uint32_t* mipData, uint32_t* mipSize, void*, uint32_t*, uint32_t)
{
    if (baseData)
        *baseData = AddressOf(texture->data);
    if (baseSize)
        *baseSize = texture->size;
    if (mipData)
        *mipData = AddressOf(texture->mips);
    if (mipSize)
        *mipSize = texture->mipSize;
}

// 0x827E3558, XGGetTextureDesc
void D3DTexture_WriteLevel(D3DTexture* texture, uint32_t level, XGTextureDesc* desc)
{
    *desc = {};
    desc->resourceType = TextureTypeOf(*texture);
    desc->format = TextureFormatOf(*texture);
    TextureLevel layout = {};
    FormatInfo format = {};
    GetTextureLevel(*texture, 0, level, &layout);
    if (!GetFormatInfo(desc->format, &format))
        return;
    desc->width = layout.width;
    desc->height = layout.height;
    desc->depth = layout.depth;
    desc->rowPitch = layout.rowPitch;
    desc->slicePitch = layout.slicePitch ? layout.slicePitch : layout.rowPitch * layout.rows;
    desc->bytesPerBlock = format.bytesPerBlock;
    desc->bitsPerPixel = format.bytesPerBlock * 8 / (format.blockWidth * format.blockHeight);
    desc->widthInBlocks = (layout.width + format.blockWidth - 1) / format.blockWidth;
    desc->heightInBlocks = layout.rows;
    desc->depthInBlocks = layout.depth;
}

// 0x827E3560. There are no packed mip tails here, so it's the first level that would have been in one.
void TextureResource_util_827E3560(D3DTexture* texture, XGTextureDesc* desc)
{
    const uint32_t tail = RenderGraphInstance_MipTailBaseLevel(texture->width, texture->height, 0);
    D3DTexture_WriteLevel(texture, std::min<uint32_t>(tail, texture->levels - 1u), desc);
}

// 0x827E3D28. The levels of what would be a packed tail follow each other without gaps, as in the loaders' textures.
uint32_t TextureResource_util_827E3D28(uint32_t width, uint32_t height, uint32_t, uint32_t level, uint32_t format, bool,
                                       uint32_t border)
{
    FormatInfo info = {};
    if (!GetFormatInfo(format, &info))
        return 0;
    uint32_t offset = 0;
    for (uint32_t i = RenderGraphInstance_MipTailBaseLevel(width, height, border); i < level; ++i)
        offset += (LevelEdge(width, i) + info.blockWidth - 1) / info.blockWidth *
                  ((LevelEdge(height, i) + info.blockHeight - 1) / info.blockHeight) * info.bytesPerBlock;
    return offset;
}

// 0x827E3868
uint32_t RenderGraphInstance_MipTailBaseLevel(uint32_t width, uint32_t height, uint32_t border)
{
    constexpr int32_t kTailLog = 4; // of 16 texels, the longest shorter edge in a tail
    const uint32_t both = 2 * border;
    const auto logOf = [&](uint32_t edge) {
        return static_cast<int32_t>(edge > both + 1 ? std::bit_width(edge - both - 1) : 0) +
               static_cast<int32_t>(border);
    };
    return static_cast<uint32_t>(std::max(std::min(logOf(width), logOf(height)) - kTailLog, 0));
}

// 0x822DC370. Textures are linear here; width is in blocks.
uint32_t XGAddress2DTiledOffset(uint32_t x, uint32_t y, uint32_t width, uint32_t)
{
    return y * Align(width, kBlockAlignment) + x;
}

namespace
{
struct SurfaceRows
{
    uint8_t* dest;
    uint32_t destPitch;
    const uint8_t* source;
    uint32_t sourcePitch;
};

// Copies rect, whole blocks, to point of the other surface; both can be the same memory.
void CopyRows(const SurfaceRows& surfaces, uint32_t width, uint32_t height, const void* point, const D3DRect* rect,
              uint32_t texelPitch)
{
    int32_t at[2] = {};
    if (point)
        std::memcpy(at, point, sizeof(at));
    const D3DRect whole{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    const D3DRect& from = rect ? *rect : whole;
    const size_t bytes = size_t{static_cast<uint32_t>(from.x2 - from.x1)} * texelPitch;
    for (int32_t y = from.y1; y < from.y2; ++y)
    {
        const size_t row = static_cast<uint32_t>(at[1] + y - from.y1);
        std::memmove(surfaces.dest + row * surfaces.destPitch + size_t{static_cast<uint32_t>(at[0])} * texelPitch,
                     surfaces.source + size_t{static_cast<uint32_t>(y)} * surfaces.sourcePitch +
                         size_t{static_cast<uint32_t>(from.x1)} * texelPitch,
                     bytes);
    }
}
} // namespace

// 0x827E5428, XGUntileSurface, from a texture that isn't tiled here.
void TextureResource_util_827E5428(void* dest, uint32_t rowPitch, const void* point, const void* source, uint32_t width,
                                   uint32_t height, const D3DRect* rect, uint32_t texelPitch)
{
    CopyRows({static_cast<uint8_t*>(dest), rowPitch, static_cast<const uint8_t*>(source),
              Align(width, kBlockAlignment) * texelPitch},
             width, height, point, rect, texelPitch);
}

// 0x827E51C8, XGTileSurface, likewise.
void TextureResource_util_827E51C8(void* dest, uint32_t width, uint32_t height, const void* point, const void* source,
                                   uint32_t rowPitch, const D3DRect* rect, uint32_t texelPitch)
{
    CopyRows({static_cast<uint8_t*>(dest), Align(width, kBlockAlignment) * texelPitch,
              static_cast<const uint8_t*>(source), rowPitch},
             width, height, point, rect, texelPitch);
}

uint32_t D3DTexture_GetLevelCount(const D3DTexture* texture)
{
    return texture->levels;
}

// 0x821D76C0
void D3DTexture_GetLevelDesc(D3DTexture* texture, uint32_t level, D3DSurfaceDesc* desc)
{
    *desc = {};
    desc->format = TextureFormatOf(*texture);
    desc->type = TextureTypeOf(*texture);
    desc->width = LevelEdge(texture->width, level);
    desc->height = LevelEdge(texture->height, level);
}
