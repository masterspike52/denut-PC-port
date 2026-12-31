#include "game/asset_handlers.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "core/caff.h"
#include "core/memory.h"
#include "libraries/d3d.h"

// 0x82DC6350: 1 paints a texture's first level, 2 all of them. Nothing ever sets it.
static int32_t s_mipPaintMode;

namespace
{
constexpr uint32_t kTiled = 0x100; // of a D3D format
constexpr uint32_t kFormatIndex = 0x3F;
constexpr uint32_t kAddressMask = 0xFFFFF000;
constexpr uint32_t kPageSize = 4096;
constexpr uint32_t kFaces = 6;

struct MipColor
{
    uint8_t red;
    uint8_t green;
    uint8_t blue;
};
// unk_82D86338, by level
constexpr MipColor kMipColors[] = {{0xE6, 0x65, 0x7B}, {0x00, 0x00, 0xFF}, {0x00, 0xFF, 0x00},
                                   {0xFF, 0x00, 0x00}, {0x00, 0x00, 0x00}, {0xFF, 0xFF, 0xFF},
                                   {0xFF, 0xFF, 0x00}, {0x80, 0x00, 0xFF}, {0xFF, 0x80, 0x00}};

struct FormatInfo
{
    uint32_t format;
    uint32_t blockWidth;
    uint32_t blockHeight;
    uint32_t blockSize;
};
// unk_82D86380
constexpr FormatInfo kFormats[] = {
    {0x1A200186, 1, 1, 4}, {0x28280186, 1, 1, 4}, {0x1A200152, 4, 4, 8},  {0x1A200153, 4, 4, 16},
    {0x1A200153, 4, 4, 16}, {0x1A200154, 4, 4, 16}, {0x1A200154, 4, 4, 16}, {0x0800014A, 1, 1, 2},
    {0x28000102, 1, 1, 1}, {0x2D20AB4A, 1, 1, 2}, {0x28280144, 1, 1, 2},  {0x1828014F, 1, 1, 2},
    {0x18280186, 1, 1, 4}, {0x1A22ABA6, 1, 1, 16}, {0x2D22ABA5, 1, 1, 8}, {0x2DA2ABA4, 1, 1, 4},
    {0x1A22AB60, 1, 1, 8}, {0x2D22AB9F, 1, 1, 4}, {0x2DA2AB5E, 1, 1, 2},  {0x1A20015A, 1, 1, 8},
    {0x2D200199, 1, 1, 4}, {0x28000158, 1, 1, 2}, {0x1A200086, 1, 1, 4},  {0x18280086, 1, 1, 4},
    {0x28280086, 1, 1, 4}, {0x2A200086, 1, 1, 4}, {0x28280044, 1, 1, 2},  {0x28280045, 1, 1, 2},
    {0x1828004F, 1, 1, 2}, {0x2828004F, 1, 1, 2}, {0x28000002, 1, 1, 1},  {0x1A200171, 4, 4, 16},
    {0x1A20017A, 4, 4, 8}, {0x1A20017D, 4, 4, 8}, {0x1A20017B, 4, 4, 8},  {0x1A20017C, 4, 4, 8},
};

uint32_t AlignUp(uint32_t value, uint32_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

uint32_t LevelSize(uint32_t size, uint32_t level)
{
    return level ? RoundUpToPowerOfTwo(size) >> level : size;
}

uint32_t Blocks(uint32_t size, uint32_t blockSize)
{
    return AlignUp(size, blockSize) / blockSize;
}

void FillBlocks(uint8_t* data, const uint8_t* block, uint32_t blockSize, uint32_t columns, uint32_t rows,
                uint32_t rowPitch)
{
    for (uint32_t row = 0; row < rows; ++row, data += rowPitch)
    {
        for (uint32_t column = 0; column < columns; ++column)
            std::memcpy(data + column * blockSize, block, blockSize);
    }
}

// 0x82BC4D80. Fills blocks of the format, big-endian as the Xbox keeps them, with a level's colour.
void TextureResource_FillWithMipColour(uint8_t* data, uint32_t format, uint32_t columns, uint32_t rows, uint32_t rowPitch,
                            uint32_t level)
{
    const MipColor& color = kMipColors[level];
    const uint32_t red = color.red;
    const uint32_t green = color.green;
    const uint32_t blue = color.blue;
    const auto colour565HighByte = static_cast<uint8_t>((red & 0xF8) | (green >> 5));
    const auto colour565LowByte = static_cast<uint8_t>((((green >> 2) << 5) & 0xE0) | (blue >> 3));
    const auto colour555LowByte = static_cast<uint8_t>((((green >> 3) << 5) & 0xE0) | (blue >> 3));
    switch (format)
    {
    case 0x18280086:
    case 0x18280186:
    case 0x28280086:
    case 0x28280186:
    {
        const uint8_t texel[] = {0xFF, color.red, color.green, color.blue};
        FillBlocks(data, texel, sizeof(texel), columns, rows, rowPitch);
        break;
    }
    case 0x1A200086:
    case 0x1A200186:
    case 0x2A200086:
    case 0x2A200186:
    {
        const uint8_t texel[] = {0xFF, color.blue, color.green, color.red};
        FillBlocks(data, texel, sizeof(texel), columns, rows, rowPitch);
        break;
    }
    case 0x18280043:
    case 0x18280143:
    case 0x28280043:
    case 0x28280143:
    {
        const uint8_t texel[] = {static_cast<uint8_t>((((red & 0xF9) | (green >> 5)) >> 1) | 0x80), colour555LowByte};
        FillBlocks(data, texel, sizeof(texel), columns, rows, rowPitch);
        break;
    }
    case 0x28280044:
    case 0x28280144:
    {
        const uint8_t texel[] = {colour565HighByte, colour565LowByte};
        FillBlocks(data, texel, sizeof(texel), columns, rows, rowPitch);
        break;
    }
    case 0x28280045:
    case 0x28280145:
    {
        const uint8_t texel[] = {static_cast<uint8_t>((red & 0xFC) | (green >> 6)), colour555LowByte};
        FillBlocks(data, texel, sizeof(texel), columns, rows, rowPitch);
        break;
    }
    case 0x1828004F:
    case 0x1828014F:
    case 0x2828004F:
    case 0x2828014F:
    {
        const uint8_t texel[] = {0xFF, 0x06};
        FillBlocks(data, texel, sizeof(texel), columns, rows, rowPitch);
        break;
    }
    case 0x1A200152: // DXT1
    {
        const uint8_t block[8] = {colour565HighByte, colour565LowByte};
        FillBlocks(data, block, sizeof(block), columns, rows, rowPitch);
        break;
    }
    case 0x1A200153: // DXT2 and 3
    {
        const uint8_t block[16] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, colour565HighByte, colour565LowByte};
        FillBlocks(data, block, sizeof(block), columns, rows, rowPitch);
        break;
    }
    case 0x1A200154: // DXT4 and 5
    {
        const uint8_t block[16] = {0xFF, 0xFF, 0, 0, 0, 0, 0, 0, colour565HighByte, colour565LowByte};
        FillBlocks(data, block, sizeof(block), columns, rows, rowPitch);
        break;
    }
    case 0x1A20007D:
    case 0x1A20017D: // DXT3A as 1111: a nibble per texel, each channel's top bit
    {
        const uint32_t texel = 8 | (blue >> 7) << 2 | (green >> 7) << 1 | red >> 7;
        uint8_t block[8];
        std::memset(block, static_cast<int>(texel << 4 | texel), sizeof(block));
        FillBlocks(data, block, sizeof(block), columns, rows, rowPitch);
        break;
    }
    }
}

// 0x82BC56C0. A level's row pitch; the untiled formats' rows are 256-byte aligned.
uint32_t TextureResource_GetLevelRowPitch(uint32_t width, const FormatInfo* format, uint32_t level)
{
    const uint32_t levelWidth = std::max(LevelSize(width, level), 1u);
    const uint32_t pitch = AlignUp(Blocks(levelWidth, format->blockWidth), 32) * format->blockSize;
    switch (format->format)
    {
    case 0x18280043:
    case 0x1828004F:
    case 0x18280086:
    case 0x1A20007D:
    case 0x1A200086:
    case 0x28000002:
    case 0x28280043:
    case 0x28280044:
    case 0x28280045:
    case 0x2828004F:
    case 0x28280086:
    case 0x2A200086:
        return AlignUp(pitch, 256);
    default:
        return pitch;
    }
}

// 0x82BC57E8. Leaves the info alone for a format that isn't listed.
void TextureResource_FindFormatInfo(uint32_t format, FormatInfo* info)
{
    const auto* const found = std::find_if(std::begin(kFormats), std::end(kFormats),
                                           [format](const FormatInfo& entry) { return entry.format == format; });
    if (found != std::end(kFormats))
        *info = *found;
}

// 0x82BC5908. The bytes a level of one slice takes.
uint32_t TextureResource_GetLevelSliceSize(uint32_t width, uint32_t height, const FormatInfo* format, uint32_t level)
{
    const uint32_t rows = AlignUp(Blocks(LevelSize(height, level), format->blockHeight), 32);
    return AlignUp(rows * TextureResource_GetLevelRowPitch(width, format, level), kPageSize);
}

// 0x82BC5848. The bytes the levels before one take.
uint32_t TextureResource_GetLevelOffset(uint32_t width, uint32_t height, const FormatInfo* format, uint32_t level)
{
    uint32_t size = 0;
    for (uint32_t i = 0; i < level; ++i)
        size += TextureResource_GetLevelSliceSize(width, height, format, i);
    return size;
}

// What the four painters below work out alike for a texture; the small levels share the packed mip tail.
struct Painter
{
    D3DTexture* texture;
    uint32_t format;
    uint32_t width;  // the asset's
    uint32_t height;
    uint32_t mipTail; // its level
    XGTextureDesc desc;
    XGTextureDesc tailDesc;
    FormatInfo info{};
    uint32_t tailOffset = 0;

