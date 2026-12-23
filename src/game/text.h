#pragma once

#include <cstdint>

// A loaded font asset: a glyph for each character from firstCharacter to lastCharacter.
struct FontAsset
{
    int32_t firstCharacter; // 0x00, the first character
    int32_t lastCharacter;  // 0x04, the last character
    uint8_t unk08[4];
    float glyphScale; // 0x0C, scales a glyph's texture rectangle into its size
    float lineHeight; // 0x10, the size of a character without a glyph; half is the default style's unk24 and unk28
    uint32_t glyphCount;     // 0x14, the glyph count
    uint32_t characterCount; // 0x18, the character count
    int32_t glyphIndexBits; // 0x1C, the bits in each packed glyph index
    uint32_t packedBitCount;     // 0x20, the bits of all the packed glyph indices
    uint32_t packedByteCount;    // 0x24, their bytes
    uint32_t packedGlyphIndices; // 0x28, the packed glyph indices, read little-endian
    uint32_t glyphRects;         // 0x2C, the glyphs' texture rectangles, four floats each
    uint32_t texture;            // 0x30, its texture
};

// 24 bytes: a character's size and texture rectangle, as Text_MeasureGlyphs works them out.
struct FontCharacter // 0x82DEFD10
{
    float width;  // 0x00, the width
    float height; // 0x04, the height
    float uvMin[2]; // 0x08, the rectangle's first corner
    float uvMax[2]; // 0x10, its second corner
};

// 12 bytes; a zero first word ends a table.
struct CharPairOffset
{
    uint16_t pairAndOffset[6]; // 0x00
};

struct CharPairTable
{
    uint32_t count;
    const CharPairOffset* entries;
};

// 0x82DEFC70, 48 bytes; the text style Text_InitFonts sets up.
struct TextStyle
{
    int32_t font;   // 0x00, the font
    int32_t unk04;  // set by Text_ResetStyle, cleared by Game_RenderFrame_helper_822EC428
    int32_t colour; // 0x08, the RGBA colour
    float scaleX;   // 0x0C, the scale across
    float scaleY;   // 0x10, the scale down
    int32_t unk14;
    float angle;         // 0x18, the angle; Render_EmitColoredQuad ignores it
    float lineSpacing;   // 0x1C, added to the font's line height
    float letterSpacing; // 0x20, added to each character's advance
    float unk24;
    float unk28;
    float wrapWidth;   // 0x2C, the wrap width; at 0 the text doesn't wrap
};

extern TextStyle g_textStyle;
extern FontAsset* g_fonts[2]; // the large and small fonts of the language's set
extern FontCharacter* g_fontCharacters[2]; // their characters, from the first
extern int32_t g_languageHasOwnFonts;       // set for languages 8 to 11, which have their own font sets
extern CharPairTable g_charPairTables[2]; // what Text_ApplyCharPairOffset looks up; both are empty

extern const int32_t g_asciiTextFonts[2]; // the font g_asciiTextState[0] picks

// What the ASCII text and the diagonal banner draw with.
extern int32_t g_asciiTextState[2];   // [0] picks the font, [1] is set while the banner draws
extern uint32_t g_asciiTextColour;    // the RGBA colour
extern float g_asciiTextScale;        // the scale
extern int32_t g_bannerShadowOffsetX; // the banner shadow's offset; nothing sets it
extern int32_t g_bannerShadowOffsetY;
extern uint32_t g_bannerShadowColour;   // the banner shadow's colour

struct TextureRecord;

uint32_t FontAsset_GlyphIndex(const FontAsset* font, uint16_t character); // 0x822D6578
void Text_InitFonts();                                                   // 0x822E1150
void Text_MeasureGlyphs();                                               // 0x822E16F8
// Begins the 2D drawing and resets the style, with the screen-space projection in vertex constants 0 to 3.
void Text_ResetStyle(); // 0x822E12C8
// Ends the 2D drawing and resets the style.
void Game_RenderFrame_helper_822EC428(); // 0x822EC428
// A space: the width of 'r', by scale or the style's.
float Game_shared_822E1558(int32_t font, float scale); // 0x822E1558
// The widest line; spaces before a line's first character don't count.
float Text_MeasureWidth(const char16_t* text, int32_t font, float scale); // 0x822E13F0
// Up to a space or line break; at the text's end the style's spacing comes off once.
float Text_MeasureWord(const char16_t* text, int32_t font); // 0x822E14C0
float Text_GetCharAdvance(int32_t font, uint16_t character, uint16_t previous, float scale); // 0x822E1600
void Text_ApplyCharPairOffset(int32_t font, uint16_t previous, uint16_t character, const float* scales, float* x,
                              float* y); // 0x822E1E68
// A quad of four vertices from position to position + 2 * size; without vertices it begins and ends its own.
void Render_EmitColoredQuad(const float* position, const float* size, float angle, const float* uvMin,
                            const float* uvMax, uint32_t color, uint8_t** vertices); // 0x822DEB40
void Text_EmitGlyphQuad(const TextureRecord* texture, const float* position, const float* scales, const float* uvMin,
                        const float* uvMax, float angle, uint32_t color, uint8_t** vertices); // 0x822DE378
void Text_DrawGlyph(uint16_t character, int32_t font, float height, const float* scales, float* x, float* y,
                    uint16_t previous, const TextureRecord* texture, uint8_t** vertices); // 0x822E1D48
void Text_DrawLine(const char16_t* start, const char16_t* end, float* x, float* y, float spaceWidth,
                   const float* scales, int32_t font, float height, const TextureRecord* texture); // 0x822E1BF8
void Text_DrawString(const char16_t* text, float* x, float* y); // 0x822E1898
// Draws up to 63 characters a line, then moves down a line at each line break.
void Text_DrawAsciiLines(const char* text, int32_t* x, int32_t* y); // 0x822EC4E8
int32_t Text_MeasureAsciiString(const char* text);                  // 0x822EC708
// The text across the screen's diagonal, a character at a time over a shadow.
void Text_DrawDiagonalBanner(const char* text); // 0x822ECD28
