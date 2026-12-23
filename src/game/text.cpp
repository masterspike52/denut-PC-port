#include "game/text.h"

#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/math.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/frontend.h"
#include "game/level_shapes.h"
#include "game/localization.h"
#include "game/render_frame.h"
#include "libraries/d3d.h"

TextStyle g_textStyle;                      // 0x82DEFC70
FontAsset* g_fonts[2];                      // 0x82DEFD08
FontCharacter* g_fontCharacters[2];         // 0x82DEFD10
int32_t g_languageHasOwnFonts;              // 0x82DEFD18
CharPairTable g_charPairTables[2];          // 0x82DEFD1C
const int32_t g_asciiTextFonts[2] = {0, 1}; // 0x82DA287C
int32_t g_asciiTextState[2];                // 0x82DF08FC
uint32_t g_asciiTextColour;                 // 0x82DF0908
float g_asciiTextScale;                     // 0x82DF0910
int32_t g_bannerShadowOffsetX;              // 0x82DF0914
int32_t g_bannerShadowOffsetY;              // 0x82DF0918
uint32_t g_bannerShadowColour;              // 0x82DF091C

namespace
{
constexpr uint32_t kQuadList = 13;
constexpr float kNoWrap = -1.0f;              // flt_820FF2E8
constexpr float kBannerTurn = 2.0943952f;     // flt_82109CD8, 2 pi / 3
constexpr float kBannerAngle = -0.52359879f;  // flt_82109CD0, -pi / 6

// The character's entry in the font's tables; one outside the font takes the first.
int32_t CharIndex(const FontAsset* font, uint16_t character)
{
    return character >= font->firstCharacter && character <= font->lastCharacter ? character - font->firstCharacter : 0;
}

const TextureRecord* FontTexture(const FontAsset* font)
{
    return reinterpret_cast<const TextureRecord*>(Caff_Pointer(font->texture));
}

// The style fields Text_ResetStyle and Game_RenderFrame_helper_822EC428 both put back.
void ResetStyleFields()
{
    TextStyle& style = g_textStyle;
    style.scaleX = 1.0f;
    style.scaleY = 1.0f;
    style.colour = -1;
    style.unk24 = g_fonts[0]->lineHeight * 0.5f;
    style.unk28 = g_fonts[0]->lineHeight * 0.5f;
    style.angle = 0.0f;
    style.letterSpacing = 2.0f;
    style.wrapWidth = 0.0f;
    style.lineSpacing = 0.0f;
}

// MultiByteToWideChar (XAPI) with code page 0: each byte widened, up to its terminator.
void WidenLine(const char* line, char16_t* wide)
{
    do
        *wide++ = static_cast<unsigned char>(*line);
    while (*line++);
}
// 0x82112090: one terminator entry, which both tables at 0x82DA2874 point at.
const CharPairOffset kNoCharPairOffsets[1] = {};
const CharPairOffset* const kCharPairOffsets[2] = {kNoCharPairOffsets, kNoCharPairOffsets};

// The font set each language uses.
FontPair* LanguageFonts(int32_t language)
{
    if (language == 8)
        return g_uiFontSets[3];
    if (language == 9 || language == 10)
        return g_uiFontSets[1];
    if (language == 11)
        return g_uiFontSets[2];
    return g_uiFontSets[0];
}
// A glyph's texture rectangle: two corners.
const float* GlyphRect(const FontAsset* font, uint32_t glyph)
{
    return reinterpret_cast<const float*>(Caff_Pointer(font->glyphRects)) + glyph * 4;
}

bool HasGlyph(const FontAsset* font, uint16_t character)
{
    return character && font->firstCharacter <= character && font->lastCharacter >= character;
}
} // namespace

