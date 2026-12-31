#include "xui/text_font.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <list>
#include <map>
#include <mutex>
#include <string>
#include <utility>

#include "xui/object.h"
#include "xui/render.h"
#include "xui/render_dc.h"

using namespace xui;

namespace
{
struct CustomGlyph
{
    XuiCustomGlyphCallback callback;
    void* user;
};

GameFontRenderer* s_renderer;                    // 0x82DAAA78
std::list<Font> s_fonts;                         // 0x82DAAA74
std::map<char16_t, CustomGlyph> s_customGlyphs;  // 0x82DAAA84

std::u16string TextOf(const char16_t* text)
{
    return text ? std::u16string(text) : std::u16string();
}

// _wcsicmp's comparison
bool SameText(const std::u16string& a, const std::u16string& b)
{
    const auto lower = [](char16_t c) { return c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c + 32) : c; };
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [&](char16_t c, char16_t d) { return lower(c) == lower(d); });
}

bool SameTypeface(const OwnedTypeface& a, const OwnedTypeface& b)
{
    return SameText(a.name, b.name) && SameText(a.locator, b.locator) && SameText(a.reserved, b.reserved) &&
           SameText(a.fallback, b.fallback) && a.baselineAdjust == b.baselineAdjust;
}

// 0x82A4CD48
void RemoveGlyph(Font& font, char16_t character)
{
    const auto found = font.glyphs.find(character);
    if (found == font.glyphs.end())
        return;
    if (found->second.texture)
        found->second.texture->Release();
    font.glyphs.erase(found);
}

void FreeUnusedFonts()
{
    for (auto i = s_fonts.begin(); i != s_fonts.end();)
    {
        if (i->references > 0)
        {
            ++i;
            continue;
        }
        for (auto& [character, glyph] : i->glyphs)
        {
            if (glyph.texture)
                glyph.texture->Release();
        }
        GameFontRenderer_ReleaseFont(s_renderer, i->rendererFont);
        if (i->fallback)
            --i->fallback->references;
        s_fonts.erase(i);
        i = s_fonts.begin(); // the fallback may be unused now, wherever it is
    }
}

// 0x82A4B608 and what 0x82A4DD88 does with it. Null when the game has no picture for it.
const Glyph* MakeCustomGlyph(Font& font, char16_t character)
{
    const auto custom = s_customGlyphs.find(character);
    if (custom == s_customGlyphs.end())
        return nullptr;
    Glyph glyph{};
    glyph.character = character;
    glyph.custom = true;
    void* texture = nullptr;
    float uv[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    // The third argument is the user's pointer on the Xbox; the game's callback leaves it unread.
    const int32_t result = custom->second.callback(&font, character, 0, &glyph.width, &glyph.height, &glyph.valign,
                                                   &texture, uv);
    glyph.texture = static_cast<XuiD3DTexture*>(texture);
    if (result < 0 || !glyph.height || !glyph.texture || !glyph.texture->GetBaseTexture())
    {
        if (glyph.texture)
            glyph.texture->Release();
        return nullptr;
    }
    glyph.advance = glyph.width;
    return &font.glyphs.emplace(character, glyph).first->second;
}

// 0x82A4C6A8. The baseline is added later, as it is to the renderer's metrics.
void CustomGlyphMetrics(const Glyph& glyph, const XuiFontMetrics& font, XuiCharMetrics* metrics)
{
    const float height = static_cast<float>(glyph.height);
    const float ascent = font.ascent;
    const float descent = font.descent;
    metrics->minX = 0.0f;
    metrics->maxX = static_cast<float>(glyph.width);
    metrics->advance = static_cast<float>(glyph.advance);
    switch (glyph.valign)
    {
    case 0:
        metrics->maxY = ascent;
        metrics->minY = ascent - height;
        break;
    case 2:
        metrics->minY = 0.0f;
        metrics->maxY = height;
        break;
    case 3:
        metrics->maxY = height + descent;
        metrics->minY = descent;
        break;
    default:
        metrics->maxY = (descent + ascent + height) * 0.5f;
        metrics->minY = metrics->maxY - height;
        break;
    }
}

float AwayFromZero(float value)
{
    return value > 0.0f ? std::ceil(value) : std::floor(value);
}

float TowardZero(float value)
{
    return value > 0.0f ? std::floor(value) : std::ceil(value);
}

Font* FontOf(void* font)
{
    return static_cast<Font*>(font);
}

// Makes the renderer's font for one that's in the list already, and measures it.
int32_t InitFont(Font& font)
{
    const auto textOrNull = [](const std::u16string& text) { return text.empty() ? nullptr : text.c_str(); };
    const XuiTypeface typeface{textOrNull(font.typeface.name), textOrNull(font.typeface.locator),
                               textOrNull(font.typeface.reserved), font.typeface.baselineAdjust, textOrNull(font.typeface.fallback)};
    int32_t result = GameFontRenderer_CreateFont(s_renderer, &typeface, font.size, font.style, 0, &font.rendererFont);
    if (result < 0)
        return result;
    result = GameFontRenderer_GetFontMetrics(s_renderer, font.rendererFont, &font.metrics);
    if (result < 0)
    {
        GameFontRenderer_ReleaseFont(s_renderer, font.rendererFont);
        return result;
    }
    font.baseline = font.typeface.baselineAdjust * font.metrics.lineHeight;
    font.lineHeight = font.metrics.lineHeight - font.baseline;
    return result;
}
} // namespace

