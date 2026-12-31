#pragma once

#include <cstdint>

#include "assets/codec.h"

// A texture: TextureAsset in game/asset_handlers.h, with its pixels in DDS files beside it. The game's side leaves
// room for its headers (assets/d3d_texture.h), and assets/textures.h fills in those and the pixels' addresses.
namespace assets
{
constexpr uint32_t kTextureBytes = 0x54;
constexpr uint32_t kTextureFlatKind = 0;
constexpr uint32_t kTextureCubeKind = 2;
constexpr uint32_t kTextureAnimatedKind = 4;
constexpr uint32_t kTextureArrayKind = 5;
constexpr uint32_t kTextureHeaderBytes = 0x40; // the port's D3DTexture; the Xbox's has 0x34, all zero in the files
constexpr uint32_t kTextureHeaderSlotBytes = 4;

inline void VisitTextureHeaderPointer(Codec& c, const char* name, uint32_t slot)
{
    const uint32_t header = c.BeginPointer(name, slot, kTextureHeaderBytes);
    if (header == 0)
        return;
    c.BeginRecord(name);
    c.EndRecord();
}

// One of a kind 4 texture's headers.
inline void VisitTextureHeader(Codec& c, uint32_t at)
{
    VisitTextureHeaderPointer(c, "header", at);
}

// TextureAsset, kTextureBytes for kind 4 and less for the others. Its offsets into the pixels are kept as the file has
// them: 0 for one that's relocated, and 0xFFFFFFFF for mips that follow the top level.
inline void VisitTextureRecord(Codec& c, uint32_t at)
{
    c.Text("typeName", at, 0x08);
    c.Text("version", at + 0x08, 0x10);
    c.U32("format", at + 0x18);
    const uint32_t kind = c.U32("kind", at + 0x1C);
    if (kind != kTextureFlatKind && kind != kTextureCubeKind && kind != kTextureAnimatedKind && kind != kTextureArrayKind)
        c.Fail("a texture kind that no asset had");
    c.U16("width", at + 0x24);
    c.U16("height", at + 0x26);
    c.U32("baseData", at + 0x28);
    c.U32("mipData", at + 0x2C);
    c.U8("levelCount", at + 0x30);
    const uint32_t frames = c.U32("frameCount", at + 0x38);
    if (kind != kTextureAnimatedKind)
    {
        VisitTextureHeaderPointer(c, "textureHeader", at + 0x34);
        return;
    }
    c.PointerList("textureHeader", at + 0x34, frames, kTextureHeaderSlotBytes, VisitTextureHeader);
    c.PointerU32s("frameBaseData", at + 0x3C, frames);
    c.PointerU32s("frameMipData", at + 0x40, frames);
    c.PointerU32s("frameWidths", at + 0x44, frames);
    c.PointerU32s("frameHeights", at + 0x48, frames);
    c.PointerU32s("frameLevelCounts", at + 0x4C, frames);
    c.U8("framesPerSecond", at + 0x50);
}
} // namespace assets
