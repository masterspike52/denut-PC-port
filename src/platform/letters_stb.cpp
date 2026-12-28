#include "platform/letters.h"

#include <stb_truetype.h>

#include <algorithm>
#include <cmath>

#include "platform/embedded.h"

namespace platform::letters
{
namespace
{
struct Font
{
    explicit Font(uint16_t number)
    {
        const uint8_t* const data = EmbeddedFile(number).data();
        isRead = data && stbtt_InitFont(&info, data, stbtt_GetFontOffsetForIndex(data, 0));
        if (isRead)
            stbtt_GetFontVMetrics(&info, &ascent, &descent, &gap);
    }

    stbtt_fontinfo info{};
    bool isRead = false;
    int ascent = 0;
    int descent = 0;
    int gap = 0;
};

const Font& FontOf(Face face)
{
    static const Font regular(kRegularFont);
    static const Font bold(kBoldFont);
    return face == Face::Bold ? bold : regular;
}

// The character at the start, which is taken off the text.
int TakeCharacter(std::string_view* text)
{
    const auto first = static_cast<uint8_t>(text->front());
    text->remove_prefix(1);
    if (first < 0x80)
        return first;
    const int more = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : 1;
    int character = first & (0x3F >> more);
    for (int i = 0; i < more && !text->empty() && (text->front() & 0xC0) == 0x80; ++i)
    {
        character = character << 6 | (text->front() & 0x3F);
        text->remove_prefix(1);
    }
    return character;
}

// Calls visit with each character's glyph and where it starts, in pixels. Returns where the last one ends.
template <typename Visit>
float ForEachGlyph(const Font& font, std::string_view text, float scale, const Visit& visit)
{
    float place = 0.0f;
    int last = 0;
    while (!text.empty())
    {
        const int glyph = stbtt_FindGlyphIndex(&font.info, TakeCharacter(&text));
        if (last)
            place += scale * static_cast<float>(stbtt_GetGlyphKernAdvance(&font.info, last, glyph));
        visit(glyph, place);
        int advance = 0;
        stbtt_GetGlyphHMetrics(&font.info, glyph, &advance, nullptr);
        place += scale * static_cast<float>(advance);
        last = glyph;
    }
    return place;
}

float ScaleOf(const Font& font, float size)
{
    return font.isRead ? stbtt_ScaleForMappingEmToPixels(&font.info, size) : 0.0f;
}

void AppendUtf8(std::string* out, uint32_t character)
{
    if (character < 0x80)
    {
        out->push_back(static_cast<char>(character));
        return;
    }
    const int more = character >= 0x10000 ? 3 : character >= 0x800 ? 2 : 1;
    out->push_back(static_cast<char>((0xFF00 >> (more + 1) & 0xFF) | character >> (6 * more)));
    for (int i = more - 1; i >= 0; --i)
        out->push_back(static_cast<char>(0x80 | (character >> (6 * i) & 0x3F)));
}
} // namespace

float LineHeight(Face face, float size)
{
    const Font& font = FontOf(face);
    return ScaleOf(font, size) * static_cast<float>(font.ascent - font.descent + font.gap);
}

float Width(std::string_view text, Face face, float size)
{
    const Font& font = FontOf(face);
    return font.isRead ? ForEachGlyph(font, text, ScaleOf(font, size), [](int, float) {}) : 0.0f;
}

Cover Draw(std::string_view line, Face face, float size)
{
    const Font& font = FontOf(face);
    if (!font.isRead || line.empty())
        return {};
    const float scale = ScaleOf(font, size);
    const float baseline = std::round(scale * static_cast<float>(font.ascent));
    Cover cover;
    cover.width = static_cast<int>(std::ceil(Width(line, face, size))) + 2; // a letter can lean over its own width
    cover.height = static_cast<int>(std::ceil(LineHeight(face, size)));
    cover.values.resize(static_cast<size_t>(cover.width) * static_cast<size_t>(cover.height));
    const auto draw = [&](int glyph, float place)
    {
        const float shift = place - std::floor(place);
        int width = 0;
        int height = 0;
        int left = 0;
        int top = 0;
        uint8_t* const letter =
            stbtt_GetGlyphBitmapSubpixel(&font.info, scale, scale, shift, 0.0f, glyph, &width, &height, &left, &top);
        if (!letter)
            return;
        left += static_cast<int>(std::floor(place));
        top += static_cast<int>(baseline);
        for (int y = std::max(0, -top); y < std::min(height, cover.height - top); ++y)
        {
            for (int x = std::max(0, -left); x < std::min(width, cover.width - left); ++x)
            {
                uint8_t& value = cover.values[static_cast<size_t>((top + y) * cover.width + left + x)];
                value = std::max(value, letter[y * width + x]);
            }
        }
        stbtt_FreeBitmap(letter, nullptr);
    };
    ForEachGlyph(font, line, scale, draw);
    return cover;
}

std::vector<std::string> Break(std::string_view text, Face face, float size, float width)
{
    std::vector<std::string> lines(1);
    while (!text.empty())
    {
        const size_t end = std::min(text.find_first_of(" \n"), text.size());
        const std::string_view word = text.substr(0, end);
        std::string longer = lines.back().empty() ? std::string(word) : lines.back() + " " + std::string(word);
        if (!lines.back().empty() && Width(longer, face, size) > width)
            lines.emplace_back(word);
        else
            lines.back() = std::move(longer);
        if (end < text.size() && text[end] == '\n')
            lines.emplace_back();
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return lines;
}

std::string Shorten(std::string_view line, Face face, float size, float width)
{
    constexpr std::string_view kDots = "...";
    if (Width(line, face, size) <= width)
        return std::string(line);
    std::string shown(line);
    while (!shown.empty() && Width(shown + std::string(kDots), face, size) > width)
    {
        while (shown.size() > 1 && (shown.back() & 0xC0) == 0x80)
            shown.pop_back();
        shown.pop_back();
    }
    return shown + std::string(kDots);
}

std::string Utf8(std::u16string_view text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); ++i)
    {
        uint32_t character = text[i];
        const bool isPair = character >= 0xD800 && character < 0xDC00 && i + 1 < text.size() &&
                            text[i + 1] >= 0xDC00 && text[i + 1] < 0xE000;
        if (isPair)
            character = 0x10000 + ((character - 0xD800) << 10) + (text[++i] - 0xDC00u);
        AppendUtf8(&out, character);
    }
    return out;
}
} // namespace platform::letters
