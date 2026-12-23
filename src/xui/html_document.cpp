#include <algorithm>
#include <cmath>
#include <iterator>
#include <new>

#include "xui/html.h"

namespace
{
constexpr int32_t kParagraphMargin = 15;
constexpr float kPercent = 0.0099999998f;
constexpr float kMostExtent = 32768.0f;
constexpr uint32_t kOneLine = 0x20;
constexpr uint32_t kCutLines = 0x10;
constexpr uint32_t kTextShadow = 1;
constexpr uint32_t kFontFlags = kHtmlStyleBold | kHtmlStyleItalic | kHtmlStyleUnderline;
constexpr uint32_t kOpaque = 0xFF000000;
constexpr uint32_t kResetFonts = 4;

char16_t Lower(char16_t c)
{
    return c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c + 32) : c;
}

bool SameText(const std::u16string& a, const char16_t* b)
{
    size_t at = 0;
    while (at < a.size() && b[at] && Lower(a[at]) == Lower(b[at]))
        ++at;
    return at == a.size() && !b[at];
}

bool IsSpace(char16_t c)
{
    return c == u' ' || c == u'\t' || c == u'\r' || c == u'\n';
}

bool IsNameChar(char16_t c)
{
    return (c >= u'0' && c <= u'9') || (Lower(c) >= u'a' && Lower(c) <= u'z') || c == u'_' || c == u':' || c == u'-';
}

const std::u16string* FindAttribute(const XuiHtmlElement& element, const char16_t* name)
{
    const std::u16string* found = nullptr;
    for (const auto& [key, value] : element.attributes)
    {
        if (SameText(key, name))
            found = &value;
    }
    return found;
}

// 0x82A073E0. A colour written "#RRGGBB" or "#AARRGGBB".
bool ParseColour(const std::u16string& text, uint32_t* colour)
{
    if (text.empty() || text[0] != u'#')
        return false;
    uint32_t value = 0;
    size_t at = 1;
    for (; at < text.size(); ++at)
    {
        const char16_t c = Lower(text[at]);
        if (c >= u'0' && c <= u'9')
            value = value * 16 + (c - u'0');
        else if (c >= u'a' && c <= u'f')
            value = value * 16 + (c - u'a' + 10);
        else
            break;
    }
    *colour = value;
    return at > 1;
}

int32_t ParseNumber(const std::u16string& text)
{
    size_t at = 0;
    while (at < text.size() && IsSpace(text[at]))
        ++at;
    const bool negative = at < text.size() && text[at] == u'-';
    if (at < text.size() && (negative || text[at] == u'+'))
        ++at;
    int32_t number = 0;
    for (; at < text.size() && text[at] >= u'0' && text[at] <= u'9' && number < 100000; ++at)
        number = number * 10 + (text[at] - u'0');
    return negative ? -number : number;
}

// The parser.

struct TagInfo
{
    const char16_t* name;
    XuiHtmlKind kind;
    uint32_t flags;
    int32_t headingSize;
};
constexpr uint32_t kHidden = kHtmlElementContainer | kHtmlElementHidden;
constexpr uint32_t kBlock = kHtmlElementBlock | kHtmlElementClips;
// 0x82064760. The parts of tables and lists are blocks here.
constexpr TagInfo kTags[] = {
    {u"body", XuiHtmlKind::Body, kHtmlElementContainer, 0},
    {u"font", XuiHtmlKind::Font, kHtmlElementContainer, 0},
    {u"b", XuiHtmlKind::Bold, kHtmlElementContainer, 0},
    {u"i", XuiHtmlKind::Italic, kHtmlElementContainer, 0},
    {u"u", XuiHtmlKind::Underline, kHtmlElementContainer, 0},
    {u"ds", XuiHtmlKind::Shadow, kHtmlElementContainer, 0},
    {u"big", XuiHtmlKind::Big, kHtmlElementContainer, 0},
    {u"small", XuiHtmlKind::Small, kHtmlElementContainer, 0},
    {u"br", XuiHtmlKind::Break, kHtmlElementNewLine, 0},
    {u"table", XuiHtmlKind::Block, kBlock, 0},
    {u"tr", XuiHtmlKind::Block, kBlock, 0},
    {u"td", XuiHtmlKind::Block, kBlock, 0},
    {u"li", XuiHtmlKind::Block, kBlock, 0},
    {u"ul", XuiHtmlKind::Block, kBlock, 0},
    {u"ol", XuiHtmlKind::Block, kBlock, 0},
    {u"h1", XuiHtmlKind::Heading, kBlock, 20},
    {u"h2", XuiHtmlKind::Heading, kBlock, 18},
    {u"h3", XuiHtmlKind::Heading, kBlock, 16},
    {u"h4", XuiHtmlKind::Heading, kBlock, 14},
    {u"h5", XuiHtmlKind::Heading, kBlock, 12},
    {u"h6", XuiHtmlKind::Heading, kBlock, 10},
    {u"p", XuiHtmlKind::Paragraph, kBlock, 0},
    {u"div", XuiHtmlKind::Block, kBlock, 0},
    {u"strong", XuiHtmlKind::Bold, kHtmlElementContainer, 0},
    {u"em", XuiHtmlKind::Italic, kHtmlElementContainer, 0},
    {u"dfn", XuiHtmlKind::Italic, kHtmlElementContainer, 0},
    {u"var", XuiHtmlKind::Italic, kHtmlElementContainer, 0},
    {u"cite", XuiHtmlKind::Italic, kHtmlElementContainer, 0},
    {u"ins", XuiHtmlKind::Underline, kHtmlElementContainer, 0},
    {u"script", XuiHtmlKind::Plain, kHidden, 0},
    {u"style", XuiHtmlKind::Plain, kHidden, 0},
    {u"head", XuiHtmlKind::Plain, kHidden, 0},
};