namespace xui
{
std::recursive_mutex& TextLock()
{
    static std::recursive_mutex mutex;
    return mutex;
}

GameFontRenderer* FontRenderer()
{
    return s_renderer;
}

const Glyph* GetGlyph(Font& font, char16_t character, float* baseline, Font** owner)
{
    if (baseline)
        *baseline = font.baseline;
    if (owner)
        *owner = &font;
    const auto found = font.glyphs.find(character);
    if (found != font.glyphs.end())
        return &found->second;
    if (const Glyph* const custom = MakeCustomGlyph(font, character))
        return custom;

    Glyph glyph{};
    glyph.character = character;
    if (character != kUnderlineGlyph)
    {
        XuiCharMetrics metrics = {};
        const int32_t result = GameFontRenderer_GetCharMetrics(s_renderer, font.rendererFont, character, &metrics);
        if (result < 0)
            return nullptr;
        if (result == 1 && character != kDefaultGlyph)
            return font.fallback ? GetGlyph(*font.fallback, character, baseline, owner) : nullptr;
        glyph.advance = static_cast<int32_t>(std::ceil(metrics.advance));
    }
    return &font.glyphs.emplace(character, glyph).first->second;
}

int32_t CharAdvance(Font& font, char16_t character)
{
    const Glyph* glyph = GetGlyph(font, character, nullptr, nullptr);
    if (!glyph)
        glyph = GetGlyph(font, kDefaultGlyph, nullptr, nullptr);
    return glyph ? glyph->advance : 0;
}

int32_t LineStep(const Font& font, int32_t spacing)
{
    const auto height = static_cast<int32_t>(std::ceil(font.lineHeight));
    return spacing >= -height ? height + spacing : 0;
}
} // namespace xui

// 0x82A4C7C0. XUI's own TrueType renderer, which the Xbox build starts with, is never used for a font.
int32_t XuiSetFontRenderer(GameFontRenderer* renderer)
{
    if (!renderer)
        return kXuiErrorArgument;
    const std::scoped_lock lock(TextLock());
    if (!s_fonts.empty())
        return kXuiErrorUnexpected;
    constexpr float kDotsPerInch = 96.0f;
    int32_t result = GameFontRenderer_Init(renderer, kDotsPerInch);
    if (result < 0)
        return result;
    uint32_t caps = 0;
    result = GameFontRenderer_GetCaps(renderer, &caps);
    if (result < 0)
    {
        GameFontRenderer_Term(renderer);
        return result;
    }
    if (s_renderer && s_renderer != renderer)
        GameFontRenderer_Term(s_renderer);
    s_renderer = renderer;
    return 0;
}