    Painter(D3DTexture* texture_, uint32_t format_, uint32_t width_, uint32_t height_)
        : texture(texture_), format(format_), width(width_), height(height_),
          mipTail(RenderGraphInstance_MipTailBaseLevel(width_, height_, 0))
    {
        D3DTexture_WriteLevel(texture, 0, &desc);
        XGGetMipTailDesc(texture, &tailDesc);
        TextureResource_FindFormatInfo(format, &info);
    }

    // The offset of the level's slice from the texture's base data, all the levels following each other.
    uint32_t SliceSize(uint32_t level) const
    {
        return TextureResource_GetLevelSliceSize(desc.width, desc.height, &info, std::min(level, mipTail));
    }

    uint32_t LevelOffset(uint32_t level) const
    {
        return TextureResource_GetLevelOffset(desc.width, desc.height, &info, std::min(level, mipTail));
    }

    void Paint(uint8_t* data, uint32_t level)
    {
        const uint32_t rows = Blocks(LevelSize(desc.height, level), info.blockHeight);
        uint32_t columns;
        uint32_t rowPitch;
        uint32_t surfaceWidth;
        uint32_t surfaceHeight;
        if (Levels(texture) > 1)
            tailOffset = XGGetMipTailLevelOffset(width, height, 1, level, format & kFormatIndex,
                                                       (format & kTiled) != 0, 0);
        if (level < mipTail)
        {
            rowPitch = TextureResource_GetLevelRowPitch(desc.width, &info, level);
            columns = rowPitch / desc.bytesPerBlock;
            surfaceWidth = columns;
            surfaceHeight = rows;
        }
        else
        {
            rowPitch = tailDesc.rowPitch;
            columns = Blocks(LevelSize(desc.width, level), info.blockWidth);
            surfaceWidth = tailDesc.widthInBlocks;
            surfaceHeight = tailDesc.heightInBlocks;
        }
        if (format & kTiled)
            XGUntileSurface(data, rowPitch, nullptr, data, surfaceWidth, surfaceHeight, nullptr,
                                          desc.bytesPerBlock);
        TextureResource_FillWithMipColour(data + tailOffset, format, columns, rows, rowPitch,
                               level % static_cast<uint32_t>(std::size(kMipColors)));
        if (format & kTiled)
            XGTileSurface(data, surfaceWidth, surfaceHeight, nullptr, data, rowPitch, nullptr,
                                          desc.bytesPerBlock);
    }

