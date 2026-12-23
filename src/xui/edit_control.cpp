#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/ui.h"
#include "platform/platform.h"
#include "xui/controls.h"

// XuiEdit, text that's typed in or only scrolled through, and the XuiCaret it shows.

void* g_xuiEditClass = nullptr;
void* g_xuiCaretClass = nullptr;

namespace
{
constexpr uint32_t kGetLineStart = 44;  // XuiEditPair: the line, then its first character
constexpr uint32_t kInsertText = 45;    // XuiEditInsertion
constexpr uint32_t kDeleteText = 46;    // XuiEditPair: the first character and how many
constexpr uint32_t kGetCaret = 2026;    // uint32_t
constexpr uint32_t kSetCaret = 2027;    // uint32_t
constexpr uint32_t kGetTopLine = 2029;  // XuiEditPair: the line, and set to ask for where it is, not where it scrolls to
constexpr uint32_t kScrollToLine = 2030; // XuiEditPair: the line, and set to scroll there smoothly
constexpr uint32_t kGetLineCount = 2031; // XuiEditLineCount

constexpr uint32_t kScrollTimer = 0xAABBCCDD;
constexpr uint32_t kScrollPeriod = 16;
constexpr float kLongestStep = 33.333332f; // flt_820651A8
constexpr float kNearlyThere = 0.001f;
constexpr int32_t kScrollBy = 5; // the characters a line's text moves by when the caret leaves the view
constexpr uint32_t kMostCharacters = 65534;
constexpr uint32_t kBackspace = 8;
constexpr uint32_t kKeyClear = 12;

constexpr int32_t kErrorNotImplemented = static_cast<int32_t>(0x80004001u);
constexpr int32_t kErrorAtTheEnd = static_cast<int32_t>(0x80070019u);

// Text styles.
constexpr uint32_t kCutOneLine = 0x30;
constexpr uint32_t kEllipsis = 0x4000;
constexpr uint32_t kStylesKept = 0xFFFFDFCF;
constexpr uint32_t kManyLines = 0x2000;

// A scroll end's states.
constexpr int32_t kNothingMore = 0;
constexpr int32_t kMore = 1;
constexpr int32_t kScrolling = 2;

struct XuiEditPair
{
    uint32_t first;  // 0x00
    uint32_t second; // 0x04
};

struct XuiEditInsertion
{
    uint32_t index;       // 0x00, where
    const char16_t* text; // 0x04, what
};

struct XuiEditLineCount
{
    int32_t kind;              // 0x00, 0 every line, 1 the lines in view, 2 the lines that fit
    int32_t count;             // 0x04, the answer
    int32_t countsFromCurrent; // 0x08, for 1: set for the lines in view now, not where it scrolls to
};

struct XuiEditScrollEnd // 16 bytes on the Xbox
{
    void* element = nullptr;       // 0x00
    int32_t shownState = 0;        // 0x04, the state shown
    int32_t nextState = 0;         // 0x08, the state it's to show once it has shown scrolling
    bool hasShownScrolling = true; // 0x0C, set once it has
};

struct XuiEditFields
{
    void* object = nullptr;           // 0x00
    XuiEditScrollEnd scrollLeft;      // 0x04, "ScrollLeft"
    XuiEditScrollEnd scrollRight;     // 0x14, "ScrollRight"
    XuiEditScrollEnd scrollUp;        // 0x24, "ScrollUp"
    XuiEditScrollEnd scrollDown;      // 0x34, "ScrollDown"
    void* caret = nullptr;            // 0x54, "Caret"
    void* textElement = nullptr;      // 0x58, "Text"
    int32_t hasText = 0;              // 0x5C, whether it has a text
    uint32_t textStyle = 0;           // 0x60, the presenter's text style
    char16_t* allowedChars = nullptr; // 0x64, "AllowedChars"
    char16_t* passwordChar = nullptr; // 0x68, "PasswordChar"
    int32_t caretOffset = 0;          // 0x6C, the caret, from the first character shown
    uint32_t firstLine = 0;           // 0x70, the first line shown
    int32_t firstCharacter = 0;       // 0x74, the first character shown
    int32_t* lineStarts = nullptr;    // 0x78, the lines' first characters
    int32_t lineCount = 0;            // 0x7C, how many lines
    int32_t lineSpacing = 0;          // 0x80, the presenter's line spacing
    int32_t fontLineHeight = 0;       // 0x84, the font's line height
    int32_t lineHeight = 0;           // 0x88, a line's height
    uint32_t textLimit = kMostCharacters; // 0x90, "TextLimit"
    uint32_t flags = 0;               // 0x94, the flags below
    float scroll = 0.0f;              // 0x9C, how far it's scrolled down
    float scrollTarget = 0.0f;        // 0xA0, where it scrolls to
    float maxScroll = 0.0f;           // 0xA4, the furthest it can
    float scrollSpeed = 0.0f;         // 0xA8, the speed: a second with SmoothScroll, else a step
    float scrollBaseSpeed = 3.0f;     // 0xAC, the first one, in lines
    float scrollAcceleration = 0.02f; // 0xB0, how much faster at each step
    float scrollMaxSpeed = 20.0f;     // 0xB4, the most, in lines
    uint32_t scrollTime = 0;          // 0xB8, when it last moved
    bool isTimerRunning = false;      // 0xBC, set while the timer runs
    float viewWidth = 0.0f;           // 0xC0, the presenter's width
    float viewHeight = 0.0f;          // 0xC4, and height
    float textHeight = 0.0f;          // 0xC8, the text's height
    float textWidth = 0.0f;           // 0xCC, and width
};
constexpr uint32_t kEditReadOnly = 1;
constexpr uint32_t kEditMultiline = 2;
constexpr uint32_t kEditSmoothScroll = 4;

struct XuiEditRange // characters that can be typed
{
    char16_t first;
    char16_t last;
};

struct XuiEditData : XuiEditFields // 208 bytes on the Xbox
{
    std::u16string text;              // 0x5C
    std::u16string shown;             // after it in the same block: from firstCharacter, or as many password characters
    std::vector<XuiEditRange> ranges; // 0x98

