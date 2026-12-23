#pragma once

#include <cstdint>

// The DXGI_FORMATs the game's textures are installed in.
constexpr uint32_t kDxgiR8G8B8A8Unorm = 28;
constexpr uint32_t kDxgiR8G8Unorm = 49;
constexpr uint32_t kDxgiR8Unorm = 61;
constexpr uint32_t kDxgiA8Unorm = 65;
constexpr uint32_t kDxgiBc1Unorm = 71;
constexpr uint32_t kDxgiBc2Unorm = 74;
constexpr uint32_t kDxgiBc3Unorm = 77;
constexpr uint32_t kDxgiBc5Unorm = 83;
constexpr uint32_t kDxgiB8G8R8A8Unorm = 87;

// The texels across and down one of a format's blocks, and its bytes; false for a format that isn't one of those above.
constexpr bool DxgiBlock(uint32_t format, uint32_t* texels, uint32_t* bytes)
{
    switch (format)
    {
    case kDxgiR8Unorm:
    case kDxgiA8Unorm:
        *texels = 1;
        *bytes = 1;
        return true;
    case kDxgiR8G8Unorm:
        *texels = 1;
        *bytes = 2;
        return true;
    case kDxgiR8G8B8A8Unorm:
    case kDxgiB8G8R8A8Unorm:
        *texels = 1;
        *bytes = 4;
        return true;
    case kDxgiBc1Unorm:
        *texels = 4;
        *bytes = 8;
        return true;
    case kDxgiBc2Unorm:
    case kDxgiBc3Unorm:
    case kDxgiBc5Unorm:
        *texels = 4;
        *bytes = 16;
        return true;
    default:
        return false;
    }
}

// The Xbox's D3DTexture, 0x34 bytes there. Like the Xbox's, it points at its top level and its mips apart: a streamed
// texture's come from two assets, and it's used with either of them missing.
struct D3DTexture
{
    enum class Kind : uint8_t
    {
        Flat,
        Volume,
        Cube,
        Array,
    };

    uint32_t format; // a DXGI_FORMAT
    uint16_t width;  // of level 0, loaded or not
    uint16_t height;
    uint16_t depth; // a volume's; the slices of an array, 6 for a cube, else 1
    Kind kind;
    uint8_t levels;        // level 0 counted, loaded or not
    uint8_t components[4]; // what red, green, blue and alpha read: a component of the format, 4 for 0 or 5 for 1
    uint32_t size;         // of data, in bytes
    uint32_t mipSize;      // of mips
    const uint8_t* data;   // level 0 of each slice in turn, or null
    const uint8_t* mips;   // slice by slice, all its levels from 1 on, or null

    // Set by XGSetTextureHeader and its like, whose textures are laid out as render/texture_memory.h has it and are
    // told apart by their addresses. The loaders leave both 0.
    uint32_t d3dFormat;
    uint32_t pitch; // of level 0's rows of blocks, in bytes

    uint32_t revision; // of a loader's texture: new with every change, and never the same for two (assets/revision.h)

    // Words of the Xbox's header that only code for render targets still reads, to share memory between textures.
    // The loaders leave them 0.
    uint32_t baseAddressWord; // 0x20, the one with the base address
    uint32_t lastLevelWord;   // 0x2C, the one with the last level, in bits 6 to 9
    uint32_t mipAddressWord;  // 0x30, the one with the mip address
};

// A level's rows of blocks, without gaps; null when the texture doesn't have it or it isn't loaded. For the loaders'
// textures only. In textures.cpp.
const uint8_t* D3DTexture_LevelData(const D3DTexture* texture, uint32_t slice, uint32_t level);
// Gives a texture another's levels below the first, as a streamed one's come from an asset of their own.
void D3DTexture_TakeMips(D3DTexture* texture, const D3DTexture* from);
