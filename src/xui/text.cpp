#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "game/display.h"
#include "xui/object.h"
#include "xui/render.h"
#include "xui/render_dc.h"
#include "xui/text_font.h"

using namespace xui;

namespace
{
constexpr uint32_t kShadow = 1;
constexpr uint32_t kCutLines = 0x10;
constexpr uint32_t kOneLine = 0x20;
constexpr uint32_t kLeft = 0x100;
constexpr uint32_t kRight = 0x200;
constexpr uint32_t kCentred = 0x400;
constexpr uint32_t kCentredVertically = 0x1000;
constexpr uint32_t kAtRectWidth = 0x2000;
constexpr uint32_t kWithEllipsis = 0x4000;
constexpr uint32_t kHangulWordsMask = 0x3F0000;   // for which alignments Korean only breaks at spaces
constexpr uint32_t kDefaultHangulWords = 0x140000; // 0x82D8309C
constexpr uint32_t kFontUnderlined = 8;
constexpr int32_t kAll = std::numeric_limits<int32_t>::max();

// 0x82D830A0, by what each character can't do: start a line, end one, or either.
constexpr std::u16string_view kNotAtStart =
    u" !%),:;?]}\u00A2\u00A8\u00A9\u00AE\u00B0\u02C7\u02C9\u2013\u2014\u2015\u2016\u201D\u2022\u2025\u2026\u2027"
    u"\u2032\u2033\u2103\u2122\u2236\u2574\u3001\u3002\u3003\u3005\u3009\u300B\u300D\u300F\u3011\u3015\u3017\u301E"
    u"\u301F\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u308E\u3099\u309A\u309B\u309C\u309D\u309E\u30A1"
    u"\u30A3\u30A5\u30A7\u30A9\u30C3\u30E3\u30E5\u30E7\u30EE\u30F5\u30F6\u30FB\u30FC\u30FD\u30FE\uFE30\uFE50\uFE51"
    u"\uFE52\uFE54\uFE55\uFE56\uFE57\uFE5A\uFE5C\uFE5E\uFF01\uFF02\uFF05\uFF07\uFF09\uFF0C\uFF0E\uFF1A\uFF1B\uFF1F"
    u"\uFF3D\uFF40\uFF5C\uFF5D\uFF5E\uFF61\uFF64\uFF70\uFF9E\uFF9F";
constexpr std::u16string_view kNotAtEnd =
    u"$([\\{\u00A3\u00A5\u00A7\u2018\u201C\u2035\u266F\u3008\u300A\u300C\u300E\u3010\u3012\u3014\u3016\u301D\uFE59"
    u"\uFE5B\uFE5D\uFF04\uFF08\uFF20\uFF3B\uFF5B\uFFE1\uFFE5\uFFE6";
constexpr std::u16string_view kNeither = u"\"'./\u00B7\u2019\uFFE0";

bool IsSpace(char16_t c)
{
    return c == u' ' || c == 0x3000;
}

bool IsDigit(char16_t c)
{
    return (c >= u'0' && c <= u'9') || (c >= 0xFF10 && c <= 0xFF19);
}

bool IsHangul(char16_t c)
{
    return (c >= 0x1100 && c <= 0x11FF) || (c >= 0x3130 && c <= 0x318F) || (c >= 0xAC00 && c <= 0xD7A3);
}

// 0x82A4C358. Whether a line can end after previous and the next one start with current.
bool CanBreak(char16_t current, char16_t previous, uint32_t style)
{
    constexpr std::u16string_view kInNumbers = u",\uFF0C.\uFF0E:\uFF1A";
    if (IsSpace(current) && IsSpace(previous))
        return true;
    if (kInNumbers.find(previous) != std::u16string_view::npos && IsDigit(current))
        return false;
    if (previous == 0x2019 && current >= 0x3040)
        return true;
    uint8_t previousNotAtStart = 0;
    uint8_t previousNotAtEnd = 0;
    uint8_t currentNotAtStart = 0;
    uint8_t currentNotAtEnd = 0;
    XuiHtmlFlow_util_82A4C2D8(previous, &previousNotAtStart, &previousNotAtEnd);
    if (previousNotAtEnd)
        return false;
    XuiHtmlFlow_util_82A4C2D8(current, &currentNotAtStart, &currentNotAtEnd);
    const bool hangulWords = ((style & kCentred) && (style & 0x40000)) || ((style & kRight) && (style & 0x100000)) ||
                             ((style & kLeft) && (style & 0x10000));
    bool breaks = IsSpace(previous) || previousNotAtStart;
    if (!hangulWords || !IsHangul(current))
        breaks = breaks || (previous >= 0x3040 && previous < 0xF000) || previous >= 0xFF66;
    return breaks && !currentNotAtStart;
}

const char16_t* SkipNewline(const char16_t* text)
{
    if (*text == u'\r')
        ++text;
    if (*text == u'\n')
        ++text;
    return text;
}

const char16_t* SkipLine(const char16_t* text)
{
    while (*text && *text != u'\r' && *text != u'\n')
        ++text;
    return SkipNewline(text);
}

struct Line
{
    const char16_t* text;
    int32_t count = 0;
    int32_t width = 0;
    const char16_t* next = nullptr; // null after the last one
    bool truncated = false;         // some of it didn't fit
};

// 0x82A4EBE0's right-aligned cut lines, which lose their start.
Line CutStart(Font& font, const char16_t* text, uint32_t style, int32_t most, int32_t width)
{
    Line line{text};
    int32_t count = 0;
    for (; text[count] && text[count] != u'\n' && text[count] != u'\r'; ++count)
        line.width += CharAdvance(font, text[count]);
    int32_t dropped = 0;
    while ((count - dropped > most || line.width > width) && dropped < count)
    {
        line.truncated = true;
        line.width -= CharAdvance(font, text[dropped]);
        ++dropped;
    }
    line.text = text + dropped;
    line.count = count - dropped;
    line.next = style & kOneLine ? nullptr : SkipLine(text + count);
    return line;
}

// 0x82A4EBE0's other lines: as much as fits, back to the last place it can break.
Line BreakBefore(Font& font, const char16_t* text, uint32_t style, int32_t most, int32_t width)
{
    Line line{text};
    const char16_t* end = text;
    char16_t previous = 0;
    while (end - text < most && *end && *end != u'\r' && *end != u'\n')
    {
        const int32_t advance = CharAdvance(font, *end);
        if (line.width + advance > width)
            break;
        previous = *end++;
        line.width += advance;
    }
    line.count = static_cast<int32_t>(end - text);
    line.next = end;
    if (!*end || line.count == most)
        return line;
    if (*end == u'\r' || *end == u'\n')
    {
        line.next = SkipNewline(end);
        return line;
    }

    const bool atSpace = IsSpace(*end) && (!end[1] || CanBreak(end[1], *end, style));
    if (atSpace)
    {
        if (style & kOneLine)
        {
            line.truncated = (style & kCutLines) != 0;
            return line;
        }
        while (IsSpace(*end))
            ++end;
        const char16_t* const next = SkipNewline(end);
        const bool ended = next != end || !*next;
        line.next = next;
        if ((style & kCutLines) && !ended)
        {
            line.next = SkipLine(next);
            line.truncated = true;
        }
        return line;
    }
    if (style & kCutLines)
    {
        line.next = SkipLine(end);
        line.truncated = true;
        return line;
    }
    if (CanBreak(*end, previous, style))
        return line;

    const char16_t* place = end;
    int32_t placeWidth = line.width;
    while (place > text && !CanBreak(*place, place[-1], style))
        placeWidth -= CharAdvance(font, *--place);
    if (place > text)
    {
        line.count = static_cast<int32_t>(place - text);
        line.width = placeWidth;
        while (IsSpace(*place))
            ++place;
        line.next = SkipNewline(place);
    }
    return line; // a word that's wider than a line is cut where it reaches the edge
}

// 0x82A4EBE0
Line BreakLine(Font& font, const char16_t* text, uint32_t style, int32_t most, int32_t width)
{
    if (most < 0)
        most = kAll;
    if ((style & kRight) && (style & kCutLines) && !(style & kWithEllipsis))
        return CutStart(font, text, style, most, width);
    Line line = BreakBefore(font, text, style, most, width);
    if (style & kOneLine)
    {
        line.next = nullptr;
        return line;
    }
    while (line.count > 1 && IsSpace(text[line.count - 1]))
    {
        line.width -= CharAdvance(font, text[line.count - 1]);
        --line.count;
    }
    return line;
}

// The text after the line. One that got nowhere would never end, so it loses a character.
const char16_t* After(const Line& line)
{
    return line.next == line.text ? line.text + 1 : line.next;
}

struct TextSize
{
    int32_t lines = 0;
    int32_t width = 0;
};

// 0x82A4F310
TextSize SizeAtWidth(Font& font, const char16_t* text, uint32_t style, int32_t width, int32_t mostLines, int32_t most)
{
    TextSize size;
    if (!mostLines || width <= 0 || !most)
        return size;
    if (mostLines < 0)
        mostLines = kAll;
    if (most < 0)
        most = kAll;
    if (style & kOneLine)
        mostLines = 1;
    for (const char16_t* next = text; size.lines < mostLines && next && *next;)
    {
        const int32_t left = most - static_cast<int32_t>(next - text);
        if (left <= 0)
            break;
        const Line line = BreakLine(font, next, style, left, width);
        next = After(line);
        size.width = std::max(size.width, line.width);
        ++size.lines;
    }
    return size;
}

// 0x82A4F180. The same, but the width grows until none of the lines is cut.
TextSize SizeUncut(Font& font, const char16_t* text, uint32_t style, int32_t width, int32_t most)
{
    if (most < 0)
        most = kAll;
    const int32_t mostLines = style & kOneLine ? 1 : kAll;
    TextSize size;
    for (const char16_t* next = text; size.lines < mostLines && next && *next;)
    {
        const int32_t left = most - static_cast<int32_t>(next - text);
        if (left <= 0)
            break;
        const Line line = BreakLine(font, next, style, left, width);
        if (line.truncated)
        {
            int32_t whole = 0; // 0x82A4E788
            for (const char16_t* c = next; *c && *c != u'\r' && *c != u'\n'; ++c)
                whole += CharAdvance(font, *c);
            if (whole > width)
            {
                width = whole;
                size = {};
                next = text;
                continue;
            }
        }
        next = After(line);
        size.width = std::max(size.width, line.width);
        ++size.lines;
    }
    return size;
}

uint32_t WithDefaults(uint32_t style)
{
    return style & kHangulWordsMask ? style : style | kDefaultHangulWords;
}

D3DRect WholeRect(const float* rect)
{
    return {static_cast<int32_t>(rect[0]), static_cast<int32_t>(rect[1]), static_cast<int32_t>(rect[2]),
            static_cast<int32_t>(rect[3])};
}

// 0x82A4BC78
int32_t DrawCharacters(DeviceContext& dc, const Font& font, std::vector<GameFontChar>& characters, const D3DRect& rect)
{
    const Matrix44 matrix = WorldViewProjection(dc);
    const int32_t result =
        GameFontRenderer_Unknown8(FontRenderer(), font.rendererFont, characters.data(),
                                  static_cast<uint32_t>(characters.size()), &rect, &dc, &matrix);
    SetVertexShader(dc, kNoVertexShader);
    SetPixelShader(dc, kNoPixelShader);
    UpdateProjection(dc);
    SetTexture(dc, nullptr);
    return result;
}

// 0x82A4F478
int32_t DrawLines(DeviceContext& dc, Font& font, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                  const D3DRect& rect, float scroll)
{
    const int32_t width = rect.x2 - rect.x1;
    const int32_t height = rect.y2 - rect.y1;
    if (!count || !*text || width <= 0 || height <= 0)
        return 0;
    const int32_t step = LineStep(font, spacing);
    int32_t y = 0;
    if (style & kCentredVertically)
    {
        const int32_t lines = SizeAtWidth(font, text, style, width, -1, -1).lines;
        const auto fontHeight = static_cast<int32_t>(std::ceil(font.lineHeight));
        y = (std::max(spacing, -fontHeight) - lines * step + height) / 2;
    }

    std::vector<GameFontChar> characters;
    const char16_t* next = text;
    int32_t left = count;
    while (next && *next)
    {
        const Line line = BreakLine(font, next, style, left, width);
        int32_t lineCount = line.count;
        int32_t lineWidth = line.width;
        bool ellipsis = false;
        if (line.truncated && (style & kWithEllipsis))
        {
            const int32_t ellipsisWidth = CharAdvance(font, kEllipsis);
            if (width >= ellipsisWidth)
            {
                while (lineCount > 1 && lineWidth > width - ellipsisWidth)
                    lineWidth -= CharAdvance(font, line.text[--lineCount]);
                ellipsis = lineWidth <= width - ellipsisWidth;
                if (ellipsis)
                    lineWidth += ellipsisWidth;
            }
        }

        int32_t x = rect.x1;
        if (style & kCentred)
            x += (width - lineWidth) / 2;
        else if (style & kRight)
            x += width - lineWidth;
        // The renderer isn't given the underlines of underlined fonts, as on the Xbox.
        const int32_t shown = lineCount + (ellipsis ? 1 : 0);
        for (int32_t i = 0; i < shown; ++i)
        {
            float baseline = 0.0f;
            const Glyph* glyph = GetGlyph(font, i < lineCount ? line.text[i] : kEllipsis, &baseline, nullptr);
            if (!glyph)
                glyph = GetGlyph(font, kDefaultGlyph, &baseline, nullptr);
            if (!glyph)
                return kXuiErrorFail;
            characters.push_back({glyph->character, style & kShadow, dc.colour, static_cast<float>(x),
                                  static_cast<float>(y) - scroll - std::floor(baseline + 0.5f)});
            x += glyph->advance;
        }

        y += step;
        next = After(line);
        if (count >= 0 && next)
            left = count - static_cast<int32_t>(next - text);
        if (static_cast<float>(y) - scroll > static_cast<float>(rect.y2) || (count >= 0 && left <= 0))
            break;
    }
    return characters.empty() ? 0 : DrawCharacters(dc, font, characters, rect);
}

uint32_t Multiply(uint32_t a, uint32_t b)
{
    uint32_t colour = 0;
    for (uint32_t shift = 0; shift < 32; shift += 8)
    {
        const auto product = static_cast<float>(((a >> shift) & 0xFF) * ((b >> shift) & 0xFF));
        colour |= static_cast<uint32_t>(product / 255.0f + 0.5f) << shift;
    }
    return colour;
}

// The part of XuiText_util_82A32400 for text whose runs have colours of their own.
class RunText
{
public:
    RunText(DeviceContext& dc, const XuiTextStyle& style, uint32_t flags, float scroll, uint32_t colour)
        : m_dc(dc), m_style(style), m_flags(flags | kOneLine), m_scroll(scroll), m_colour(colour)
    {
    }