struct HtmlEntity
{
    const char16_t* name;
    char16_t character;
};
constexpr HtmlEntity kEntities[] = {
    {u"amp;", u'&'}, {u"lt;", u'<'}, {u"gt;", u'>'}, {u"quot;", u'"'}, {u"nbsp;", 0xA0},
};

class Parser
{
public:
    Parser(const char16_t* markup, XuiHtmlDocument* document) : at_(markup), document_(document) {}

    bool Parse()
    {
        document_->root = std::make_unique<XuiHtmlElement>();
        document_->root->flags = kHtmlElementClips | kHtmlElementContainer;
        open_.push_back(document_->root.get());
        while (*at_)
        {
            if (!ParseToken())
                return false;
        }
        return true;
    }

private:
    // 0x82A07C40. Entities give their character and line ends a space; false at the text's end.
    bool NextChar(char16_t* character)
    {
        *character = *at_;
        if (!*at_)
            return false;
        if (*at_ == u'&' && MatchEntity(character))
            return true;
        if (*at_ == u'\r' && at_[1] == u'\n')
            ++at_;
        if (*at_ == u'\n' || *at_ == u'\r')
            *character = u' ';
        ++at_;
        return true;
    }

    // 0x82A07BA8
    bool MatchEntity(char16_t* character)
    {
        for (const HtmlEntity& entity : kEntities)
        {
            size_t length = 0;
            while (entity.name[length] && Lower(at_[1 + length]) == entity.name[length])
                ++length;
            if (entity.name[length])
                continue;
            *character = entity.character;
            at_ += 1 + length;
            return true;
        }
        return false;
    }

    void SkipSpaces()
    {
        while (IsSpace(*at_))
            ++at_;
    }

    bool SkipPast(char16_t end)
    {
        while (*at_)
        {
            if (*at_++ == end)
                return true;
        }
        return false;
    }

    // 0x82A0F618
    bool ParseToken()
    {
        if (*at_ != u'<')
        {
            ParseText();
            return true;
        }
        if (at_[1] != u'!')
            return ParseTag();
        if (at_[2] != u'-' || at_[3] != u'-')
            return SkipPast(u'>');
        SkipComment();
        return true;
    }

    // 0x82A07E60. A comment that doesn't end goes to its first '>', or without one to the text's end.
    void SkipComment()
    {
        at_ += 4;
        const char16_t* firstEnd = nullptr;
        for (; *at_; ++at_)
        {
            if (at_[0] == u'-' && at_[1] == u'-' && at_[2] == u'>')
            {
                at_ += 3;
                return;
            }
            if (*at_ == u'>' && !firstEnd)
                firstEnd = at_ + 1;
        }
        if (firstEnd)
            at_ = firstEnd;
    }

    // 0x82A0E630. Of spaces in a row only the first is kept.
    void ParseText()
    {
        std::u16string& text = document_->text;
        const size_t start = text.size();
        char16_t character = 0;
        while (*at_ != u'<' && NextChar(&character))
        {
            const bool space = IsSpace(character);
            if (!space || !afterSpace_)
                text += character;
            afterSpace_ = space;
        }
        if (text.size() == start)
            return;
        auto* const element = new XuiHtmlElement;
        element->kind = XuiHtmlKind::Text;
        element->flags = kHtmlElementText | kHtmlElementClips;
        element->documentText = &text;
        element->textStart = static_cast<int32_t>(start);
        element->textEnd = static_cast<int32_t>(text.size());
        open_.back()->Append(element);
    }

    // 0x82A0E7B0
    bool ParseTag()
    {
        ++at_;
        if (*at_ == u'/')
        {
            ++at_;
            return ParseEndTag();
        }

        std::u16string tag;
        while (*at_ && !IsSpace(*at_) && *at_ != u'>' && *at_ != u'/')
        {
            char16_t character = 0;
            NextChar(&character);
            tag += character;
        }
        auto element = std::make_unique<XuiHtmlElement>();
        for (SkipSpaces(); *at_ && *at_ != u'>' && *at_ != u'/'; SkipSpaces())
        {
            if (!ParseAttribute(&element->attributes))
                return false;
        }
        bool ended = *at_ == u'/';
        if (ended)
            ++at_;
        if (*at_ != u'>')
            return false;
        ++at_;

        const TagInfo* const info = std::find_if(std::begin(kTags), std::end(kTags),
                                                 [&](const TagInfo& other) { return SameText(tag, other.name); });
        if (info != std::end(kTags))
        {
            element->kind = info->kind;
            element->flags = info->flags;
            element->headingSize = info->headingSize;
        }
        ended = ended || element->kind == XuiHtmlKind::Break || SameText(tag, u"img");
        element->tag = std::move(tag);
        XuiHtmlElement* const added = element.release();
        open_.back()->Append(added);
        if (!ended)
            open_.push_back(added);
        return true;
    }