// 0x82A4EA98
int32_t XuiCreateFont(const char16_t* typeface, float pointSize, uint32_t style, uint32_t unk, void** font)
{
    constexpr float kMostPoints = 150.0f;
    if (!font || pointSize < 1.0f)
        return kXuiErrorArgument;
    *font = nullptr;
    const XuiTypeface* const found = typeface && *typeface ? XuiTypeface_Find(typeface) : XuiTypeface_Default();
    if (!found || (!found->name && !found->locator))
        return kXuiErrorUnexpected;

    const std::scoped_lock lock(TextLock());
    OwnedTypeface owned{TextOf(found->name), TextOf(found->locator), TextOf(found->fallback), TextOf(found->reserved),
                        found->baselineAdjust};
    const float size = std::min(pointSize, kMostPoints);
    style &= 0xE;
    for (Font& other : s_fonts)
    {
        if (static_cast<int32_t>(other.size) == static_cast<int32_t>(size) && other.style == style &&
            SameTypeface(other.typeface, owned))
        {
            ++other.references;
            *font = &other;
            return 0;
        }
    }
    if (!SharedContext() || !s_renderer)
        return kXuiErrorUnexpected;

    Font& made = s_fonts.emplace_front();
    made.typeface = std::move(owned);
    made.size = size;
    made.style = style;
    const int32_t result = InitFont(made);
    if (result < 0)
    {
        s_fonts.pop_front();
        return result;
    }
    const std::u16string& other = made.typeface.fallback;
    void* fallback = nullptr;
    if (!other.empty() && !SameText(other, made.typeface.name) &&
        XuiCreateFont(other.c_str(), size, style, unk, &fallback) >= 0)
        made.fallback = FontOf(fallback);
    for (const Font* next = made.fallback; next; next = next->fallback)
        made.lineHeight = std::max(made.lineHeight, next->lineHeight);
    *font = &made;
    return 0;
}

// 0x82A4E1E0
void XuiReleaseFont(void* font)
{
    if (!font)
        return;
    const std::scoped_lock lock(TextLock());
    --FontOf(font)->references;
    FreeUnusedFonts();
}

// 0x82A4C520
int32_t XuiFont_GetLineHeight(void* font, int32_t* height)
{
    if (!font || !height)
        return kXuiErrorArgument;
    *height = static_cast<int32_t>(std::ceil(FontOf(font)->lineHeight));
    return 0;
}

// 0x82A4C590
int32_t XuiGetFontMetrics(void* font, XuiFontMetrics* metrics)
{
    if (!font || !metrics)
        return kXuiErrorArgument;
    const std::scoped_lock lock(TextLock());
    const int32_t result = GameFontRenderer_GetFontMetrics(s_renderer, FontOf(font)->rendererFont, metrics);
    if (result < 0)
        return result;
    metrics->lineHeight = std::ceil(FontOf(font)->lineHeight);
    metrics->ascent = AwayFromZero(metrics->ascent);
    metrics->descent = AwayFromZero(metrics->descent);
    metrics->maxWidth = std::ceil(metrics->maxWidth);
    metrics->maxHeight = std::ceil(metrics->maxHeight);
    metrics->maxAdvance = std::ceil(metrics->maxAdvance);
    return result;
}

// 0x82A4E210
int32_t XuiFont_GetCharMetrics(void* font, char16_t character, XuiCharMetrics* metrics)
{
    if (!font || !metrics || !character || character == kUnderlineGlyph)
        return kXuiErrorArgument;
    const std::scoped_lock lock(TextLock());
    float baseline = 0.0f;
    Font* owner = nullptr;
    const Glyph* const glyph = GetGlyph(*FontOf(font), character, &baseline, &owner);
    int32_t result = 0;
    if (glyph && glyph->custom)
        CustomGlyphMetrics(*glyph, owner->metrics, metrics);
    else
        result = GameFontRenderer_GetCharMetrics(s_renderer, owner->rendererFont, character, metrics);
    if (result < 0)
        return result;
    metrics->minX = TowardZero(metrics->minX);
    metrics->minY = TowardZero(metrics->minY + baseline);
    metrics->maxX = AwayFromZero(metrics->maxX);
    metrics->maxY = AwayFromZero(metrics->maxY + baseline);
    metrics->advance = std::ceil(metrics->advance);
    return result;
}

// 0x82A4E3B8. A null callback takes the picture away again.
int32_t XuiFontSetCustomGlyph(char16_t glyph, XuiCustomGlyphCallback callback, void* device)
{
    if (!glyph)
        return kXuiErrorArgument;
    const std::scoped_lock lock(TextLock());
    if (callback)
        s_customGlyphs[glyph] = {callback, device};
    else
        s_customGlyphs.erase(glyph);
    for (Font& font : s_fonts)
        RemoveGlyph(font, glyph);
    return 0;
}

// 0x82A4E960. It's for the memory of XUI's own renderer, so there's nothing to release here.
int32_t XuiText_ReleaseFontCache()
{
    return 0;
}

// 0x82A4E958 with 0x82A4E8B0. Fonts that are still in use stay, and the renderer with them.
int32_t XuiText_Uninit()
{
    const std::scoped_lock lock(TextLock());
    FreeUnusedFonts();
    if (s_renderer && s_fonts.empty())
    {
        GameFontRenderer_Term(s_renderer);
        s_renderer = nullptr;
    }
    s_customGlyphs.clear();
    return 0;
}