// 0x822D6578. The indices are packed glyphIndexBits bits each, from the font's first character.
uint32_t FontAsset_GlyphIndex(const FontAsset* font, uint16_t character)
{
    const int32_t bits = font->glyphIndexBits;
    const int32_t bitOffset = (character - font->firstCharacter) * bits;
    const int32_t shift = bitOffset % 8;
    uint32_t mask = 0;
    for (int32_t i = 0; i < bits; ++i)
        mask |= 1u << i;

    const uint8_t* packed = Caff_Pointer(font->packedGlyphIndices) + bitOffset / 8;
    const uint32_t word = packed[0] | packed[1] << 8 | packed[2] << 16 | static_cast<uint32_t>(packed[3]) << 24;
    return ((mask << shift) & word) >> shift;
}

// 0x822E16F8. A character without a glyph takes the font's lineHeight for both sizes.
void Text_MeasureGlyphs()
{
    for (int font = 0; font < 2; ++font)
    {
        const FontAsset* asset = g_fonts[font];
        const int32_t count = asset->lastCharacter - asset->firstCharacter + 1;
        g_fontCharacters[font] = static_cast<FontCharacter*>(Mem_Alloc(sizeof(FontCharacter) * count));
        int32_t character = asset->firstCharacter;
        for (int32_t i = 0; i < count; ++i, ++character)
        {
            const auto c = static_cast<uint16_t>(character);
            FontCharacter* entry = &g_fontCharacters[font][i];
            if (HasGlyph(asset, c))
            {
                const float* rect = GlyphRect(asset, FontAsset_GlyphIndex(asset, c));
                entry->width = (rect[2] - rect[0]) * asset->glyphScale;
            }
            else
            {
                entry->width = asset->lineHeight;
            }
            if (HasGlyph(asset, c))
            {
                const float* rect = GlyphRect(asset, FontAsset_GlyphIndex(asset, c));
                entry->height = (rect[3] - rect[1]) * asset->glyphScale;
            }
            else
            {
                entry->height = asset->lineHeight;
            }

            const float* rect = GlyphRect(asset, FontAsset_GlyphIndex(asset, c));
            entry->uvMin[0] = rect[0];
            entry->uvMin[1] = rect[1];
            entry->uvMax[0] = rect[2];
            entry->uvMax[1] = rect[3];
        }
    }
}

// 0x822E1150
void Text_InitFonts()
{
    const int32_t language = g_languageIndex;
    g_languageHasOwnFonts = language >= 8 && language <= 11;
    FontPair* fonts = LanguageFonts(language);
    g_fonts[0] = static_cast<FontAsset*>(Asset_Get(&fonts->large, 0));
    g_fonts[1] = static_cast<FontAsset*>(Asset_Get(&fonts->small, 0));
    Text_MeasureGlyphs();

    g_textStyle.unk14 = 0;
    g_textStyle.unk04 = 0;
    g_textStyle.scaleX = 1.0f;
    g_textStyle.scaleY = 1.0f;
    g_textStyle.font = 0;
    g_textStyle.colour = -1;
    g_textStyle.unk24 = g_fonts[0]->lineHeight * 0.5f;
    g_textStyle.unk28 = g_fonts[0]->lineHeight * 0.5f;
    g_textStyle.angle = 0.0f;
    g_textStyle.letterSpacing = 2.0f;
    g_textStyle.wrapWidth = 0.0f;
    g_textStyle.lineSpacing = 0.0f;

    for (int i = 0; i < 2; ++i)
    {
        const CharPairOffset* table = kCharPairOffsets[i];
        uint32_t count = 0;
        while (table[count].pairAndOffset[0])
            ++count;
        g_charPairTables[i].count = count;
        g_charPairTables[i].entries = table;
    }
}

// 0x822E12C8
void Text_ResetStyle()
{
    g_textStyle.unk04 = 1;
    Game_shared_82253470();
    g_textStyle.font = 0;
    g_textStyle.unk14 = 0;
    ResetStyleFields();
    const Matrix44 constants = Matrix44_Transpose(g_projectionMatrix);
    D3DDevice_SetVertexShaderConstantF(g_device, 0, &constants.r[0].x, 4, 1ull << 63);
}