    // The Xbox takes no "</br>", as a line break is no open element; the game's style sheets have them.
    bool ParseEndTag()
    {
        const XuiHtmlElement& last = *open_.back();
        const char16_t* const name = at_;
        while (*at_ && *at_ != u'>' && !IsSpace(*at_))
            ++at_;
        const std::u16string tag(name, at_);
        if (last.tag.empty() || SameText(tag, u"br"))
        {
            SkipPast(u'>');
            return true;
        }
        SkipSpaces();
        if (!SameText(tag, last.tag.c_str()) || *at_ != u'>')
            return false;
        ++at_;
        open_.pop_back();
        return true;
    }

    // 0x82A0DAD0
    bool ParseAttribute(std::vector<std::pair<std::u16string, std::u16string>>* attributes)
    {
        std::u16string name;
        for (; IsNameChar(*at_); ++at_)
            name += *at_;
        SkipSpaces();
        if (*at_ != u'=')
            return false;
        ++at_;
        SkipSpaces();
        const bool quoted = *at_ == u'"';
        if (quoted)
            ++at_;
        std::u16string value;
        while (quoted ? *at_ != u'"' : !IsSpace(*at_) && *at_ != u'>')
        {
            char16_t character = 0;
            if (!NextChar(&character))
                return false;
            value += character;
        }
        if (quoted)
            ++at_;
        attributes->emplace_back(std::move(name), std::move(value));
        return true;
    }

    const char16_t* at_;
    XuiHtmlDocument* document_;
    std::vector<XuiHtmlElement*> open_;
    bool afterSpace_ = false;
};

// The flow, which places elements in lines.

struct Flow;

struct Line // 76 bytes on the Xbox
{
    int32_t nextX = 0;          // 0x00, where the next element goes
    int32_t maxWidth = 0;       // 0x04, the width there is
    int32_t tallestHeight = 0;  // 0x08, the height of the tallest element
    int32_t tallestDescent = 0; // 0x0C, and its font's descent
    const XuiHtmlElement* tallest = nullptr; // 0x10, that element
    int32_t height = 0;                 // 0x14, the line's height once it's done
    std::vector<XuiHtmlElement*> elements; // 0x1C
    Flow* flow = nullptr;                   // 0x38
    XuiHtmlElement* breakElement = nullptr; // 0x3C, the last element the line can break in
    int32_t breakCharacter = -1;            // 0x40, before which character, or -1 for around the element
    int32_t breakWidth = 0;                 // 0x44, and how wide it's until there
    char16_t lastCharacter = 0;             // 0x48, the last character

    void Add(XuiHtmlElement* element);
    int32_t PlaceText(XuiHtmlElement* element);
    int32_t BreakLine(char16_t character);
    int32_t MoveToNextLine(size_t index, XuiHtmlElement* piece);
    void Finish(int32_t y);
};

struct Flow
{
    std::vector<std::unique_ptr<Line>> lines; // 0x00, its lines
    Line* currentLine = nullptr;              // 0x1C, the last one
    int32_t lineTop = 0;                      // 0x24, where that one is
    XuiHtmlRect area;                         // 0x28
    int32_t height = 0;                       // 0x3C, the height of the lines once it's done
    XuiHtmlContext context;                   // 0x40

    explicit Flow(const XuiHtmlRect& rect) : lineTop(rect.top), area(rect) { AppendLine(); }

    // 0x82A12FC8
    void AppendLine()
    {
        lines.push_back(std::make_unique<Line>());
        currentLine = lines.back().get();
        currentLine->maxWidth = area.right - area.left;
        currentLine->flow = this;
    }

    // 0x82A130D8. An empty line stays the last one.
    void NewLine()
    {
        if (currentLine->elements.empty())
            return;
        currentLine->Finish(lineTop - area.top);
        lineTop += currentLine->height;
        AppendLine();
    }

    // 0x82A12C08
    void Finish(uint32_t align)
    {
        currentLine->Finish(lineTop - area.top);
        lineTop += currentLine->height;
        height = lineTop - area.top;
        if (!(align & (kHtmlAlignCentre | kHtmlAlignRight)))
            return;
        for (const auto& line : lines)
        {
            int32_t shift = area.right - area.left - line->nextX;
            if (align & kHtmlAlignCentre)
                shift /= 2;
            for (XuiHtmlElement* const element : line->elements)
                element->x += shift;
        }
    }

    int32_t Place(XuiHtmlElement* element);
    int32_t PlaceElement(XuiHtmlElement* element);
    int32_t PlaceBlock(XuiHtmlElement* element);
};