    int32_t Draw(const char16_t* text, const int32_t* lineStarts, int32_t lineCount, int32_t runCount,
                 const XuiTextRun* runs, float width, float height, const Matrix44& transform)
    {
        int32_t fontHeight = 0;
        XuiFont_GetLineHeight(m_style.font, &fontHeight);
        const int32_t step = fontHeight + m_style.spacing;
        for (int32_t line = 0; line < lineCount; ++line)
        {
            const float top = static_cast<float>(line) * static_cast<float>(step);
            if (top >= static_cast<float>(step) + height + m_scroll)
                break;
            const int32_t start = lineStarts[line];
            const int32_t end =
                line + 1 < lineCount
                    ? lineStarts[line + 1]
                    : start + static_cast<int32_t>(std::char_traits<char16_t>::length(text + start));
            float x = 0.0f;
            for (int32_t position = start; position < end && x < width;)
            {
                while (runCount > 0 && runs->end < position)
                {
                    ++runs;
                    --runCount;
                }
                uint32_t colour = m_style.colour;
                void* background = nullptr;
                int32_t pieceEnd = end;
                if (runCount > 0 && position < runs->start)
                {
                    pieceEnd = std::min(end, runs->start);
                }
                else if (runCount > 0)
                {
                    colour = runs->colour;
                    background = runs->background;
                    pieceEnd = std::min(end, runs->end + 1);
                }
                if (pieceEnd != end)
                    pieceEnd = WithoutSpaces(text, position, pieceEnd);
                const int32_t result = DrawPiece(text + position, pieceEnd - position, colour, background, &x,
                                                 top - m_scroll, step, width, height, transform);
                if (result < 0)
                    return result;
                position = pieceEnd;
            }
        }
        return 0;
    }

private:
    // The end of the piece without its last spaces, which make a piece of their own then.
    static int32_t WithoutSpaces(const char16_t* text, int32_t start, int32_t end)
    {
        int32_t last = end;
        while (last > start && IsSpace(text[last - 1]))
            --last;
        return last > start ? last : end;
    }