// 0x822EC428
void Game_RenderFrame_helper_822EC428()
{
    g_asciiTextState[1] = 0;
    g_textStyle.unk04 = 0;
    Game_shared();
    g_textStyle.unk14 = 0;
    g_textStyle.font = 0;
    ResetStyleFields();
}

// 0x822E1558
float Game_shared_822E1558(int32_t font, float scale)
{
    const float width = g_fontCharacters[font][CharIndex(g_fonts[font], 'r')].width;
    return scale != 0.0f ? width * scale : width * g_textStyle.scaleX;
}

// 0x822E13F0
float Text_MeasureWidth(const char16_t* text, int32_t font, float scale)
{
    float line = 0.0f;
    float widest = 0.0f;
    uint16_t previous = 0;
    for (const char16_t* p = text; *p; ++p)
    {
        const uint16_t character = *p;
        if (character == '\n')
        {
            if (line > widest)
                widest = line;
            line = 0.0f;
        }
        else if (character == ' ')
        {
            if (line != 0.0f)
                line += Game_shared_822E1558(font, scale);
        }
        else
        {
            line += Text_GetCharAdvance(font, character, previous, scale);
        }
        previous = character;
    }
    return line > widest ? line : widest;
}

// 0x822E14C0
float Text_MeasureWord(const char16_t* text, int32_t font)
{
    float width = 0.0f;
    uint16_t previous = 0;
    for (; *text; ++text)
    {
        const uint16_t character = *text;
        if (character == '\n' || character == ' ')
            return width;
        width += Text_GetCharAdvance(font, character, previous, 0.0f);
        previous = character;
    }
    return width - g_textStyle.letterSpacing;
}

// 0x822E1600. A scale of 0 takes the style's; a line break is only the spacing.
float Text_GetCharAdvance(int32_t font, uint16_t character, uint16_t previous, float scale)
{
    const TextStyle& style = g_textStyle;
    const float given[2] = {scale, scale};
    const float styled[2] = {style.scaleX, style.scaleY};
    float offset = 0.0f;
    Text_ApplyCharPairOffset(font, previous, character, scale != 0.0f ? given : styled, &offset, nullptr);

    float width = 0.0f;
    if (character != '\n')
    {
        if (character == ' ')
            width = Game_shared_822E1558(font, 1.0f);
        else
            width = g_fontCharacters[font][CharIndex(g_fonts[font], character)].width;
        width = scale != 0.0f ? width * scale : style.scaleX * width;
    }
    return style.letterSpacing + width + offset;
}

// 0x822E1E68. Trap: the Xbox's search only runs for a negative count, so no pair ever applies; both tables are
// empty anyway.
void Text_ApplyCharPairOffset(int32_t font, uint16_t previous, uint16_t character, const float* scales, float* x,
                              float* y)
{
    if (!previous || !character)
        return;
    const CharPairTable& table = g_charPairTables[font];
    const auto count = static_cast<int32_t>(table.count);
    if (count >= 0)
        return;

    int32_t high = count;
    int32_t low = 0;
    int32_t middle = count >> 1;
    do
    {
        const CharPairOffset& entry = table.entries[middle];
        if (previous == entry.pairAndOffset[0] && character == entry.pairAndOffset[1])
        {
            float offset[2];
            std::memcpy(offset, &entry.pairAndOffset[2], sizeof(offset));
            if (x && offset[0] != 0.0f)
                *x = scales[0] * offset[0] + *x;
            if (y && offset[1] != 0.0f)
                *y = scales[1] * offset[1] + *y;
            return;
        }
        const bool below = previous == entry.pairAndOffset[0] ? character < entry.pairAndOffset[1] : previous < entry.pairAndOffset[0];
        if (below)
            high = middle - 1;
        else
            low = middle + 1;
        middle = (low + high) >> 1;
    } while (high < low);
}