// 0x82A129A8. Whether a line can break between two characters.
bool CanBreakBetween(char16_t character, char16_t previous)
{
    if (character == u' ' && previous == u' ')
        return true;
    uint8_t previousNotAtStart = 0;
    uint8_t previousNotAtEnd = 0;
    XuiHtmlFlow_util_82A4C2D8(previous, &previousNotAtStart, &previousNotAtEnd);
    if (previousNotAtEnd)
        return false;
    uint8_t notAtStart = 0;
    uint8_t notAtEnd = 0;
    XuiHtmlFlow_util_82A4C2D8(character, &notAtStart, &notAtEnd);
    const bool breaksAfter = previous == u' ' || (previous >= 0x3040 && previous < 0xF000) || previous >= 0xFF66;
    return (breaksAfter || previousNotAtStart) && !notAtStart;
}

// 0x82A12EF0
void Line::Add(XuiHtmlElement* element)
{
    if (element->flags & kHtmlElementNewLine)
    {
        breakElement = element;
        breakCharacter = -1;
        breakWidth = 0;
        lastCharacter = 0;
    }
    element->x = nextX;
    element->y = 0;
    element->width = element->measuredWidth;
    element->height = element->measuredHeight;
    if (element->height - tallestDescent > tallestHeight)
    {
        tallestHeight = element->height;
        tallestDescent = element->descent;
        tallest = element;
    }
    nextX += element->width;
    elements.push_back(element);
}

// 0x82A12A80. Puts the elements on the line's bottom.
void Line::Finish(int32_t y)
{
    height = 0;
    for (XuiHtmlElement* const element : elements)
    {
        if (element->height != tallestHeight)
        {
            element->y += tallestHeight - element->height;
            if (tallest)
                element->y += tallestDescent - element->descent;
        }
        height = std::max(height, element->y + element->height);
        element->y += y;
    }
}

// 0x82A13340. Moves the piece and the elements from the index on to a new line.
int32_t Line::MoveToNextLine(size_t index, XuiHtmlElement* piece)
{
    if (index == 0)
        return 0;
    const std::vector<XuiHtmlElement*> moved(elements.begin() + static_cast<ptrdiff_t>(index), elements.end());
    elements.resize(index);

    // 0x82A12BA8
    tallestHeight = 0;
    tallestDescent = 0;
    for (const XuiHtmlElement* const element : elements)
    {
        if (element->height > tallestHeight)
        {
            tallestHeight = element->height;
            tallestDescent = element->descent;
            tallest = element;
        }
        nextX = element->x + element->width;
    }

    flow->NewLine();
    int32_t result = piece ? flow->Place(piece) : 0;
    for (XuiHtmlElement* const element : moved)
    {
        if (result < 0)
            break;
        result = flow->Place(element);
    }
    return result;
}

// 0x82A13428. Breaks the line at the last place it can, for a character that didn't fit.
int32_t Line::BreakLine(char16_t character)
{
    if (!breakElement)
    {
        flow->NewLine();
        return 0;
    }
    XuiHtmlElement* const element = breakElement;
    const auto found = std::find(elements.begin(), elements.end(), element);
    if (breakCharacter >= 0)
    {
        const int32_t result = element->Split(breakCharacter);
        if (result < 0)
            return result;
        element->width = breakWidth;
        element->rest->MeasureText(element->font);
        if (found == elements.end())
            return kXuiErrorUnexpected;
        const size_t next = static_cast<size_t>(found - elements.begin()) + 1;
        return MoveToNextLine(next, next < elements.size() ? element->rest : nullptr);
    }
    if (found == elements.end())
        return kXuiErrorUnexpected;
    uint8_t notAtStart = 0;
    uint8_t notAtEnd = 0;
    XuiHtmlFlow_util_82A4C2D8(character, &notAtStart, &notAtEnd);
    return MoveToNextLine(static_cast<size_t>(found - elements.begin()) + (notAtStart ? 0 : 1), nullptr);
}

// 0x82A13568. Places the text up to where it doesn't fit; the rest becomes the next element.
int32_t Line::PlaceText(XuiHtmlElement* element)
{
    const char16_t* const text = element->documentText->c_str() + element->textStart;
    const int32_t length = element->textEnd - element->textStart;
    void* const font = flow->context.now.font;
    int32_t x = nextX;
    element->skippedSpaces = 0;
    if (elements.empty())
    {
        while (element->skippedSpaces < length && IsSpace(text[element->skippedSpaces]))
            ++element->skippedSpaces;
    }
    if (element->skippedSpaces == length)
        return 0;

    for (int32_t index = element->skippedSpaces; index < length; ++index)
    {
        char16_t character = text[index];
        XuiCharMetrics metrics{};
        int32_t result = XuiFont_GetCharMetrics(font, character, &metrics);
        if (result < 0)
            return result;
        const int32_t advance = static_cast<int32_t>(std::ceil(metrics.advance));
        if (CanBreakBetween(character, lastCharacter))
        {
            breakElement = element;
            breakCharacter = index;
            breakWidth = x - nextX;
        }
        const int32_t width = std::max(advance, static_cast<int32_t>(metrics.maxX + 0.5f));
        if (x + width <= maxWidth)
        {
            x += advance;
        }
        else if (!IsSpace(character))
        {
            // Without a place to break yet, the line goes on to the first one.
            for (int32_t next = index; !breakElement && next < length; ++next)
            {
                character = text[next];
                result = XuiFont_GetCharMetrics(font, character, &metrics);
                if (result < 0)
                    return result;
                x += static_cast<int32_t>(std::ceil(metrics.advance));
                if (CanBreakBetween(character, lastCharacter))
                {
                    breakElement = element;
                    breakCharacter = next;
                    breakWidth = x - nextX;
                    element->width = breakWidth;
                }
                else
                {
                    lastCharacter = character;
                }
            }
            Add(element);
            return BreakLine(character);
        }
        lastCharacter = character;
    }
    element->measuredWidth = x - nextX;
    element->width = x - nextX;
    Add(element);
    return 0;
}

