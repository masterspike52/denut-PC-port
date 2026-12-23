#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/math.h"
#include "xui/render.h"

// The documents XUI's HTML elements show: their markup's elements, laid out in lines. Offsets are the Xbox's.
// Tables, images, lists and links aren't supported: no text of the game has them, and theirs shows as plain text.

struct XuiHtmlRect
{
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;
};

// What an element changes in its text's look, 88 bytes on the Xbox.
struct XuiHtmlStyle
{
    uint32_t flags = 0;   // 0x00, the flags below
    void* font = nullptr; // 0x04, its font
    const char16_t* typeface = nullptr; // 0x08, its typeface
    uint32_t colour = 0;           // 0x0C, the text's colour
    int32_t size = 0;              // 0x10, the font's size
    uint32_t backgroundColour = 0; // 0x14, the colour behind it
    uint32_t shadowColour = 0;     // 0x18, its shadow's colour
    uint32_t alignment = 0;        // 0x1C, how its lines are aligned

    XuiHtmlStyle() = default;
    XuiHtmlStyle(const XuiHtmlStyle&) = delete;
    XuiHtmlStyle& operator=(const XuiHtmlStyle&) = delete;
    ~XuiHtmlStyle();                                                       // 0x82A07758
    int32_t SetFont(const char16_t* typeface, int32_t size, uint32_t flags); // 0x82A09268
};
constexpr uint32_t kHtmlStyleFont = 1;
constexpr uint32_t kHtmlStyleReset = 2; // the font's bold, italic and underline bits don't add to those before
constexpr uint32_t kHtmlStyleBold = 4;
constexpr uint32_t kHtmlStyleItalic = 8;
constexpr uint32_t kHtmlStyleUnderline = 0x10;
constexpr uint32_t kHtmlStyleSize = 0x20;
constexpr uint32_t kHtmlStyleTypeface = 0x40;
constexpr uint32_t kHtmlStyleShadow = 0x80;
constexpr uint32_t kHtmlStyleColour = 0x100;
constexpr uint32_t kHtmlStyleBackground = 0x200;
constexpr uint32_t kHtmlStyleShadowColour = 0x400;
constexpr uint32_t kHtmlStyleAlign = 0x800;

constexpr uint32_t kHtmlAlignLeft = 1;
constexpr uint32_t kHtmlAlignCentre = 2;
constexpr uint32_t kHtmlAlignRight = 4;
constexpr uint32_t kHtmlAlignMask = 7;

// The look the elements around a text give it, and the ones to go back to at their ends.
struct XuiHtmlValues
{
    void* font = nullptr;               // 0x1C, the font
    XuiFontMetrics metrics{};           // 0x20
    uint32_t fontFlags = 0;             // 0x38, its bold, italic and underline flags
    int32_t size = 0;                   // 0x3C, its size
    const char16_t* typeface = nullptr; // 0x40, its typeface
    uint32_t colour = 0xFFFFFFFF;       // 0x44, the colour
    uint32_t shadowColour = 0xFF000000; // 0x48, the shadow's
    uint32_t textStyle = 0;             // 0x4C, the text style: 1 with a shadow
    uint32_t alignment = 0;             // 0x50, how lines are aligned
};
struct XuiHtmlContext
{
    XuiHtmlValues now;
    std::vector<XuiHtmlValues> before;

    void PushStyle(const XuiHtmlStyle& style); // 0x82A0A9D0
    void PopStyle();                           // 0x82A0AB40
};

enum class XuiHtmlKind
{
    Plain,
    Text,
    Font,
    Bold,
    Italic,
    Underline,
    Shadow,
    Big,
    Small,
    Break,
    Body,
    Block,     // div
    Paragraph, // p, with a margin
    Heading,   // h1 to h6
};