// 0x822DEB40
void Render_EmitColoredQuad(const float* position, const float* size, float angle, const float* uvMin,
                            const float* uvMax, uint32_t color, uint8_t** vertices)
{
    struct Vertex
    {
        float x, y;
        uint32_t color;
        float u, v;
    };
    static_cast<void>(angle);
    D3DDevice* const device = g_device;
    Vertex* out = nullptr;
    if (vertices)
        out = reinterpret_cast<Vertex*>(*vertices);
    else if (!(out = static_cast<Vertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(Vertex)))))
        return;

    const float left = position[0];
    const float top = position[1];
    const float right = left + size[0] * 2.0f;
    const float bottom = top + size[1] * 2.0f;
    const uint32_t argb = (color >> 8) | (color << 24);
    out[0] = Vertex{left, bottom, argb, uvMin[0], uvMax[1]};
    out[1] = Vertex{right, bottom, argb, uvMax[0], uvMax[1]};
    out[2] = Vertex{right, top, argb, uvMax[0], uvMin[1]};
    out[3] = Vertex{left, top, argb, uvMin[0], uvMin[1]};
    if (vertices)
        *vertices = reinterpret_cast<uint8_t*>(out + 4);
    else
        device->commandPosition = device->verticesEnd;
}

// 0x822DE378. The quad's half size is the UV span times the texture's size, halved and scaled.
void Text_EmitGlyphQuad(const TextureRecord* texture, const float* position, const float* scales, const float* uvMin,
                        const float* uvMax, float angle, uint32_t color, uint8_t** vertices)
{
    const float size[2] = {
        (uvMax[0] - uvMin[0]) * static_cast<float>(GetU16_24(texture)) * 0.5f * scales[0],
        (uvMax[1] - uvMin[1]) * static_cast<float>(GetU16_26(texture)) * 0.5f * scales[1],
    };
    Render_EmitColoredQuad(position, size, angle, uvMin, uvMax, color, vertices);
}

// 0x822E1D48. The glyph sits height above y, then x advances past it.
void Text_DrawGlyph(uint16_t character, int32_t font, float height, const float* scales, float* x, float* y,
                    uint16_t previous, const TextureRecord* texture, uint8_t** vertices)
{
    const TextStyle& style = g_textStyle;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
    Text_ApplyCharPairOffset(font, previous, character, scales, &offsetX, &offsetY);
    const float position[2] = {*x + offsetX, *y + offsetY - height};
    const FontCharacter& glyph = g_fontCharacters[font][CharIndex(g_fonts[font], character)];
    Text_EmitGlyphQuad(texture, position, scales, glyph.uvMin, glyph.uvMax, style.angle,
                       static_cast<uint32_t>(style.colour), vertices);
    *x = Text_GetCharAdvance(font, character, previous, 0.0f) + *x;
}

// 0x822E1BF8. The characters from start up to end, in one quad list; spaces only move x.
void Text_DrawLine(const char16_t* start, const char16_t* end, float* x, float* y, float spaceWidth,
                   const float* scales, int32_t font, float height, const TextureRecord* texture)
{
    uint32_t glyphs = 0;
    for (const char16_t* p = start; *p && p < end; ++p)
    {
        if (*p != ' ')
            ++glyphs;
    }
    if (!glyphs)
        return;

    float penX = *x;
    float penY = *y;
    D3DDevice* const device = g_device;
    auto* vertices = static_cast<uint8_t*>(D3DDevice_BeginVertices(device, kQuadList, glyphs * 4, 20));
    if (vertices)
    {
        uint16_t previous = 0;
        for (const char16_t* p = start; *p && p < end; ++p)
        {
            if (*p == ' ')
                penX += spaceWidth;
            else
                Text_DrawGlyph(*p, font, height, scales, &penX, &penY, previous, texture, &vertices);
            previous = *p;
        }
        device->commandPosition = device->verticesEnd;
    }
    *x = penX;
    *y = penY;
}