    int32_t DrawPiece(const char16_t* text, int32_t count, uint32_t colour, void* background, float* x, float y,
                      int32_t step, float width, float height, const Matrix44& transform)
    {
        const auto lineHeight = static_cast<float>(step);
        float rect[4] = {*x, 0.0f, width, lineHeight};
        int32_t result = XuiEdit_util_82A50220(m_style.font, text, count, m_flags, m_style.spacing, rect);
        if (result < 0)
            return result;
        rect[2] = std::min(rect[2], width);
        *x = rect[2];
        if (y >= height || y + lineHeight <= 0.0f)
            return 0;
        rect[1] = y >= 0.0f ? 0.0f : -y;
        rect[3] = y + lineHeight <= height ? lineHeight : height - y;
        Matrix44 lineTransform = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
        lineTransform.r[3].y = y;
        lineTransform = Matrix44_Multiply(lineTransform, transform);
        ComObject_CallVf21(&m_dc, &lineTransform);
        if (background)
        {
            result = Common_util_82A54A80(&m_dc, background);
            if (result < 0)
                return result;
            ComObject_CallVf31(&m_dc, m_colour);
            result = ComObject_CallVf10(&m_dc, rect);
            if (result < 0)
                return result;
        }
        ComObject_CallVf31(&m_dc, Multiply(colour, m_colour));
        XuiHtmlElement_util_82A53168(&m_dc, m_style.shadowColour);
        return std::min(
            XuiHtmlElement_util_82A4FE30(&m_dc, text, count, m_flags, m_style.spacing, rect, 0.0f), 0);
    }

