#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

#include "game/font_renderer.h"
#include "libraries/xui.h"

// XUI's fonts, as its text layout uses them. Offsets in comments are the Xbox's.
namespace xui
{
struct Glyph // 72 bytes, with the texture parts that only XUI's own font renderer uses
{
    char16_t character;
    int32_t advance; // 0x02
    bool custom;     // 0x1C, the game gives its picture
    XuiD3DTexture* texture; // 0x20, of a custom one
    uint16_t valign; // 0x2C, of a custom one: 0 on the baseline, 2 at the top, 3 at the bottom, others centred
    uint16_t width;  // 0x32
    uint16_t height; // 0x34
};

struct OwnedTypeface
{
    std::u16string name;
    std::u16string locator;
    std::u16string reserved;     // 0x08
    std::u16string fallback;     // 0x10, the typeface with the characters this one lacks
    float baselineAdjust = 0.0f; // 0x0C, the baseline's part of the line height
};

struct Font // a font's handle
{
    OwnedTypeface typeface;
    float size = 0.0f;          // 0x04
    uint32_t style = 0;         // 0x08, 8 underlines
    int32_t references = 1;     // 0x0C
    Font* fallback = nullptr;   // 0x1C
    float baseline = 0.0f;      // 0x20
    void* rendererFont = nullptr; // 0x24
    float lineHeight = 0.0f;    // 0x34
    XuiFontMetrics metrics = {}; // 0xE0
    std::unordered_map<char16_t, Glyph> glyphs; // 0x4C
};

constexpr char16_t kDefaultGlyph = 0xFFFF; // for characters no font has
constexpr char16_t kUnderlineGlyph = 0xFFFE;
constexpr char16_t kEllipsis = 0x2026;

std::recursive_mutex& TextLock(); // 0x82DAAA50
GameFontRenderer* FontRenderer(); // 0x82DAAA78, or null

// 0x82A4DD88. The font's or its fallback's glyph, or null, with the baseline and the font it's from.
const Glyph* GetGlyph(Font& font, char16_t character, float* baseline, Font** owner);
int32_t CharAdvance(Font& font, char16_t character); // 0x82A4E830
int32_t LineStep(const Font& font, int32_t spacing); // 0x82A4BEB8, from one line to the next
} // namespace xui