// 0x82A137F0. An element that's wider than an empty line gets one of its own.
int32_t Flow::PlaceElement(XuiHtmlElement* element)
{
    if (currentLine->nextX + element->measuredWidth > currentLine->maxWidth && !currentLine->elements.empty())
        NewLine();
    const bool fits = currentLine->nextX + element->measuredWidth <= currentLine->maxWidth;
    currentLine->Add(element);
    if (!fits)
        NewLine();
    return 0;
}

// 0x82A13948. A block's lines have a flow of their own.
int32_t Flow::PlaceBlock(XuiHtmlElement* element)
{
    NewLine();
    const int32_t margin =
        element->kind == XuiHtmlKind::Paragraph || element->kind == XuiHtmlKind::Heading ? kParagraphMargin : 0;
    XuiHtmlRect rect;
    rect.right = area.right - area.left;
    rect.bottom = area.bottom - 2 * margin - lineTop;
    Flow flow(rect);
    flow.context = context;

    // 0x82A13E10
    int32_t result = 0;
    if (element->style)
        flow.context.PushStyle(*element->style);
    for (XuiHtmlElement* child = element->firstChild; child && result >= 0; child = child->next)
        result = flow.Place(child);
    flow.Finish(flow.context.now.alignment);
    if (result < 0)
        return result;

    element->x = area.left;
    element->y = lineTop + margin;
    element->width = rect.right;
    element->height = flow.height + margin;
    element->contentHeight = element->height;
    lineTop += element->height + margin;
    AppendLine();
    return 0;
}

// 0x82A13CB8
int32_t Flow::Place(XuiHtmlElement* element)
{
    if (element->flags & kHtmlElementHidden)
        return 0;
    if (element->flags & kHtmlElementBlock)
        return PlaceBlock(element);
    if (element->style)
        context.PushStyle(*element->style);
    int32_t result = 0;
    if (!(element->flags & kHtmlElementContainer))
    {
        result = element->flags & kHtmlElementText ? currentLine->PlaceText(element) : PlaceElement(element);
        if (result >= 0 && element->flags & kHtmlElementNewLine)
            NewLine();
    }
    for (XuiHtmlElement* child = element->firstChild; child && result >= 0; child = child->next)
        result = Place(child);
    if (element->style)
        context.PopStyle();
    return result;
}
} // namespace

// Styles.

XuiHtmlStyle::~XuiHtmlStyle()
{
    if (font)
        XuiReleaseFont(font);
}

// 0x82A09268. A typeface that isn't there gives the default one.
int32_t XuiHtmlStyle::SetFont(const char16_t* typeface, int32_t size, uint32_t flags)
{
    if (font)
        XuiReleaseFont(font);
    font = nullptr;
    uint32_t style = 0;
    if (flags & kHtmlStyleBold)
        style |= 4;
    if (flags & kHtmlStyleItalic)
        style |= 2;
    if (flags & kHtmlStyleUnderline)
        style |= 8;
    int32_t result = XuiCreateFont(typeface, static_cast<float>(size), style, 0, &font);
    if (result < 0 && typeface)
        result = XuiCreateFont(nullptr, static_cast<float>(size), style, 0, &font);
    if (result < 0)
        return result;
    this->size = size;
    this->flags = flags | kHtmlStyleFont;
    if (flags & kHtmlStyleTypeface)
        this->typeface = typeface;
    return 0;
}

// 0x82A0A9D0
void XuiHtmlContext::PushStyle(const XuiHtmlStyle& style)
{
    before.push_back(now);
    if (style.flags & kHtmlStyleFont)
    {
        now.font = style.font;
        XuiGetFontMetrics(style.font, &now.metrics);
    }
    if (style.flags & kHtmlStyleReset)
        now.fontFlags = kHtmlStyleReset;
    now.fontFlags |= style.flags & kFontFlags;
    if (style.flags & kHtmlStyleSize)
        now.size = style.size;
    if (style.flags & kHtmlStyleTypeface)
        now.typeface = style.typeface;
    if (style.flags & kHtmlStyleColour)
        now.colour = style.colour;
    if (style.flags & kHtmlStyleShadow)
        now.textStyle |= kTextShadow;
    if (style.flags & kHtmlStyleShadowColour)
        now.shadowColour = style.shadowColour;
    if (style.flags & kHtmlStyleAlign)
        now.alignment = style.alignment & kHtmlAlignMask;
}

// 0x82A0AB40
void XuiHtmlContext::PopStyle()
{
    if (before.empty())
        return;
    now = before.back();
    before.pop_back();
}

// Elements.