    DeviceContext& m_dc;
    const XuiTextStyle& m_style;
    uint32_t m_flags;
    float m_scroll;
    uint32_t m_colour; // the render data's
};
} // namespace

// 0x82A4C2D8
void XuiHtmlFlow_util_82A4C2D8(char16_t character, uint8_t* notAtStart, uint8_t* notAtEnd)
{
    const bool neither = kNeither.find(character) != std::u16string_view::npos;
    *notAtStart = neither || kNotAtStart.find(character) != std::u16string_view::npos ? 1 : 0;
    *notAtEnd = neither || kNotAtEnd.find(character) != std::u16string_view::npos ? 1 : 0;
}

// 0x82A4FE30
int32_t XuiHtmlElement_util_82A4FE30(void* dc, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                                     const float* rect, float scroll)
{
    if (!dc || !rect)
        return kXuiErrorArgument;
    if (!text)
        return 0;
    auto* const font = static_cast<Font*>(ContextOf(dc)->font);
    if (!font)
        return kXuiErrorArgument;
    const std::scoped_lock lock(TextLock());
    return DrawLines(*ContextOf(dc), *font, text, count, WithDefaults(style), spacing, WholeRect(rect), scroll);
}

// 0x82A50220
int32_t XuiEdit_util_82A50220(void* font, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                              float* rect)
{
    if (!rect)
        return kXuiErrorArgument;
    if (!text || !*text)
    {
        rect[2] = rect[0];
        rect[3] = rect[1];
        return 0;
    }
    if (!font)
        return kXuiErrorArgument;
    const std::scoped_lock lock(TextLock());
    Font& measured = *static_cast<Font*>(font);
    style = WithDefaults(style);
    D3DRect whole = WholeRect(rect);
    int32_t result = 0;
    if (count)
    {
        const int32_t width = whole.x2 - whole.x1;
        TextSize size;
        if (style & kAtRectWidth)
            size = SizeAtWidth(measured, text, style, width, -1, count);
        else if (width >= 0)
            size = SizeUncut(measured, text, style, width, count);
        else
            result = kXuiErrorArgument;
        if (!result)
        {
            whole.x2 = whole.x1 + size.width;
            whole.y2 = whole.y1 + size.lines * LineStep(measured, spacing);
        }
    }
    rect[0] = static_cast<float>(whole.x1);
    rect[1] = static_cast<float>(whole.y1);
    rect[2] = static_cast<float>(whole.x2);
    rect[3] = static_cast<float>(whole.y2);
    return result;
}