// 0x822E1898. Wraps at the style's width, word by word. Trap: unwrapped, the Xbox never moves past a line break and
// loops forever (its one caller splits lines first); it also measures the text there and drops the width.
void Text_DrawString(const char16_t* text, float* x, float* y)
{
    const TextStyle& style = g_textStyle;
    const int32_t font = style.font;
    const float scales[2] = {style.scaleX, style.scaleY};
    float height = 0.0f;
    if (scales[0] != 0.0f)
        height = g_fonts[font]->lineHeight * scales[0];
    else if (scales[1] != 0.0f)
        height = g_fonts[font]->lineHeight * scales[1];
    else
        return;

    const float startX = *x;
    const float wrap = style.wrapWidth != 0.0f ? style.wrapWidth : kNoWrap;
    const float space = Game_shared_822E1558(font, 0.0f);
    const TextureRecord* const texture = FontTexture(g_fonts[font]);
    Common_util_821EC7E8(texture, 0);

    const char16_t* line = text;
    const char16_t* p = text;
    const auto drawTo = [&](const char16_t* end) {
        Text_DrawLine(line, end, x, y, space, scales, font, height, texture);
    };
    const auto nextLine = [&] {
        *x = startX;
        *y = (g_fonts[font]->lineHeight + style.lineSpacing) * style.scaleY + *y;
    };

    if (wrap > 0.0f)
    {
        float width = 0.0f;
        while (*p)
        {
            const uint16_t character = *p;
            if (character == '\n')
            {
                drawTo(p);
                line = p + 1;
                width = 0.0f;
                nextLine();
            }
            else if (character == ' ')
            {
                if (width == 0.0f)
                {
                    ++line;
                }
                else
                {
                    int32_t spaces = 0;
                    for (const char16_t* q = p; *q == ' '; ++q)
                        ++spaces;
                    const float gap = static_cast<float>(spaces) * space;
                    if (Text_MeasureWord(p + 1, font) + gap + width > wrap)
                    {
                        drawTo(p);
                        line = p + spaces;
                        width = 0.0f;
                        nextLine();
                    }
                    else
                    {
                        width += gap;
                        p += spaces - 1;
                    }
                }
            }
            else
            {
                width += Text_MeasureWord(p, font);
                if (width > wrap)
                {
                    drawTo(p);
                    line = p;
                    width = 0.0f;
                    nextLine();
                }
                else
                {
                    while (*p && *p != ' ')
                        ++p;
                    if (!*p)
                        continue;
                    --p;
                }
            }
            if (*p)
                ++p;
        }
    }
    else
    {
        while (*p)
        {
            if (*p == '\n')
            {
                drawTo(p);
                line = p + 1;
                nextLine();
            }
            ++p;
        }
    }
    drawTo(p);
}

// 0x822EC4E8. A line running past the safe width is cut at its next break.
void Text_DrawAsciiLines(const char* text, int32_t* x, int32_t* y)
{
    TextStyle& style = g_textStyle;
    int32_t penX = *x;
    int32_t penY = *y;
    style.scaleX = g_asciiTextScale;
    style.scaleY = g_asciiTextScale;
    style.colour = static_cast<int32_t>(g_asciiTextColour);
    style.unk24 = g_fonts[style.font]->lineHeight * g_asciiTextScale * 0.5f;
    style.unk28 = g_fonts[style.font]->lineHeight * g_asciiTextScale * 0.5f;

    const char* p = text;
    while (*p)
    {
        char line[64];
        int32_t length = 0;
        while (*p && *p != '\n' && length < 63)
            line[length++] = *p++;
        line[length] = 0;
        char16_t wide[64];
        WidenLine(line, wide);

        const float startX = static_cast<float>(penX);
        float drawX = startX;
        float drawY = static_cast<float>(penY);
        Text_DrawString(wide, &drawX, &drawY);
        if (*p)
        {
            penX += static_cast<int32_t>(static_cast<int64_t>(drawX - startX));
            if (static_cast<float>(penX) > g_safeAreas.width90Copy)
            {
                while (*p && *p != '\n')
                    ++p;
            }
        }
        if (*p == '\n')
        {
            ++p;
            const float scale = g_asciiTextScale != 0.0f ? g_asciiTextScale : style.scaleY;
            penX = *x;
            penY += static_cast<int32_t>(g_fonts[g_asciiTextFonts[g_asciiTextState[0]]]->lineHeight * scale);
        }
    }
    *x = penX;
    *y = penY;
}