struct XuiHtmlElement
{
    XuiHtmlKind kind = XuiHtmlKind::Plain;
    uint32_t flags = 4;                   // 0x04, the flags below
    XuiHtmlElement* parent = nullptr;     // 0x08, its parent
    XuiHtmlElement* firstChild = nullptr; // 0x0C, its first child
    XuiHtmlElement* lastChild = nullptr;  // 0x10, its last child
    XuiHtmlElement* next = nullptr;       // 0x14, the next element
    XuiHtmlElement* previous = nullptr;   // 0x18, the one before
    const std::u16string* documentText = nullptr; // 0x1C, the document's text
    int32_t textStart = 0; // 0x20, where a text starts in it
    int32_t textEnd = 0;   // 0x24, and ends
    std::u16string tag;    // 0x28, its tag and attributes
    std::vector<std::pair<std::u16string, std::u16string>> attributes;
    std::unique_ptr<XuiHtmlStyle> style; // 0x2C
    int32_t x = 0;                  // 0x30, where it is in its parent
    int32_t y = 0;                  // 0x34
    int32_t width = 0;              // 0x38, its size
    int32_t height = 0;             // 0x3C
    int32_t measuredWidth = 0;      // 0x40, the size it was measured with
    int32_t measuredHeight = 0;     // 0x44
    int32_t descent = 0;            // 0x50, its font's descent
    int32_t contentHeight = 0;      // 0x54, the height of what's in it
    int32_t scroll = 0;             // 0x58, how far it's scrolled up
    XuiHtmlElement* rest = nullptr; // 0x64, the rest of a text that was split between lines
    void* font = nullptr;           // 0x68, a text's font
    int32_t skippedSpaces = 0;      // 0x6C, how many spaces it leaves out at a line's start
    int32_t headingSize = 0;        // 0x84, a heading's font size

    XuiHtmlElement() = default;
    XuiHtmlElement(const XuiHtmlElement&) = delete;
    XuiHtmlElement& operator=(const XuiHtmlElement&) = delete;
    ~XuiHtmlElement(); // 0x82A0DC90, with its children

    void Append(XuiHtmlElement* child);
    void SetStyle(std::unique_ptr<XuiHtmlStyle> style); // 0x82A095E0
    // Makes the styles of the element and all in it.
    int32_t Layout(XuiHtmlContext& context); // 0x82A0AFD8
    void Reset(uint32_t what);               // 0x82A08020, bit 4 lets the fonts go
    int32_t Measure(XuiHtmlContext& context); // 0x82A0B2C8
    int32_t Position(const XuiHtmlRect& rect); // 0x82A0F7D0, lays everything in it out in lines
    // Draws at most charsLeft characters, and takes the ones drawn from it.
    int32_t Draw(void* dc, const Matrix44& parent, XuiHtmlContext& context, const XuiHtmlRect& clip, uint32_t alpha,
                 int32_t* charsLeft); // 0x82A0B068
    int32_t CharCount() const;                       // 0x82A0E050, of the element itself
    int32_t TotalCharCount() const;                  // 0x82A084B0
    const XuiHtmlElement* TextAt(int32_t index) const; // 0x82A08560, the element with the index'th character
    XuiHtmlRect BoundsInDocument() const;            // 0x82A08338

    int32_t Split(int32_t index);     // 0x82A0EB78, moves the rest of a text into a new element
    int32_t MeasureText(void* font);  // 0x82A087B0

private:
    int32_t UpdateStyle(const XuiHtmlValues& now);
    void MergePieces(); // 0x82A08828
    int32_t DrawOwnText(void* dc, const Matrix44& parent, const XuiHtmlContext& context, const XuiHtmlRect& clip,
                        uint32_t alpha, int32_t* charsLeft); // 0x82A09738
    XuiHtmlRect ClipToLocal(const XuiHtmlRect& clip) const; // 0x82A08098
    void AddBounds(XuiHtmlRect* bounds) const;
};
constexpr uint32_t kHtmlElementBlock = 1;
constexpr uint32_t kHtmlElementText = 2;
constexpr uint32_t kHtmlElementContainer = 4; // it takes no place itself
constexpr uint32_t kHtmlElementHidden = 8;
constexpr uint32_t kHtmlElementNewLine = 0x10;
constexpr uint32_t kHtmlElementClips = 0x40;

struct XuiHtmlDocument
{
    std::u16string text;
    std::unique_ptr<XuiHtmlElement> root;
};
// The document of the markup, or null when it's malformed.
std::unique_ptr<XuiHtmlDocument> XuiHtmlDocument_Parse(const char16_t* markup); // 0x82A0F6D0
