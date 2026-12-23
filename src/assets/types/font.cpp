#include "assets/record_types.h"
#include "assets/types/texture_record.h"

// A font: FontAsset in game/text.h. The packed glyph indices are read a byte at a time, so they stay bytes.
namespace assets
{
namespace
{
constexpr uint32_t kGlyphFloats = 4;
}

void VisitFont(Codec& c, uint32_t at)
{
    c.I32("firstCharacter", at);
    c.I32("lastCharacter", at + 0x04);
    c.U32("unk08", at + 0x08);
    c.F32("glyphScale", at + 0x0C);
    c.F32("lineHeight", at + 0x10);
    const uint32_t glyphs = c.U32("glyphCount", at + 0x14);
    c.U32("characterCount", at + 0x18);
    c.I32("glyphIndexBits", at + 0x1C);
    c.U32("packedBitCount", at + 0x20);
    const uint32_t packedBytes = c.U32("packedByteCount", at + 0x24);
    c.PointerU8s("packedGlyphIndices", at + 0x28, packedBytes);
    c.PointerF32s("glyphRects", at + 0x2C, glyphs * kGlyphFloats);
    c.PointerRecord("texture", at + 0x30, kTextureBytes, VisitTextureRecord);
}
} // namespace assets