// 0x82A0DC90
XuiHtmlElement::~XuiHtmlElement()
{
    for (XuiHtmlElement* child = firstChild; child;)
    {
        XuiHtmlElement* const next = child->next;
        delete child;
        child = next;
    }
}

void XuiHtmlElement::Append(XuiHtmlElement* child)
{
    child->parent = this;
    child->previous = lastChild;
    if (lastChild)
        lastChild->next = child;
    else
        firstChild = child;
    lastChild = child;
}

// 0x82A095E0
void XuiHtmlElement::SetStyle(std::unique_ptr<XuiHtmlStyle> style)
{
    this->style = std::move(style);
}

// What each tag's own layout function sets. The Xbox reads a style attribute too, but its search never takes one that
// ends with ';' or the attribute (0x82A075D8), so none has an effect.
int32_t XuiHtmlElement::UpdateStyle(const XuiHtmlValues& now)
{
    auto style = std::make_unique<XuiHtmlStyle>();
    int32_t result = 0;
    switch (kind)
    {
    case XuiHtmlKind::Font: // 0x82A0B350
    {
        const std::u16string* const name = FindAttribute(*this, u"name");
        const std::u16string* const sizeText = FindAttribute(*this, u"size");
        const std::u16string* const colour = FindAttribute(*this, u"color");
        const std::u16string* const shadowColour = FindAttribute(*this, u"shadowcolor");
        if (!name && !sizeText && !colour && !shadowColour)
            return 0;
        if (name || sizeText)
        {
            uint32_t flags = now.fontFlags & kFontFlags;
            int32_t size = sizeText ? ParseNumber(*sizeText) : 0;
            if (size)
                flags |= kHtmlStyleSize;
            if (sizeText && sizeText->find(u'%') != std::u16string::npos)
                size = static_cast<int32_t>(static_cast<float>(size) * kPercent * static_cast<float>(now.size));
            if (!size)
                size = now.size;
            if (name)
                flags |= kHtmlStyleTypeface;
            result = style->SetFont(name ? name->c_str() : now.typeface, size, flags);
        }
        uint32_t value = 0;
        if (colour && ParseColour(*colour, &value))
        {
            style->flags |= kHtmlStyleColour;
            style->colour = value | kOpaque;
        }
        if (shadowColour && ParseColour(*shadowColour, &value))
        {
            style->flags |= kHtmlStyleShadowColour;
            style->shadowColour = value;
        }
        break;
    }
    case XuiHtmlKind::Bold: // 0x82A0B590
        result = style->SetFont(now.typeface, now.size, (now.fontFlags & ~kHtmlStyleReset) | kHtmlStyleBold);
        break;
    case XuiHtmlKind::Italic: // 0x82A0B650
        result = style->SetFont(now.typeface, now.size, (now.fontFlags & ~kHtmlStyleReset) | kHtmlStyleItalic);
        break;
    case XuiHtmlKind::Underline: // 0x82A0B710
        result = style->SetFont(now.typeface, now.size, (now.fontFlags & ~kHtmlStyleReset) | kHtmlStyleUnderline);
        break;
    case XuiHtmlKind::Shadow: // 0x82A0B7D0
        style->flags |= kHtmlStyleShadow;
        break;
    case XuiHtmlKind::Big: // 0x82A0B860
        result = style->SetFont(now.typeface, now.size + 2, (now.fontFlags & kFontFlags) | kHtmlStyleSize);
        break;
    case XuiHtmlKind::Small: // 0x82A0B928
        result = style->SetFont(now.typeface, now.size > 2 ? now.size - 2 : now.size,
                                (now.fontFlags & kFontFlags) | kHtmlStyleSize);
        break;
    case XuiHtmlKind::Body: // 0x82A0BF78
    {
        const std::u16string* const colour = FindAttribute(*this, u"text");
        const std::u16string* const background = FindAttribute(*this, u"bgcolor");
        if (!colour && !background)
            return 0;
        uint32_t value = 0;
        if (colour && ParseColour(*colour, &value))
        {
            style->flags |= kHtmlStyleColour;
            style->colour = value | kOpaque;
        }
        if (background && ParseColour(*background, &value))
        {
            style->flags |= kHtmlStyleBackground;
            style->backgroundColour = value | kOpaque;
        }
        break;
    }
    case XuiHtmlKind::Heading: // 0x82A0DF90
        result = style->SetFont(now.typeface, headingSize,
                                (now.fontFlags & (kHtmlStyleItalic | kHtmlStyleUnderline)) | kHtmlStyleBold |
                                    kHtmlStyleSize);
        [[fallthrough]];
    case XuiHtmlKind::Block: // 0x82A0D400
    case XuiHtmlKind::Paragraph:
    {
        const std::u16string* const align = FindAttribute(*this, u"align");
        if (align && SameText(*align, u"left"))
            style->alignment = kHtmlAlignLeft;
        else if (align && SameText(*align, u"center"))
            style->alignment = kHtmlAlignCentre;
        else if (align && SameText(*align, u"right"))
            style->alignment = kHtmlAlignRight;
        if (style->alignment)
            style->flags |= kHtmlStyleAlign;
        if (!style->flags)
            return result;
        break;
    }
    default:
        return 0;
    }
    if (result < 0)
        return result;
    SetStyle(std::move(style));
    return 0;
}

