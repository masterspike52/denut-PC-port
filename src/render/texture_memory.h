#pragma once

#include <cstdint>

struct D3DTexture;

// How textures lie in the game's memory. The loaders' have no gaps. Those from XGSetTextureHeader are linear, but with
// the Xbox's sizes: rows of blocks go to a multiple of 32, there are a multiple of 32, and levels take whole 4 KB pages.
namespace render
{
struct TextureLevel
{
    uint8_t* data; // the slice's first row
    uint32_t rowPitch;
    uint32_t slicePitch; // to the level's next slice, except in a loader's array or cube, where 0
    uint32_t rowBytes;   // of blocks that are used
    uint32_t rows;       // of blocks
    uint32_t width;      // in texels
    uint32_t height;
    uint32_t depth;
};

// False when the texture doesn't have the level or it isn't loaded.
bool GetTextureLevel(const D3DTexture& texture, uint32_t slice, uint32_t level, TextureLevel* out);

// The D3DFORMAT of a texture, whoever made it.
uint32_t TextureFormatOf(const D3DTexture& texture);

// D3DRESOURCETYPEs.
constexpr uint32_t kTypeTexture = 3;
constexpr uint32_t kTypeVolumeTexture = 17;
constexpr uint32_t kTypeCubeTexture = 18;
constexpr uint32_t kTypeArrayTexture = 19;
uint32_t TextureTypeOf(const D3DTexture& texture);

// Fills in a header like XGSetTextureHeader. type is a D3DRESOURCETYPE, depth a volume's or an array's slices, and
// levels 0 for all there can be; texture and the sizes can be null.
void MakeTextureHeader(uint32_t type, uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t format,
                       uint32_t baseOffset, uint32_t mipOffset, uint32_t pitch, D3DTexture* texture,
                       uint32_t* baseSize, uint32_t* mipSize);
} // namespace render