// 0x822EC708
int32_t Text_MeasureAsciiString(const char* text)
{
    char16_t wide[0x800];
    String_AsciiToWide(wide, text, 0x800);
    return static_cast<int32_t>(Text_MeasureWidth(wide, g_asciiTextFonts[g_asciiTextState[0]], g_asciiTextScale));
}

// 0x822ECD28. Sized so the text spans the diagonal, at 1 on HD and 1.5 otherwise between draws. The Xbox's base for
// each step is an unset vector register, taken as zero.
void Text_DrawDiagonalBanner(const char* text)
{
    if (!text)
        return;
    TextStyle& style = g_textStyle;
    const auto width = static_cast<int32_t>(g_displaySettings.width);
    const auto height = static_cast<int32_t>(g_displaySettings.height);
    g_asciiTextState[1] = 1;
    g_asciiTextState[0] = 0;
    const auto diagonal =
        static_cast<int32_t>(static_cast<float>(std::sqrt(static_cast<double>(height * height + width * width))));
    Text_ResetStyle();
    style.scaleX = g_asciiTextScale;
    style.scaleY = g_asciiTextScale;
    style.font = g_asciiTextFonts[0];
    style.unk24 = g_fonts[style.font]->lineHeight * g_asciiTextScale * 0.5f;
    style.unk28 = g_fonts[style.font]->lineHeight * g_asciiTextScale * 0.5f;
    g_asciiTextColour = 0xFFFFFF18;
    g_bannerShadowColour = 8;
    g_asciiTextScale = g_displaySettings.hiDef ? 1.0f : 1.5f;

    const auto length = static_cast<int32_t>(std::strlen(text));
    float scale = static_cast<float>(diagonal) / static_cast<float>(Text_MeasureAsciiString("X") * length) * 0.75f;
    if (!g_displaySettings.hiDef)
        scale *= 1.5f;
    g_asciiTextScale = scale;

    const Vec4 run = Common_util_82208AE8(Vec4{}, kBannerTurn, static_cast<float>(Text_MeasureAsciiString("X") * length));
    float penX = (static_cast<float>(width) - run.x) * 0.5f;
    const float lineScale = g_asciiTextScale != 0.0f ? g_asciiTextScale : style.scaleY;
    const auto lineHeight =
        static_cast<int32_t>(g_fonts[g_asciiTextFonts[g_asciiTextState[0]]]->lineHeight * lineScale);
    style.angle = kBannerAngle;
    float penY = (static_cast<float>(height) - run.z) * 0.5f + static_cast<float>(lineHeight) * 0.5f;

    for (const char* p = text; *p; ++p)
    {
        const auto atX = static_cast<int32_t>(penX);
        const auto atY = static_cast<int32_t>(penY);
        const char glyph[2] = {*p, 0};
        const uint32_t color = g_asciiTextColour;
        g_asciiTextColour = g_bannerShadowColour;
        int32_t shadowX = g_bannerShadowOffsetX + atX;
        int32_t shadowY = g_bannerShadowOffsetY + atY;
        Text_DrawAsciiLines(glyph, &shadowX, &shadowY);
        g_asciiTextColour = color;
        int32_t drawX = atX;
        int32_t drawY = atY;
        Text_DrawAsciiLines(glyph, &drawX, &drawY);

        const int32_t advance = Text_MeasureAsciiString(*p == ' ' ? "X" : glyph);
        const Vec4 step = Common_util_82208AE8(Vec4{}, kBannerTurn, static_cast<float>(advance));
        penX += step.x;
        penY += step.z;
    }
    Game_RenderFrame_helper_822EC428();
    g_asciiTextScale = g_displaySettings.hiDef ? 1.0f : 1.5f;
}