// 0x82A0AFD8
int32_t XuiHtmlElement::Layout(XuiHtmlContext& context)
{
    int32_t result = UpdateStyle(context.now);
    if (result < 0)
        return result;
    if (style)
        context.PushStyle(*style);
    for (XuiHtmlElement* child = firstChild; child && result >= 0; child = child->next)
        result = child->Layout(context);
    if (style)
        context.PopStyle();
    return result;
}

// 0x82A08020
void XuiHtmlElement::Reset(uint32_t what)
{
    if (style && what & kResetFonts && style->font)
    {
        XuiReleaseFont(style->font);
        style->font = nullptr;
        style->flags &= ~kHtmlStyleFont;
    }
    for (XuiHtmlElement* child = firstChild; child; child = child->next)
        child->Reset(what);
}

// 0x82A08828. Joins a text that was split between lines.
void XuiHtmlElement::MergePieces()
{
    if (!rest)
        return;
    XuiHtmlElement* last = rest;
    while (last->rest)
        last = last->rest;
    textEnd = last->textEnd;
    this->next = last->next;
    if (this->next)
        this->next->previous = this;
    else
        parent->lastChild = this;
    for (XuiHtmlElement* piece = rest; piece;)
    {
        XuiHtmlElement* const next = piece->rest;
        delete piece;
        piece = next;
    }
    rest = nullptr;
}

// 0x82A0EB78
int32_t XuiHtmlElement::Split(int32_t index)
{
    auto* const piece = new (std::nothrow) XuiHtmlElement;
    if (!piece)
        return kXuiErrorMemory;
    piece->kind = XuiHtmlKind::Text;
    piece->flags = kHtmlElementText | kHtmlElementClips;
    piece->documentText = documentText;
    piece->textStart = textStart + index;
    piece->textEnd = textEnd;
    piece->measuredWidth = measuredWidth;
    piece->measuredHeight = measuredHeight;
    piece->descent = descent;
    piece->parent = parent;
    piece->previous = this;
    piece->next = next;
    if (next)
        next->previous = piece;
    else
        parent->lastChild = piece;
    textEnd = textStart + index;
    next = piece;
    rest = piece;
    return 0;
}

// 0x82A087B0
int32_t XuiHtmlElement::MeasureText(void* font)
{
    this->font = font;
    float rect[4] = {0.0f, 0.0f, kMostExtent, kMostExtent};
    const int32_t result =
        XuiEdit_util_82A50220(font, documentText->c_str() + textStart, textEnd - textStart, kOneLine | kCutLines, 0, rect);
    if (result < 0)
        return result;
    measuredWidth = static_cast<int32_t>(rect[2] - rect[0]);
    measuredHeight = static_cast<int32_t>(rect[3] - rect[1]);
    XuiFontMetrics metrics{};
    XuiGetFontMetrics(font, &metrics);
    descent = static_cast<int32_t>(metrics.descent);
    return 0;
}

// 0x82A0B2C8
int32_t XuiHtmlElement::Measure(XuiHtmlContext& context)
{
    int32_t result = 0;
    if (kind == XuiHtmlKind::Text) // 0x82A0B9F8
    {
        MergePieces();
        result = MeasureText(context.now.font);
        if (result < 0)
            return result;
    }
    else if (kind == XuiHtmlKind::Break) // 0x82A0C1B8
    {
        measuredWidth = 0;
        measuredHeight = static_cast<int32_t>(context.now.metrics.lineHeight);
        descent = static_cast<int32_t>(context.now.metrics.descent);
    }
    if (style)
        context.PushStyle(*style);
    for (XuiHtmlElement* child = firstChild; child && result >= 0; child = child->next)
        result = child->Measure(context);
    if (style)
        context.PopStyle();
    return result;
}

// 0x82A0F7D0
int32_t XuiHtmlElement::Position(const XuiHtmlRect& rect)
{
    Flow flow(rect);
    const int32_t result = flow.Place(this);
    if (result < 0)
        return result;
    flow.Finish(0);
    contentHeight = flow.lineTop;
    width = rect.right - rect.left;
    height = rect.bottom - rect.top;
    return result;
}

// 0x82A0E050
int32_t XuiHtmlElement::CharCount() const
{
    return kind == XuiHtmlKind::Text ? textEnd - skippedSpaces - textStart : 0;
}

// 0x82A084B0
int32_t XuiHtmlElement::TotalCharCount() const
{
    int32_t count = CharCount();
    for (const XuiHtmlElement* child = firstChild; child; child = child->next)
        count += child->TotalCharCount();
    return count;
}

// 0x82A08560
const XuiHtmlElement* XuiHtmlElement::TextAt(int32_t index) const
{
    for (const XuiHtmlElement* child = firstChild; child; child = child->next)
    {
        const int32_t own = child->CharCount();
        if (own > 0 && own >= index)
            return child;
        if (const XuiHtmlElement* const found = child->TextAt(index - own))
            return found;
        index -= child->TotalCharCount();
    }
    return nullptr;
}