// 0x82A503A0 with 0x82A50020
int32_t XuiEdit_util_82A503A0(void* font, const char16_t* text, int32_t count, uint32_t style, int32_t spacing,
                              int32_t ignoresHeight, const float* rect, int32_t* lineCount, int32_t** lineStarts)
{
    if (!lineCount)
        return kXuiErrorArgument;
    *lineCount = 0;
    if (!rect || count < -1 || !font)
        return kXuiErrorArgument;
    if (lineStarts)
        *lineStarts = nullptr;
    if (!text || !count)
        return 0;
    const std::scoped_lock lock(TextLock());
    Font& measured = *static_cast<Font*>(font);
    style = WithDefaults(style);
    const D3DRect whole = WholeRect(rect);
    const int32_t step = LineStep(measured, spacing);
    const int32_t width = whole.x2 - whole.x1;
    const int32_t height = whole.y2 - whole.y1;
    if (!ignoresHeight && step > height)
        return 0;
    const int32_t most = !ignoresHeight && step ? height / step : -1;
    const int32_t lines = SizeAtWidth(measured, text, style, width, most, count).lines;
    if (lines <= 0)
        return 0;
    if (lineStarts)
    {
        auto* const starts = static_cast<int32_t*>(XuiAlloc(sizeof(int32_t) * static_cast<size_t>(lines)));
        if (!starts)
            return kXuiErrorMemory;
        const char16_t* next = text;
        for (int32_t i = 0; i < lines; ++i)
        {
            starts[i] = static_cast<int32_t>(next - text);
            const Line line = BreakLine(measured, next, style, count < 0 ? -1 : count - starts[i], width);
            if (const char16_t* const after = After(line))
                next = after;
        }
        *lineStarts = starts;
    }
    *lineCount = lines;
    return 0;
}