    static uint32_t Levels(const D3DTexture* texture)
    {
        return ((texture->lastLevelWord >> 6) & 0xF) + 1;
    }

    static uint32_t LevelsToPaint(const D3DTexture* texture, int32_t which)
    {
        return which == 1 ? 1 : which == 2 ? Levels(texture) : 0;
    }

    static uint8_t* BaseData(const D3DTexture* texture)
    {
        return static_cast<uint8_t*>(Caff_Pointer(texture->baseAddressWord & kAddressMask));
    }
};

// 0x82BC59A8. A 2D texture.
void TextureResource_PaintMipsOf2D(const TextureAsset* asset, int32_t which)
{
    auto* const texture = reinterpret_cast<D3DTexture*>(Caff_Pointer(asset->textureHeader));
    Painter painter(texture, asset->format, asset->width, asset->height);
    auto* const data = static_cast<uint8_t*>(Caff_Pointer(asset->baseData));
    const uint32_t levels = Painter::LevelsToPaint(texture, which);
    for (uint32_t level = 0; level < levels; ++level)
    {
        D3DLockedRect locked;
        D3DTexture_LockRect(texture, level, &locked, nullptr, 0);
        painter.Paint(data + painter.LevelOffset(level), level);
        D3DTexture_UnlockRect(texture, level);
    }
}

// 0x82BC5C28. A cube texture: each level holds its six faces.
void TextureResource_PaintMipsOfCube(const TextureAsset* asset, int32_t which)
{
    auto* const texture = reinterpret_cast<D3DTexture*>(Caff_Pointer(asset->textureHeader));
    Painter painter(texture, asset->format, asset->width, asset->height);
    uint8_t* const data = Painter::BaseData(texture);
    const uint32_t levels = Painter::LevelsToPaint(texture, which);
    for (uint32_t level = 0; level < levels; ++level)
    {
        for (uint32_t face = 0; face < kFaces; ++face)
        {
            D3DLockedRect locked;
            D3DArrayTexture_LockRect(texture, face, std::min(level, painter.mipTail), &locked, nullptr, 0);
            painter.Paint(data + kFaces * painter.LevelOffset(level) + face * painter.SliceSize(level), level);
            D3DTexture_UnlockRect(texture, level);
        }
    }
}

// 0x82BC5F30. A texture per frame.
void TextureResource_PaintMipsOfFrames(const TextureAsset* asset, int32_t which)
{
    const auto* const textures = reinterpret_cast<const uint32_t*>(Caff_Pointer(asset->textureHeader));
    const auto* const widths = reinterpret_cast<const uint32_t*>(Caff_Pointer(asset->frameWidths));
    const auto* const heights = reinterpret_cast<const uint32_t*>(Caff_Pointer(asset->frameHeights));
    for (uint32_t i = 0; i < asset->frameCount; ++i)
    {
        auto* const texture = reinterpret_cast<D3DTexture*>(Caff_Pointer(textures[i]));
        const uint32_t levels = Painter::LevelsToPaint(texture, which);
        if (!levels)
            continue;
        Painter painter(texture, asset->format, widths[i], heights[i]);
        uint8_t* const data = Painter::BaseData(texture);
        for (uint32_t level = 0; level < levels; ++level)
        {
            D3DLockedRect locked;
            D3DTexture_LockRect(texture, level, &locked, nullptr, 0);
            painter.Paint(data + painter.LevelOffset(level), level);
            D3DTexture_UnlockRect(texture, level);
        }
    }
}

// 0x82BC6208. An array texture: each level holds its slices.
void TextureResource_PaintMipsOfArray(const TextureAsset* asset, int32_t which)
{
    auto* const texture = reinterpret_cast<D3DTexture*>(Caff_Pointer(asset->textureHeader));
    Painter painter(texture, asset->format, asset->width, asset->height);
    uint8_t* const data = Painter::BaseData(texture);
    const uint32_t levels = Painter::LevelsToPaint(texture, which);
    for (uint32_t level = 0; level < levels; ++level)
    {
        for (uint32_t slice = 0; slice < asset->frameCount; ++slice)
            painter.Paint(data + asset->frameCount * painter.LevelOffset(level) + slice * painter.SliceSize(level), level);
    }
}
} // namespace

// 0x82BC5988
int32_t TextureResource_GetMipPaintMode()
{
    return s_mipPaintMode;
}

// 0x82BC64F8. Volume textures aren't painted.
void TextureResource_PaintMips(const TextureAsset* asset, int32_t which)
{
    switch (asset->kind)
    {
    case 0:
        TextureResource_PaintMipsOf2D(asset, which);
        break;
    case 2:
        TextureResource_PaintMipsOfCube(asset, which);
        break;
    case 4:
        TextureResource_PaintMipsOfFrames(asset, which);
        break;
    case 5:
        TextureResource_PaintMipsOfArray(asset, which);
        break;
    }
}