void XuiHtmlElement::AddBounds(XuiHtmlRect* bounds) const
{
    if (width > 0)
    {
        const bool empty = bounds->left == bounds->right;
        bounds->left = empty ? x : std::min(bounds->left, x);
        bounds->right = empty ? x + width : std::max(bounds->right, x + width);
    }
    if (height > 0)
    {
        const bool empty = bounds->top == bounds->bottom;
        bounds->top = empty ? y : std::min(bounds->top, y);
        bounds->bottom = empty ? y + height : std::max(bounds->bottom, y + height);
    }
    for (const XuiHtmlElement* child = firstChild; child; child = child->next)
        child->AddBounds(bounds);
}

// 0x82A08338
XuiHtmlRect XuiHtmlElement::BoundsInDocument() const
{
    XuiHtmlRect bounds;
    AddBounds(&bounds);
    for (const XuiHtmlElement* parent = this->parent; parent; parent = parent->parent)
    {
        bounds.left += parent->x;
        bounds.right += parent->x;
        bounds.top += parent->y;
        bounds.bottom += parent->y;
    }
    return bounds;
}

// 0x82A08098
XuiHtmlRect XuiHtmlElement::ClipToLocal(const XuiHtmlRect& clip) const
{
    XuiHtmlRect local;
    local.left = std::max(x, clip.left) - x;
    local.top = std::max(y, clip.top) - y + scroll;
    local.right = std::max(std::min(x + width, clip.right) - x, local.left);
    local.bottom = std::max(std::min(y + height, clip.bottom) - y + scroll, local.top);
    return local;
}

// 0x82A09738
int32_t XuiHtmlElement::DrawOwnText(void* dc, const Matrix44& parent, const XuiHtmlContext& context,
                                    const XuiHtmlRect& clip, uint32_t alpha, int32_t* charsLeft)
{
    const float scroll = y < clip.top ? static_cast<float>(clip.top - y) : 0.0f;
    const float rect[4] = {
        x < 0 ? static_cast<float>(-x) : 0.0f,
        0.0f,
        static_cast<float>(x + width < clip.right ? width : clip.right - x),
        static_cast<float>(y + height < clip.bottom ? height : clip.bottom - y),
    };
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    matrix.r[3].x = static_cast<float>(x);
    matrix.r[3].y = static_cast<float>(y) + scroll;
    matrix = Matrix44_Multiply(matrix, parent);
    ComObject_CallVf21(dc, &matrix);

    // 0x82A077A8
    XuiHtmlElement_util_82A530F8(dc, context.now.font);
    ComObject_CallVf31(dc, (context.now.colour & ~kOpaque) | alpha << 24);
    if (context.now.textStyle & kTextShadow)
        XuiHtmlElement_util_82A53168(dc, context.now.shadowColour);

    const int32_t count = std::min(*charsLeft, CharCount());
    XuiHtmlElement_util_82A4FE30(dc, documentText->c_str() + textStart + skippedSpaces, count, context.now.textStyle | kOneLine, 0, rect,
                                 scroll);
    *charsLeft -= count;
    return 0;
}

// 0x82A0B068
int32_t XuiHtmlElement::Draw(void* dc, const Matrix44& parent, XuiHtmlContext& context, const XuiHtmlRect& clip,
                             uint32_t alpha, int32_t* charsLeft)
{
    if (*charsLeft <= 0)
        return 0;
    if (kind == XuiHtmlKind::Text)
        return DrawOwnText(dc, parent, context, clip, alpha, charsLeft);

    if (style)
        context.PushStyle(*style);
    const XuiHtmlRect local = flags & kHtmlElementClips ? ClipToLocal(clip) : clip;
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    matrix.r[3].x = static_cast<float>(x);
    matrix.r[3].y = static_cast<float>(y) - static_cast<float>(scroll);
    matrix = Matrix44_Multiply(matrix, parent);
    if (style)
        ComObject_CallVf21(dc, &matrix);
    if (style && style->flags & kHtmlStyleBackground) // 0x82A09508
    {
        ComObject_CallVf31(dc, 0xFFFFFF | alpha << 24);
        void* brush = nullptr;
        Class820683B0_Create(style->backgroundColour, &brush);
        if (brush)
        {
            const float rect[4] = {static_cast<float>(local.left), static_cast<float>(local.top),
                                   static_cast<float>(local.right), static_cast<float>(local.bottom)};
            Common_util_82A54A80(dc, brush);
            ComObject_CallVf10(dc, rect);
            XuiBrush_Delete(brush);
        }
    }

    int32_t result = 0;
    for (XuiHtmlElement* child = firstChild; child && *charsLeft > 0 && result >= 0; child = child->next)
    {
        const bool outOfView = child->flags & kHtmlElementClips &&
                               (child->y + child->height < local.top || child->y >= local.bottom);
        if (outOfView)
            *charsLeft -= child->TotalCharCount();
        else if (!(child->flags & kHtmlElementHidden))
            result = child->Draw(dc, matrix, context, local, alpha, charsLeft);
    }
    if (style)
        context.PopStyle();
    return result;
}

// 0x82A0F6D0
std::unique_ptr<XuiHtmlDocument> XuiHtmlDocument_Parse(const char16_t* markup)
{
    auto document = std::make_unique<XuiHtmlDocument>();
    if (!Parser(markup, document.get()).Parse())
        return nullptr;
    return document;
}