    ~XuiEditData()
    {
        XuiFree(allowedChars);
        XuiFree(passwordChar);
        XuiFree(lineStarts);
    }
};

bool IsReadOnly(const XuiEditData* edit)
{
    return (edit->flags & kEditReadOnly) != 0;
}

bool IsMultiline(const XuiEditData* edit)
{
    return (edit->flags & kEditMultiline) != 0;
}

bool IsSmooth(const XuiEditData* edit)
{
    return (edit->flags & kEditSmoothScroll) != 0;
}

bool IsNear(float value, float other)
{
    return value > other - kNearlyThere && value < other + kNearlyThere;
}

float LineHeight(const XuiEditData* edit)
{
    return static_cast<float>(edit->lineHeight);
}

// The line at a height; the Xbox traps when lines have no height yet.
uint32_t LineAt(const XuiEditData* edit, float y)
{
    return edit->lineHeight > 0 ? static_cast<uint32_t>(static_cast<int32_t>(y)) / static_cast<uint32_t>(edit->lineHeight) : 0;
}

// The caret from the text's start.
uint32_t CaretOf(const XuiEditData* edit)
{
    return static_cast<uint32_t>(edit->caretOffset + edit->firstCharacter);
}

// 0x82A34D18
void XuiEdit_UpdateScrollEnd(XuiEditScrollEnd* end)
{
    if (!end->element || end->shownState == end->nextState)
        return;
    if (end->nextState == kScrolling)
        end->hasShownScrolling = false;
    else if (!end->hasShownScrolling)
        return;
    end->shownState = end->nextState;
    XuiHtmlControl_SetScrollEndState(end->element, end->nextState);
}

void ShowScrollEnd(XuiEditScrollEnd* end, int32_t state)
{
    end->nextState = state;
    XuiEdit_UpdateScrollEnd(end);
}

// 0x82A2E618
void XuiEdit_shared_82A2E618(XuiEditData* edit)
{
    if (!edit->hasText)
        return;
    const size_t first = std::min<size_t>(static_cast<uint32_t>(edit->firstCharacter), edit->text.size());
    if (edit->passwordChar)
        edit->shown.assign(edit->text.size() - first, *edit->passwordChar);
    else
        edit->shown.assign(edit->text, first);
}

// 0x82A3A510. Places the caret, takes the text from the first line shown and shows whether there's more.
int32_t XuiEdit_shared_82A3A510(XuiEditData* edit)
{
    void* const font = edit->textElement ? XuiTextPresenter_GetFont(edit->textElement) : nullptr;
    if (!font)
        return 0;
    if (edit->caret && !IsReadOnly(edit) && XuiControlIsEnabled(edit->object))
    {
        Vec4 position{};
        XuiElementGetPosition(edit->caret, &position);
        float rect[4] = {};
        XuiEdit_util_82A50220(font, edit->hasText ? edit->shown.c_str() : nullptr, edit->caretOffset, edit->textStyle,
                              edit->lineSpacing, rect);
        position.x = rect[2];
        XuiElement_SetPositionFromHandle(edit->caret, &position);
    }

    edit->firstLine = LineAt(edit, edit->scroll);
    if (IsMultiline(edit))
    {
        if (edit->lineStarts && edit->firstLine < static_cast<uint32_t>(edit->lineCount)
            && edit->firstCharacter != edit->lineStarts[edit->firstLine])
        {
            edit->firstCharacter = edit->lineStarts[edit->firstLine];
            XuiEdit_shared_82A2E618(edit);
        }
        return 0;
    }

    float rect[4] = {0.0f, 0.0f, edit->viewWidth, edit->viewHeight};
    XuiEdit_util_82A50220(font, edit->hasText ? edit->shown.c_str() : nullptr, -1, edit->textStyle, edit->lineSpacing, rect);
    const bool moreRight = rect[2] > edit->viewWidth;
    const bool moreLeft = edit->firstCharacter != 0;
    XuiElementSetShow(edit->scrollLeft.element, moreLeft || moreRight);
    ShowScrollEnd(&edit->scrollLeft, moreLeft ? kMore : kNothingMore);
    XuiElementSetShow(edit->scrollRight.element, moreLeft || moreRight);
    ShowScrollEnd(&edit->scrollRight, moreRight ? kMore : kNothingMore);
    XuiElementSetShow(edit->scrollUp.element, 0);
    XuiElementSetShow(edit->scrollDown.element, 0);
    return 0;
}

// 0x82A34DB0
void XuiEdit_shared_helper(XuiEditData* edit, void* font)
{
    XuiFree(edit->lineStarts);
    edit->lineStarts = nullptr;
    edit->lineCount = 0;
    const float rect[4] = {0.0f, 0.0f, edit->viewWidth, edit->viewHeight};
    XuiEdit_util_82A503A0(font, edit->text.c_str(), -1, edit->textStyle, edit->lineSpacing, 1, rect, &edit->lineCount,
                          &edit->lineStarts);
}

// 0x82A3A830. Measures the text again for the presenter's font and size.
void XuiEdit_shared_82A3A830(XuiEditData* edit)
{
    void* const font = edit->textElement ? XuiTextPresenter_GetFont(edit->textElement) : nullptr;
    if (font)
    {
        edit->textStyle = XuiTextPresenter_GetTextStyle(edit->textElement);
        edit->lineSpacing = XuiObject_XuiGetInstance_wrapper_82A24B90(edit->textElement);
        XuiFont_GetLineHeight(font, &edit->fontLineHeight);
        edit->lineHeight = edit->lineSpacing + edit->fontLineHeight;
        XuiElementGetBounds(edit->textElement, &edit->viewWidth, &edit->viewHeight);
    }
    else
    {
        edit->viewWidth = 0.0f;
        edit->viewHeight = 0.0f;
        edit->textStyle = 0;
        edit->fontLineHeight = 0;
        edit->lineSpacing = 0;
    }
    XuiEdit_shared_82A2E618(edit);
    if (edit->hasText && font)
        XuiEdit_shared_helper(edit, font);

    edit->maxScroll = 0.0f;
    if (edit->lineHeight)
    {
        const float height = LineHeight(edit);
        edit->maxScroll = std::max(static_cast<float>(edit->lineCount) * height - height * std::floor(edit->viewHeight / height),
                               0.0f);
    }

    edit->textWidth = 0.0f;
    edit->textHeight = 0.0f;
    if (edit->hasText && font)
    {
        float rect[4] = {0.0f, 0.0f, edit->viewWidth, edit->viewHeight};
        XuiEdit_util_82A50220(font, edit->text.c_str(), -1, edit->textStyle, edit->lineSpacing, rect);
        edit->textWidth = rect[2] - rect[0];
        edit->textHeight = rect[3] - rect[1];
    }
    if (IsMultiline(edit))
    {
        const int32_t scrolls = edit->textHeight > edit->viewHeight;
        XuiElementSetShow(edit->scrollUp.element, scrolls);
        XuiElementSetShow(edit->scrollDown.element, scrolls);
        XuiElementSetShow(edit->scrollLeft.element, 0);
        XuiElementSetShow(edit->scrollRight.element, 0);
    }
    XuiEdit_shared_82A3A510(edit);
    if (IsMultiline(edit) && edit->maxScroll > 0.0f)
    {
        edit->scrollDown.hasShownScrolling = true;
        ShowScrollEnd(&edit->scrollDown, IsNear(edit->scroll, edit->maxScroll) ? kNothingMore : kMore);
        edit->scrollUp.hasShownScrolling = true;
        ShowScrollEnd(&edit->scrollUp, IsNear(edit->scroll, 0.0f) ? kNothingMore : kMore);
    }
}

// 0x82A34E48
void XuiEdit_FindVisualParts(XuiEditData* edit)
{
    edit->caret = nullptr;
    edit->textElement = nullptr;
    void* visual = nullptr;
    XuiControlGetVisual(edit->object, &visual);
    if (!visual)
        return;
    XuiElementGetChildById(visual, u"Caret", &edit->caret);
    XuiElementGetChildById(visual, u"Text", &edit->textElement);
    XuiElementGetChildById(visual, u"ScrollLeft", &edit->scrollLeft.element);
    XuiElementGetChildById(visual, u"ScrollRight", &edit->scrollRight.element);
    XuiElementGetChildById(visual, u"ScrollUp", &edit->scrollUp.element);
    XuiElementGetChildById(visual, u"ScrollDown", &edit->scrollDown.element);
    const uint32_t style = XuiTextPresenter_GetTextStyle(edit->textElement) & kStylesKept;
    XuiTextPresenter_SetTextStyle(edit->textElement, style | (IsMultiline(edit) ? kManyLines : kCutOneLine));
    XuiElementSetShow(edit->caret, !IsReadOnly(edit) && XuiControlIsEnabled(edit->object));
}

// Changing how it works.

// 0x82A34C98
int32_t XuiEditData_SetReadOnly(XuiEditData* edit, int32_t readOnly)
{
    if ((IsMultiline(edit) || IsSmooth(edit)) && !readOnly)
        return kErrorNotImplemented;
    if (readOnly)
        edit->flags |= kEditReadOnly;
    else
        edit->flags &= ~kEditReadOnly;
    XuiElementSetShow(edit->caret, !readOnly);
    return 0;
}

// 0x82A3D248. Text of many lines can only be read.
int32_t XuiEditData_SetMultiline(XuiEditData* edit, int32_t multiline)
{
    if (IsSmooth(edit) && !multiline)
        return kErrorNotImplemented;
    const uint32_t style = XuiTextPresenter_GetTextStyle(edit->textElement) & kStylesKept;
    if (multiline)
        edit->flags |= kEditReadOnly | kEditMultiline;
    else
        edit->flags &= ~kEditMultiline;
    XuiTextPresenter_SetTextStyle(edit->textElement, style | (multiline ? kManyLines : kCutOneLine));
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A3D300
int32_t XuiEditData_SetSmoothScroll(XuiEditData* edit, int32_t smooth)
{
    if (smooth)
    {
        XuiEditData_SetReadOnly(edit, 1);
        XuiEditData_SetMultiline(edit, 1);
        edit->flags |= kEditSmoothScroll;
    }
    else
    {
        edit->flags &= ~kEditSmoothScroll;
    }
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A3D368
int32_t XuiEditData_SetPasswordChar(XuiEditData* edit, const char16_t* text)
{
    const char16_t first[2] = {text ? *text : u'\0', u'\0'};
    const int32_t result = XuiClass_XuiCopyString(&edit->passwordChar, text ? first : nullptr);
    return result < 0 ? result : XuiEdit_shared_82A3A510(edit);
}

// 0x82A3D3D8
int32_t XuiEditData_SetTextLimit(XuiEditData* edit, uint32_t limit)
{
    edit->textLimit = limit;
    if (limit < edit->text.size())
        edit->text.resize(limit);
    if (limit < CaretOf(edit))
        edit->caretOffset = static_cast<int32_t>(limit) - edit->firstCharacter;
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A2D3E0. Characters, and ranges of them with a '-' between.
int32_t XuiEdit_ParseAllowedChars(std::vector<XuiEditRange>* ranges, std::u16string_view text)
{
    ranges->clear();
    char16_t pending = 0;
    bool range = false;
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char16_t character = text[i];
        if (character == u'-' && i != text.size() - 1)
        {
            if (range || !pending)
            {
                ranges->clear();
                return kXuiErrorArgument;
            }
            range = true;
            continue;
        }
        if (range && character != u'-')
        {
            if (pending > character)
            {
                ranges->clear();
                return kXuiErrorArgument;
            }
            ranges->push_back({pending, character});
            pending = 0;
            range = false;
            continue;
        }
        if (pending)
            ranges->push_back({pending, pending});
        pending = character;
    }
    if (pending)
        ranges->push_back({pending, pending});
    return 0;
}

// 0x82A2E5A8
int32_t XuiEditData_SetAllowedChars(XuiEditData* edit, const char16_t* text)
{
    XuiFree(edit->allowedChars);
    edit->allowedChars = nullptr;
    if (!text)
        return 0;
    int32_t result = XuiEdit_ParseAllowedChars(&edit->ranges, text);
    if (result < 0)
        return result;
    result = XuiClass_XuiCopyString(&edit->allowedChars, text);
    if (result < 0)
        edit->ranges.clear();
    return result;
}

// 0x82A3DD20
int32_t XuiEditData_SetText(XuiEditData* edit, const char16_t* text)
{
    const std::u16string_view characters = text ? std::u16string_view(text) : std::u16string_view();
    if (characters.size() > edit->textLimit)
        return kXuiErrorArgument;
    std::u16string copy(characters); // the text given can be its own
    edit->text = std::move(copy);
    edit->shown.clear();
    edit->hasText = text != nullptr;
    edit->caretOffset = 0;
    edit->firstLine = 0;
    edit->firstCharacter = 0;
    XuiEdit_shared_82A3A830(edit);
    return XuiEdit_shared_82A3A510(edit);
}

// The caret, and scrolling one line's text sideways.

// 0x82A3D420
void XuiEdit_shared_helper_82A3D420(XuiEditData* edit)
{
    if (!XuiControlIsEnabled(edit->object))
        return;
    edit->firstCharacter -= kScrollBy;
    edit->caretOffset = IsReadOnly(edit) ? 0 : edit->caretOffset + kScrollBy;
    XuiEdit_shared_82A2E618(edit);
    XuiEdit_shared_82A3A510(edit);
    ShowScrollEnd(&edit->scrollLeft, kScrolling);
}

// 0x82A3D4C0
void XuiEdit_shared_helper_82A3D4C0(XuiEditData* edit)
{
    if (!XuiControlIsEnabled(edit->object))
        return;
    edit->firstCharacter += kScrollBy;
    edit->caretOffset = IsReadOnly(edit) ? 0 : edit->caretOffset - kScrollBy;
    XuiEdit_shared_82A2E618(edit);
    XuiEdit_shared_82A3A510(edit);
    ShowScrollEnd(&edit->scrollRight, kScrolling);
}

// 0x82A3DAF0
int32_t XuiEdit_shared_82A3DAF0(XuiEditData* edit)
{
    if (!edit->hasText || !XuiControlIsEnabled(edit->object) || (!edit->caretOffset && !edit->firstCharacter))
        return kXuiErrorUnexpected;
    if (!IsReadOnly(edit))
    {
        if (edit->caretOffset == 1 && edit->firstCharacter)
            XuiEdit_shared_helper_82A3D420(edit);
        --edit->caretOffset;
        return XuiEdit_shared_82A3A510(edit);
    }
    if (IsMultiline(edit) || !edit->firstCharacter)
        return kXuiErrorUnexpected;
    XuiEdit_shared_helper_82A3D420(edit);
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A3DBD0
int32_t XuiEdit_shared_82A3DBD0(XuiEditData* edit)
{
    if (!edit->hasText || !XuiControlIsEnabled(edit->object) || CaretOf(edit) >= edit->text.size())
        return kXuiErrorUnexpected;
    void* const font = XuiTextPresenter_GetFont(edit->textElement);
    if (!font)
        return kXuiErrorUnexpected;
    float rect[4] = {0.0f, 0.0f, edit->viewWidth, edit->viewHeight};
    auto count = static_cast<int32_t>(edit->shown.size());
    if (IsReadOnly(edit))
    {
        if (IsMultiline(edit))
            return kXuiErrorUnexpected;
        XuiEdit_util_82A50220(font, edit->shown.c_str(), count, edit->textStyle, edit->lineSpacing, rect);
        if (rect[2] <= edit->viewWidth)
            return kXuiErrorUnexpected;
    }
    else
    {
        ++edit->caretOffset;
        count = std::min(count, edit->caretOffset + 1);
        XuiEdit_util_82A50220(font, edit->shown.c_str(), count, edit->textStyle, edit->lineSpacing, rect);
        if (rect[2] <= edit->viewWidth)
            return XuiEdit_shared_82A3A510(edit);
    }
    XuiEdit_shared_helper_82A3D4C0(edit);
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A3ECD0
int32_t XuiEdit_shared_82A3ECD0(XuiEditData* edit, uint32_t caret)
{
    if (IsReadOnly(edit) || !XuiControlIsEnabled(edit->object))
        return kXuiErrorUnexpected;
    if (!edit->hasText)
        return kXuiErrorArgument;
    if (!edit->textElement)
        return kXuiErrorUnexpected;
    if (caret > edit->text.size())
        return kXuiErrorArgument;
    int32_t result = 0;
    while (result >= 0 && caret < CaretOf(edit))
        result = XuiEdit_shared_82A3DAF0(edit);
    while (result >= 0 && caret > CaretOf(edit))
        result = XuiEdit_shared_82A3DBD0(edit);
    return std::min(result, 0);
}

// 0x82A42FA8
int32_t XuiEdit_InsertChars(XuiEditData* edit, uint32_t index, std::u16string_view characters)
{
    if (IsReadOnly(edit) || !XuiControlIsEnabled(edit->object))
        return kXuiErrorUnexpected;
    if (edit->text.size() + characters.size() > edit->textLimit || index > edit->text.size())
        return kXuiErrorArgument;
    edit->text.insert(index, characters);
    edit->hasText = 1;
    XuiEdit_shared_82A2E618(edit);
    const uint32_t caret = CaretOf(edit);
    if (index <= caret)
        XuiEdit_shared_82A3ECD0(edit, caret + static_cast<uint32_t>(characters.size()));
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A43100
int32_t XuiEdit_DeleteChars(XuiEditData* edit, uint32_t index, uint32_t count)
{
    if (IsReadOnly(edit) || !XuiControlIsEnabled(edit->object))
        return 0;
    if (index > edit->text.size() || count > edit->text.size() - index)
        return kXuiErrorArgument;
    edit->text.erase(index, count);
    XuiEdit_shared_82A2E618(edit);
    const uint32_t caret = CaretOf(edit);
    if (caret > index)
        XuiEdit_shared_82A3ECD0(edit, caret - count);
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A431D0
void XuiEdit_Backspace(XuiEditData* edit)
{
    if (CaretOf(edit) && XuiControlIsEnabled(edit->object))
        XuiEdit_DeleteChars(edit, CaretOf(edit) - 1, 1);
}

// Scrolling many lines.

// 0x82A2E6E0
void XuiEdit_shared(XuiEditData* edit)
{
    if (edit->isTimerRunning)
        return;
    edit->scrollTime = platform::TickCount();
    XuiSetTimer(edit->object, kScrollTimer, kScrollPeriod);
    edit->isTimerRunning = true;
}

bool CanScroll(const XuiEditData* edit)
{
    return edit->hasText && IsReadOnly(edit) && IsMultiline(edit);
}

// 0x82A3D560
int32_t XuiEdit_ObjectProc_helper_82A3D560(XuiEditData* edit, uint32_t line, uint32_t smooth)
{
    if (!CanScroll(edit))
        return kXuiErrorUnexpected;
    if (line >= static_cast<uint32_t>(edit->lineCount))
        return kXuiErrorArgument;
    edit->scrollTarget = static_cast<float>(static_cast<uint32_t>(edit->lineHeight) * line);
    if (smooth)
    {
        const float speed = edit->scrollBaseSpeed * LineHeight(edit);
        const bool down = edit->scrollTarget >= edit->scroll;
        edit->scrollSpeed = down ? speed : -speed;
        ShowScrollEnd(down ? &edit->scrollDown : &edit->scrollUp, kScrolling);
        ShowScrollEnd(down ? &edit->scrollUp : &edit->scrollDown, kMore);
        XuiEdit_shared(edit);
    }
    else
    {
        edit->scroll = edit->scrollTarget;
        ShowScrollEnd(&edit->scrollUp, IsNear(edit->scroll, 0.0f) ? kNothingMore : kMore);
        ShowScrollEnd(&edit->scrollDown, IsNear(edit->scroll, edit->maxScroll) ? kNothingMore : kMore);
    }
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A3D730. The Xbox can also jump up a line at once, which nothing asks for.
int32_t XuiEdit_ObjectProc_helper_82A3D730(XuiEditData* edit)
{
    if (!CanScroll(edit) || !XuiControlIsEnabled(edit->object))
        return kXuiErrorUnexpected;
    if (IsNear(edit->scroll, 0.0f))
        return kErrorAtTheEnd;
    if (IsSmooth(edit))
    {
        edit->scrollTarget = 0.0f;
        if (edit->scrollSpeed >= 0.0f)
            edit->scrollSpeed = -(LineHeight(edit) * edit->scrollBaseSpeed);
    }
    else
    {
        edit->scrollTarget = std::max(edit->scrollTarget - LineHeight(edit), 0.0f);
        edit->scrollSpeed = -LineHeight(edit);
    }
    XuiEdit_shared(edit);
    ShowScrollEnd(&edit->scrollUp, kScrolling);
    ShowScrollEnd(&edit->scrollDown, kMore);
    return XuiEdit_shared_82A3A510(edit);
}

// 0x82A3D910
int32_t XuiEdit_ObjectProc_helper_82A3D910(XuiEditData* edit)
{
    if (!CanScroll(edit) || !XuiControlIsEnabled(edit->object))
        return kXuiErrorUnexpected;
    if (IsNear(edit->scroll, edit->maxScroll))
        return kErrorAtTheEnd;
    if (IsSmooth(edit))
    {
        edit->scrollTarget = edit->maxScroll;
        if (edit->scrollSpeed <= 0.0f)
            edit->scrollSpeed = LineHeight(edit) * edit->scrollBaseSpeed;
    }
    else
    {
        edit->scrollTarget = std::min(edit->scrollTarget + LineHeight(edit), edit->maxScroll);
        edit->scrollSpeed = LineHeight(edit);
    }
    XuiEdit_shared(edit);
    ShowScrollEnd(&edit->scrollDown, kScrolling);
    ShowScrollEnd(&edit->scrollUp, kMore);
    return XuiEdit_shared_82A3A510(edit);
}

// Inlined twice in 0x82A43298: has the scrolling in that direction stop at the next line.
void StopAtNextLine(XuiEditData* edit, bool down)
{
    if (down ? edit->scrollSpeed <= 0.0f : edit->scrollSpeed >= 0.0f)
        return;
    const float line = static_cast<float>((LineAt(edit, edit->scroll) + (down ? 1u : 0u))
                                          * static_cast<uint32_t>(edit->lineHeight));
    edit->scrollTarget = down ? std::min(line, edit->maxScroll) : line;
}

// 0x82A3AB68. A step of the scrolling.
void XuiEdit_ObjectProc_helper_82A3AB68(XuiEditData* edit)
{
    const float speed = edit->scrollSpeed;
    if (IsSmooth(edit) && speed != 0.0f)
    {
        const uint32_t now = platform::TickCount();
        const float elapsed = std::min(static_cast<float>(now - edit->scrollTime), kLongestStep);
        edit->scrollTime = now;
        edit->scroll += elapsed * 0.001f * speed;
    }
    else
    {
        edit->scroll += speed;
    }
    if (speed == 0.0f)
        return;

    if (speed > 0.0f ? edit->scroll >= edit->scrollTarget : edit->scroll <= edit->scrollTarget)
    {
        edit->scroll = edit->scrollTarget;
        edit->scrollSpeed = 0.0f;
        XuiKillTimer(edit->object, kScrollTimer);
        edit->isTimerRunning = false;
        if (speed > 0.0f)
            ShowScrollEnd(&edit->scrollDown, IsNear(edit->scroll, edit->maxScroll) ? kNothingMore : kMore);
        else
            ShowScrollEnd(&edit->scrollUp, IsNear(edit->scroll, 0.0f) ? kNothingMore : kMore);
    }
    XuiEdit_shared_82A3A510(edit);
    if (!IsSmooth(edit))
        return;
    const float most = LineHeight(edit) * edit->scrollMaxSpeed;
    edit->scrollSpeed = std::clamp(edit->scrollSpeed + edit->scrollAcceleration * edit->scrollSpeed, -most, most);
}

// Messages.

int32_t OnGetText(XuiEditData* edit, XuiGetTextData* data)
{
    if (!data->forDisplay)
    {
        data->text = edit->hasText ? edit->text.c_str() : nullptr;
        return 0;
    }
    data->text = edit->hasText ? edit->shown.c_str() : nullptr;
    data->scroll = edit->scroll - static_cast<float>(static_cast<int32_t>(edit->firstLine) * edit->lineHeight);
    if (!IsReadOnly(edit))
        data->style &= ~kEllipsis;
    data->runCount = 0;
    data->runs = nullptr;
    return 0;
}

int32_t OnKeyDown(XuiEditData* edit, XuiMessage* message)
{
    const auto* const key = static_cast<const XuiKeyData*>(message->payload);
    if (key->character) // its character comes in a message of its own
    {
        message->isHandled = 1;
        return 0;
    }
    if (!edit->hasText)
        return 0;
    int32_t result = 0;
    switch (XuiInput_GetNavDirection(key, 1))
    {
    case kXuiKeyLeft:
        result = XuiEdit_shared_82A3DAF0(edit);
        break;
    case kXuiKeyRight:
        result = XuiEdit_shared_82A3DBD0(edit);
        break;
    case kXuiKeyUp:
        result = XuiEdit_ObjectProc_helper_82A3D730(edit);
        break;
    case kXuiKeyDown:
        result = XuiEdit_ObjectProc_helper_82A3D910(edit);
        break;
    default:
        if (key->key != kKeyClear)
            return 0;
        XuiEditData_SetText(edit, nullptr);
        break;
    }
    if (result >= 0)
        message->isHandled = 1;
    return 0;
}

int32_t OnKeyUp(XuiEditData* edit, XuiMessage* message)
{
    const auto* const key = static_cast<const XuiKeyData*>(message->payload);
    if (key->character)
    {
        message->isHandled = 1;
        return 0;
    }
    if (!edit->hasText)
        return 0;
    const int32_t direction = XuiInput_GetNavDirection(key, 0);
    if (direction == kXuiKeyUp || direction == kXuiKeyDown)
    {
        StopAtNextLine(edit, direction == kXuiKeyDown);
        message->isHandled = 1;
    }
    return 0;
}

int32_t OnChar(XuiEditData* edit, XuiMessage* message)
{
    const char16_t character = static_cast<const XuiCharData*>(message->payload)->character;
    message->isHandled = 1;
    if (character == kBackspace)
    {
        XuiEdit_Backspace(edit);
        return 0;
    }
    if (character < u' ')
        return 0;
    const auto allows = [character](const XuiEditRange& range) {
        return character >= range.first && character <= range.last;
    };
    if (edit->ranges.empty() || std::any_of(edit->ranges.begin(), edit->ranges.end(), allows))
        XuiEdit_InsertChars(edit, CaretOf(edit), {&character, 1}); // 0x82A43240
    return 0;
}

// A scroll end has shown its scrolling.
int32_t OnNotify(XuiEditData* edit, XuiMessage* message)
{
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    if (notify->kind != kXnScrollEnd)
        return 0;
    message->isHandled = 1;
    for (XuiEditScrollEnd* const end : {&edit->scrollLeft, &edit->scrollRight, &edit->scrollUp, &edit->scrollDown})
    {
        if (notify->source != end->element)
            continue;
        end->hasShownScrolling = true;
        XuiEdit_UpdateScrollEnd(end);
        break;
    }
    return 0;
}

int32_t OnInit(XuiEditData* edit)
{
    void* visual = nullptr;
    XuiControlGetVisual(edit->object, &visual);
    if (!visual)
    {
        XuiMessage message{};
        XuiObject_XuiMessage_82A661E0(&message, kXmInitResources);
        XuiSendMessage(XuiGetOuter(edit->object), &message);
    }
    XuiEdit_FindVisualParts(edit);
    XuiEdit_shared_82A3A830(edit);
    return 0;
}

int32_t OnGetLineCount(const XuiEditData* edit, XuiEditLineCount* data)
{
    const int32_t fits = edit->lineHeight > 0 ? static_cast<int32_t>(edit->viewHeight / LineHeight(edit)) : 0;
    switch (data->kind)
    {
    case 0:
        data->count = edit->lineCount;
        return 0;
    case 1:
        data->count = std::min(
            edit->lineCount - static_cast<int32_t>(LineAt(edit, data->countsFromCurrent ? edit->scroll : edit->scrollTarget)), fits);
        return 0;
    case 2:
        data->count = fits;
        return 0;
    default:
        return kXuiErrorArgument;
    }
}

int32_t OnSmoothScroll(XuiEditData* edit, uint32_t id, XuiSmoothScrollData* data)
{
    if (data->unk00)
        return kXuiErrorArgument;
    if (id == kXm2034)
    {
        *data = {0, IsSmooth(edit), edit->scrollBaseSpeed, edit->scrollAcceleration, edit->scrollMaxSpeed, edit->scrollSpeed};
        return 0;
    }
    if (!(data->maxSpeed > 0.0f && data->baseSpeed > 0.0f && data->acceleration >= 0.0f))
        return kXuiErrorArgument;
    XuiEditData_SetSmoothScroll(edit, data->isSmooth);
    edit->scrollMaxSpeed = data->maxSpeed;
    edit->scrollBaseSpeed = data->baseSpeed;
    edit->scrollAcceleration = data->acceleration;
    return 0;
}

// 0x82A43298
int32_t XuiEdit_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const edit = static_cast<XuiEditData*>(instance);
    void* const data = message->payload;
    void* base = nullptr;
    switch (message->id)
    {
    case kXmSkinChanged:
        XuiGetBaseObject(object, &base);
        XuiSendMessage(base, message);
        XuiEdit_FindVisualParts(edit);
        XuiEdit_shared_82A3A830(edit);
        XuiEdit_shared_82A3A510(edit);
        message->isHandled = 1;
        return 0;
    case kXmNotify:
        return OnNotify(edit, message);
    case kXmInit:
        return OnInit(edit);
    case kXmKeyDown:
        return OnKeyDown(edit, message);
    case kXmKeyUp:
        return OnKeyUp(edit, message);
    case kXmChar:
        return OnChar(edit, message);
    case kXmTimer:
        if (*static_cast<const uint32_t*>(data) != kScrollTimer)
            return 0;
        XuiEdit_ObjectProc_helper_82A3AB68(edit);
        message->isHandled = 1;
        return 0;
    case kGetLineStart:
    {
        message->isHandled = 1;
        auto* const pair = static_cast<XuiEditPair*>(data);
        if (pair->first >= static_cast<uint32_t>(edit->lineCount))
            return kXuiErrorArgument;
        pair->second = static_cast<uint32_t>(IsMultiline(edit) && edit->lineStarts ? edit->lineStarts[pair->first] : edit->firstCharacter);
        return 0;
    }
    case kInsertText:
    {
        message->isHandled = 1;
        const auto* const insertion = static_cast<const XuiEditInsertion*>(data);
        return insertion->text ? XuiEdit_InsertChars(edit, insertion->index, insertion->text) : kXuiErrorArgument;
    }
    case kDeleteText:
    {
        message->isHandled = 1;
        const auto* const pair = static_cast<const XuiEditPair*>(data);
        return XuiEdit_DeleteChars(edit, pair->first, pair->second);
    }
    case kXm2006:
        XuiGetBaseObject(object, &base);
        XuiSendMessage(base, message);
        XuiSendMessage(edit->caret, message);
        message->isHandled = 1;
        return 0;
    case kXmControlGetText:
        message->isHandled = 1;
        return OnGetText(edit, static_cast<XuiGetTextData*>(data));
    case kXmControlSetText:
        if (XuiEditData_SetText(edit, static_cast<const XuiSetTextData*>(data)->text) >= 0)
            message->isHandled = 1;
        return 0;
    case kXm2022:
        StopAtNextLine(edit, edit->scrollSpeed > 0.0f);
        return 0;
    case kGetCaret:
        message->isHandled = 1;
        *static_cast<uint32_t*>(data) = CaretOf(edit);
        return 0;
    case kSetCaret:
        message->isHandled = 1;
        return XuiEdit_shared_82A3ECD0(edit, *static_cast<const uint32_t*>(data));
    case kGetTopLine:
    {
        message->isHandled = 1;
        auto* const pair = static_cast<XuiEditPair*>(data);
        pair->first = LineAt(edit, pair->second ? edit->scroll : edit->scrollTarget);
        return 0;
    }
    case kScrollToLine:
    {
        message->isHandled = 1;
        const auto* const pair = static_cast<const XuiEditPair*>(data);
        return XuiEdit_ObjectProc_helper_82A3D560(edit, pair->first, pair->second);
    }
    case kGetLineCount:
        message->isHandled = 1;
        return OnGetLineCount(edit, static_cast<XuiEditLineCount*>(data));
    case kXm2034:
    case kXm2035:
        message->isHandled = 1;
        return OnSmoothScroll(edit, message->id, static_cast<XuiSmoothScrollData*>(data));
    case kXm2061:
        XuiEdit_shared_82A3A830(edit);
        XuiEdit_shared_82A3A510(edit);
        return 0;
    default:
        return 0;
    }
}

// 0x82A15758. The caret never takes the focus.
int32_t XuiCaret_ObjectProc(void*, XuiMessage* message, void*)
{
    if (message->id == kXmWantFocus)
    {
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = 0;
    }
    return 0;
}

// Properties.

XuiEditData* EditOf(void* object)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiEditData*>(instance);
}

// 0x82A16F80
int32_t XuiEdit_SetTextLimit(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiEditData* const edit = EditOf(object);
    if (!edit || value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    return XuiEditData_SetTextLimit(edit, XuiValue_Number(value));
}

// 0x82A16FD8 and 0x82A17030
template <int32_t (*Set)(XuiEditData*, const char16_t*)>
int32_t XuiEdit_SetString(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiEditData* const edit = EditOf(object);
    if (!edit || value->type != kXuiValueString)
        return kXuiErrorArgument;
    return Set(edit, XuiValue_String(value));
}

// 0x82A17088, 0x82A170E0 and 0x82A17138
template <int32_t (*Set)(XuiEditData*, int32_t)>
int32_t XuiEdit_SetBool(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiEditData* const edit = EditOf(object);
    if (!edit || value->type != kXuiValueBool)
        return kXuiErrorArgument;
    return Set(edit, XuiValue_Number(value) != 0);
}
} // namespace

int32_t XuiEditControls_Register()
{
    using Fields = XuiEditFields;
    const void* const none = XuiDefault_EmptyString();
    const void* const no = XuiDefault_False();
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"TextLimit", kXuiValueUnsigned, offsetof(Fields, textLimit), XuiDefault_Unsigned(kMostCharacters), 0,
                    XuiEdit_SetTextLimit),
        XuiMakeProp(u"AllowedChars", kXuiValueString, offsetof(Fields, allowedChars), none, 4,
                    XuiEdit_SetString<XuiEditData_SetAllowedChars>),
        XuiMakeProp(u"PasswordChar", kXuiValueString, offsetof(Fields, passwordChar), none, 0,
                    XuiEdit_SetString<XuiEditData_SetPasswordChar>),
        XuiMakeBoolProp(u"ReadOnly", offsetof(Fields, flags), kEditReadOnly, no,
                        XuiEdit_SetBool<XuiEditData_SetReadOnly>),
        XuiMakeBoolProp(u"Multiline", offsetof(Fields, flags), kEditMultiline, no,
                        XuiEdit_SetBool<XuiEditData_SetMultiline>),
        XuiMakeBoolProp(u"SmoothScroll", offsetof(Fields, flags), kEditSmoothScroll, no,
                        XuiEdit_SetBool<XuiEditData_SetSmoothScroll>),
    };
    int32_t result =
        XuiClass_Register(u"XuiEdit", u"XuiControl", XuiEdit_ProcessMessage, XuiInstance_Create<XuiEditData>,
                          XuiInstance_Delete<XuiEditData>, kProperties,
                          static_cast<uint32_t>(std::size(kProperties)), &g_xuiEditClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiCaret", u"XuiControl", XuiCaret_ObjectProc,
                                   XuiInstance_Create<XuiEmptyData>, XuiInstance_Delete<XuiEmptyData>, nullptr, 0,
                                   &g_xuiCaretClass);
    return result;
}