// 0x82A32400
int32_t XuiText_util_82A32400(const XuiTextStyle* style, void* element, const char16_t* text, uint32_t flags,
                              float scroll, int32_t runCount, const XuiTextRun* runs, XuiRenderData* data)
{
    float width = 0.0f;
    float height = 0.0f;
    int32_t result = XuiElementGetBounds(element, &width, &height);
    if (result < 0)
        return result;
    void* const dc = data->deviceContext;
    if (!dc)
        return kXuiErrorArgument;
    XuiRenderSavedState saved = {};
    Common_util_8223F9D8(element, data, &saved);
    result = XuiHtmlElement_util_82A530F8(dc, style->font);
    if (result < 0)
    {
        XuiImagePresenter_Forward8222AFF8(element, data, &saved);
        return result;
    }
    const auto colour = static_cast<uint32_t>(data->colour);
    const float rect[4] = {0.0f, 0.0f, width, height};
    if (!runs)
    {
        ComObject_CallVf31(dc, Multiply(style->colour, colour));
        XuiHtmlElement_util_82A53168(dc, style->shadowColour);
        result = XuiHtmlElement_util_82A4FE30(dc, text, -1, flags, style->spacing, rect, scroll);
        XuiImagePresenter_Forward8222AFF8(element, data, &saved);
        return std::min(result, 0);
    }

    int32_t lineCount = 0;
    int32_t* lineStarts = nullptr;
    result = XuiEdit_util_82A503A0(style->font, text, -1, flags, style->spacing, 1, rect, &lineCount, &lineStarts);
    if (result >= 0)
    {
        Matrix44 transform = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
        XuiComboBox_util_82A250C8(element, &transform);
        result = RunText(*ContextOf(dc), *style, flags, scroll, colour)
                     .Draw(text, lineStarts, lineCount, runCount, runs, width, height, transform);
        ComObject_CallVf21(dc, &transform);
        XuiFree(lineStarts);
    }
    XuiImagePresenter_Forward8222AFF8(element, data, &saved);
    return std::min(result, 0);
}
