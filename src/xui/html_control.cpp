#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>

#include "platform/platform.h"
#include "xui/controls.h"
#include "xui/html.h"

// XuiHtmlControl, the presenter that shows its markup, and XuiHtmlElement, which shows markup of its own.

void* g_xuiHtmlControlClass = nullptr;   // 0x82DA8D10
void* g_xuiHtmlPresenterClass = nullptr; // 0x82DA8D14
void* g_xuiHtmlElementClass = nullptr;   // 0x82DA8D18

namespace
{
constexpr uint32_t kGetExtents = 2046;   // int32_t[4]: the width, the text's height, and the view's size
constexpr uint32_t kSetScroll = 2047;    // int32_t, how far the text's scrolled up
constexpr uint32_t kRelayOut = 2060;
constexpr uint32_t kSetTeletype = 2062;  // int32_t, how many characters are shown, or -1
constexpr uint32_t kGetCharCount = 2063; // int32_t
constexpr uint32_t kGetCharBounds = 2064;
constexpr uint32_t kResizeToBounds = 3002;
constexpr uint32_t kResetDrawing = 1;
constexpr int32_t kDefaultFontSize = 14;
constexpr uint32_t kDefaultColour = 0xFF000000;
constexpr uint32_t kDefaultShadowColour = 0xFFFFFFFF;
constexpr int32_t kDefaultLineHeight = 28;
constexpr uint32_t kScrollPeriod = 16;
constexpr float kLongestStep = 33.333332f; // flt_820651A8
constexpr uint32_t kScrollEndHeldTime = 250;
constexpr int32_t kNoControl = kXuiErrorNoListItem;

// XuiHtmlPresenter's and XuiHtmlElement's instance, 124 and 116 bytes on the Xbox.
struct XuiHtmlTextData
{
    void* object = nullptr;              // 0x00
    XuiHtmlDocument* document = nullptr; // 0x0C
    int32_t needsLayout = 1;             // 0x64, set when the lines have to be made for the element's size
    int32_t stylesMade = 0;              // 0x68, set once the styles are made
    int32_t teletypeCount = -1;          // 0x6C, "TeletypeCount"
    char16_t* text = nullptr;            // 0x70 of an XuiHtmlElement, "Text"
    uint32_t revision = 0;               // 0x70 of a presenter, the change of the control's text it shows
    uint32_t association = 0;            // 0x74, "DataAssociation"
    void* parentControl = nullptr;       // 0x78, the control it's in
};

struct XuiHtmlCharBounds // message 2064's data
{
    int32_t character; // 0x00, the character
    float left;        // 0x04, the left, top, right and bottom of its text
    float top;         // 0x08
    float right;       // 0x0C
    float bottom;      // 0x10
};

constexpr uint32_t kScrollsUp = 1;
constexpr uint32_t kScrollsDown = 2;

struct XuiHtmlControlData // 128 bytes on the Xbox
{
    void* object = nullptr;                   // 0x00, 0x04
    void* presenter = nullptr;                // 0x08, "HtmlPresenter"
    XuiHtmlTextData* presenterData = nullptr; // 0x0C, its instance
    uint32_t scrollMode = 0;                  // 0x10, how it scrolls, or 0
    int32_t scroll = 0;                       // 0x14, how far it's scrolled down
    int32_t scrollTarget = 0;                 // 0x18, where it scrolls to
    int32_t maxScroll = 0;                    // 0x1C, the furthest it can
    int32_t direction = 0;                    // 0x20, the direction
    int32_t scrollUpState = 0;                // 0x24, the states of "ScrollUp" and "ScrollDown"
    int32_t scrollDownState = 0;              // 0x28
    void* scrollUp = nullptr;                 // 0x2C, "ScrollUp"
    void* scrollDown = nullptr;               // 0x30, "ScrollDown"
    void* scrollBar = nullptr;                // 0x34, "ScrollBar"
    int32_t isKeyHeld = 0;                    // 0x38, set while a key is held
    int32_t viewWidth = 0;                    // 0x3C, the view's size
    int32_t viewHeight = 0;                   // 0x40
    int32_t textHeight = 0;                   // 0x44, the text's height
    int32_t scrollStart = 0;                  // 0x48, where the scrolling started
    uint32_t scrollStartTime = 0;             // 0x4C, and when
    int32_t repeatsWhileHeld = 1;             // 0x50, whether it goes on while the key's held
    int32_t lineHeight = kDefaultLineHeight; // 0x54, "LineHeight"
    int32_t teletypeCount = -1;       // 0x64, "TeletypeCount"
    uint32_t scrollTime = 0;          // 0x68, when it last moved
    float scrollPosition = 0.0f;      // 0x6C, where it is
    float scrollSpeed = 0.0f;         // 0x70, the speed, a second
    float scrollBaseSpeed = 3.0f;     // 0x74, the first one, in lines
    float scrollAcceleration = 0.02f; // 0x78, how much faster at each step
    float scrollMaxSpeed = 20.0f;     // 0x7C, the most, in lines
};

void ViewSize(void* element, int32_t* width, int32_t* height)
{
    float size[2] = {};
    XuiElementGetBounds(element, &size[0], &size[1]);
    *width = static_cast<int32_t>(size[0]);
    *height = static_cast<int32_t>(size[1]);
}

// The text.

// 0x82A10D40 and 0x82A10DA8. Malformed markup shows nothing.
bool SetDocument(XuiHtmlTextData* html, const char16_t* markup)
{
    delete html->document;
    html->document = markup ? XuiHtmlDocument_Parse(markup).release() : nullptr;
    html->stylesMade = 0;
    return html->document != nullptr;
}

// 0x82A10E18
int32_t XuiHtmlTextBase_LayOut(XuiHtmlTextData* html)
{
    if (html->document)
    {
        auto style = std::make_unique<XuiHtmlStyle>();
        const int32_t result =
            style->SetFont(nullptr, kDefaultFontSize, kHtmlStyleReset | kHtmlStyleSize | kHtmlStyleTypeface);
        if (result < 0)
            return result;
        style->colour = kDefaultColour;
        style->shadowColour = kDefaultShadowColour;
        style->flags |= kHtmlStyleColour | kHtmlStyleShadowColour;
        html->document->root->SetStyle(std::move(style));
        XuiHtmlContext context;
        html->document->root->Layout(context);
        html->needsLayout = 1;
    }
    html->stylesMade = 1;
    return 0;
}

// 0x82A10F78
int32_t XuiHtmlTextBase_EnsureLaidOut(XuiHtmlTextData* html)
{
    return html->stylesMade ? 0 : XuiHtmlTextBase_LayOut(html);
}

// 0x82A10FD8
void XuiHtmlTextBase_Resize(XuiHtmlTextData* html, int32_t width, int32_t height)
{
    if (!html->document || !html->document->root->style || XuiHtmlTextBase_EnsureLaidOut(html) < 0)
        return;
    XuiHtmlContext context;
    html->document->root->Measure(context);
    XuiHtmlRect rect;
    rect.right = width;
    rect.bottom = height;
    html->document->root->Position(rect);
    XuiHtmlPresenter_NotifyParents(html->object, kXnHtmlLayout);
}

void ResizeToBounds(XuiHtmlTextData* html)
{
    int32_t width = 0;
    int32_t height = 0;
    ViewSize(html->object, &width, &height);
    XuiHtmlTextBase_Resize(html, width, height);
}

// 0x82A12130
int32_t EnsureLines(XuiHtmlTextData* html)
{
    const int32_t result = XuiHtmlTextBase_EnsureLaidOut(html);
    if (result < 0)
        return result;
    if (html->needsLayout)
    {
        ResizeToBounds(html);
        html->needsLayout = 0;
    }
    return 0;
}

// 0x82A11070
int32_t XuiHtmlTextBase_SetMarkup(XuiHtmlTextData* html, const char16_t* markup)
{
    html->needsLayout = 1;
    const int32_t result = XuiClass_XuiCopyString(&html->text, markup);
    if (result < 0)
        return result;
    SetDocument(html, html->text);
    return 0;
}

// 0x82A121B0
int32_t XuiHtmlTextBase_OnRender(XuiHtmlTextData* html, XuiMessage* message)
{
    const int32_t result = EnsureLines(html);
    if (result < 0)
        return result;
    message->isHandled = 1;
    auto* const data = static_cast<XuiRenderData*>(message->payload);
    XuiRenderSavedState saved{};
    XuiElementBeginRender(html->object, data, &saved);
    if (html->document)
    {
        Matrix44 matrix;
        XuiElementGetWorldMatrix(html->object, &matrix);
        XuiHtmlRect clip;
        ViewSize(html->object, &clip.right, &clip.bottom);
        int32_t charsLeft = html->teletypeCount < 0 ? INT32_MAX : html->teletypeCount;
        XuiHtmlContext context;
        html->document->root->Draw(data->deviceContext, matrix, context, clip, static_cast<uint32_t>(data->colour) >> 24,
                                &charsLeft);
    }
    XuiElementEndRender(html->object, data, &saved);
    return 0;
}

void SetScroll(XuiHtmlTextData* html, int32_t scroll)
{
    if (html && html->document)
        html->document->root->scroll = scroll;
}

// 0x82A12808
int32_t GetCharBounds(XuiHtmlTextData* html, XuiMessage* message)
{
    auto* const data = static_cast<XuiHtmlCharBounds*>(message->payload);
    if (data->character < 0)
        return kXuiErrorFail;
    const int32_t result = EnsureLines(html);
    if (result < 0)
        return result;
    const XuiHtmlElement* const text = html->document ? html->document->root->TextAt(data->character) : nullptr;
    if (!text)
        return kXuiErrorFail;
    const XuiHtmlRect bounds = text->BoundsInDocument();
    data->left = static_cast<float>(bounds.left);
    data->top = static_cast<float>(bounds.top);
    data->right = static_cast<float>(bounds.right);
    data->bottom = static_cast<float>(bounds.bottom);
    message->isHandled = 1;
    return 0;
}

// 0x82A09340
int32_t XuiHtmlTextBase_ProcessMessage(XuiHtmlTextData* html, XuiMessage* message)
{
    switch (message->id)
    {
    case kXmRender:
        return XuiHtmlTextBase_OnRender(html, message);
    case kXmSize:
    {
        const auto* const size = static_cast<const XuiSizeData*>(message->payload);
        XuiHtmlTextBase_Resize(html, static_cast<int32_t>(size->newWidth), static_cast<int32_t>(size->newHeight));
        return 0;
    }
    case kXmChildSaving:
        static_cast<XuiChildSavingData*>(message->payload)->answer = 1;
        return 0;
    case kXmDiscardResources:
    case kRelayOut:
        if (html->document)
        {
            const uint32_t what =
                message->id == kRelayOut ? kResetDrawing : *static_cast<const uint32_t*>(message->payload);
            html->document->root->Reset(what);
        }
        html->stylesMade = 0;
        return 0;
    case kXmInitResources:
        return XuiHtmlTextBase_EnsureLaidOut(html);
    case kGetExtents:
    {
        auto* const extents = static_cast<int32_t*>(message->payload);
        message->isHandled = 1;
        const int32_t result = EnsureLines(html);
        if (result < 0)
            return result;
        ViewSize(html->object, &extents[2], &extents[3]);
        extents[0] = extents[2];
        extents[1] = html->document ? html->document->root->contentHeight : 0;
        return 0;
    }
    case kSetScroll:
        message->isHandled = 1;
        SetScroll(html, *static_cast<const int32_t*>(message->payload));
        return 0;
    case kResizeToBounds:
        if (html->document)
            ResizeToBounds(html);
        return 0;
    case kSetTeletype:
        html->teletypeCount = *static_cast<const int32_t*>(message->payload);
        return 0;
    case kGetCharCount:
    {
        const int32_t result = EnsureLines(html);
        if (result < 0)
            return result;
        *static_cast<int32_t*>(message->payload) = html->document ? html->document->root->TotalCharCount() : 0;
        message->isHandled = 1;
        return 0;
    }
    case kGetCharBounds:
        return GetCharBounds(html, message);
    default:
        return 0;
    }
}

// 0x82A12358
int32_t XuiHtmlText_DestroyInstance(void* instance)
{
    auto* const html = static_cast<XuiHtmlTextData*>(instance);
    if (html)
    {
        delete html->document;
        XuiFree(html->text);
    }
    delete html;
    return 0;
}

// XuiHtmlElement.

// 0x82A12940
int32_t XuiHtmlElement_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const html = static_cast<XuiHtmlTextData*>(instance);
    if (message->id != kXmControlGetText && message->id != kXmControlSetText)
        return XuiHtmlTextBase_ProcessMessage(html, message);
    auto* const text = static_cast<XuiGetTextData*>(message->payload);
    if (text->itemIndex)
        return kXuiErrorItem;
    if (text->association)
        return kXuiErrorAssociation;
    message->isHandled = 1;
    if (message->id == kXmControlSetText)
        return XuiHtmlTextBase_SetMarkup(html, text->text);
    text->text = html->text;
    return 0;
}

// 0x82A123A0
int32_t XuiHtmlElement_SetText(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (!instance || value->type != kXuiValueString)
        return kXuiErrorArgument;
    return XuiHtmlTextBase_SetMarkup(static_cast<XuiHtmlTextData*>(instance), XuiValue_String(value));
}

// XuiHtmlPresenter.

// 0x82A11148. Takes the control's text when it has changed: 0 then, and 1 when it hasn't.
int32_t XuiHtmlPresenterData_Refresh(XuiHtmlTextData* html)
{
    if (!html->parentControl)
        html->parentControl = XuiHtmlPresenter_ParentControl(html->object);
    if (!html->parentControl)
        return kNoControl;
    XuiMessage message{};
    XuiHtmlSourceData data{};
    XuiMessage_Init(&message, kXmGetHtmlSource);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data.association = static_cast<int32_t>(html->association);
    if (XuiSendMessage(html->parentControl, &message) < 0 || !message.isHandled)
        return kNoControl;
    if (data.revision == html->revision)
        return 1;
    html->revision = data.revision;
    if (!SetDocument(html, data.text ? data.text : u""))
        return kXuiErrorFail;
    const int32_t result = XuiHtmlTextBase_LayOut(html);
    if (result < 0)
        return result;
    ResizeToBounds(html);
    html->needsLayout = 0;
    return 0;
}

// 0x82A09448
int32_t XuiHtmlPresenter_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const html = static_cast<XuiHtmlTextData*>(instance);
    if (message->id == kXmRender)
        return XuiHtmlPresenterData_Refresh(html) >= 0 ? XuiHtmlTextBase_OnRender(html, message) : 0;
    if (message->id != kXmParentChanged)
        return XuiHtmlTextBase_ProcessMessage(html, message);
    html->parentControl = nullptr;
    return 0;
}

// XuiHtmlControl.

// 0x82A0F9E0. The target is a whole number of lines down, or up when the direction's below 0.
void XuiHtmlControl_SetScrollTarget(XuiHtmlControlData* html, int32_t target, int32_t direction)
{
    const int32_t height = html->lineHeight;
    if (direction && height && target % height)
        target = (target / height + (direction > 0 ? 1 : 0)) * height;
    html->scrollTarget = std::min(std::max(target, 0), html->maxScroll);
}

// 0x82A10110. A scroll end that's shown as scrolling only goes back with stopped set.
void XuiHtmlControl_UpdateScrollButtons(XuiHtmlControlData* html, bool stopped)
{
    int32_t up = html->scrollUpState;
    int32_t down = html->scrollDownState;
    if (html->scroll <= 0)
        up = 0;
    else if (stopped || up != 2)
        up = 1;
    if (html->scroll >= html->maxScroll)
        down = 0;
    else if (stopped || down != 2)
        down = 1;
    if (html->scrollDown && down != html->scrollDownState)
    {
        html->scrollDownState = down;
        XuiHtmlControl_SetScrollEndState(html->scrollDown, down);
    }
    if (html->scrollUp && up != html->scrollUpState)
    {
        html->scrollUpState = up;
        XuiHtmlControl_SetScrollEndState(html->scrollUp, up);
    }
    if (html->scrollBar)
        XuiHtmlControl_SetScrollBar(html->scrollBar, html->viewHeight + html->maxScroll, html->scroll, html->viewHeight);
}

// 0x82A10A90
void XuiHtmlControl_StopScrolling(XuiHtmlControlData* html)
{
    if (!html->scrollMode)
        return;
    html->direction = 0;
    html->scrollMode = 0;
    html->scrollSpeed = 0.0f;
    html->scrollPosition = static_cast<float>(html->scroll);
    XuiKillTimer(html->object, 0);
    html->isKeyHeld = 0;
    html->repeatsWhileHeld = 1;
    XuiHtmlPresenter_NotifyParents(html->object, kXnScrollEnd);
}

// 0x82A112D8
void XuiHtmlControl_UpdateLayout(XuiHtmlControlData* html)
{
    html->maxScroll = 0;
    if (!html->presenter || !html->presenterData)
        return;
    XuiHtmlPresenterData_Refresh(html->presenterData);
    html->textHeight = html->presenterData->document ? html->presenterData->document->root->contentHeight : 0;
    ViewSize(html->presenter, &html->viewWidth, &html->viewHeight);
    html->maxScroll = std::max(html->textHeight - html->viewHeight, 0);
    if (html->scroll > html->maxScroll)
    {
        html->scroll = html->maxScroll;
        SetScroll(html->presenterData, html->scroll);
    }
}

// 0x82A113B0, 0x82A11430, 0x82A11518 and 0x82A118F0. Scrolls by the distance, at a speed in lines a second.
void BeginScroll(XuiHtmlControlData* html, int32_t distance, float speed, bool goesOn)
{
    XuiSetTimer(html->object, 0, kScrollPeriod);
    const uint32_t now = platform::TickCount();
    const int32_t direction = distance > 0 ? 1 : -1;
    html->scrollTime = now;
    html->scrollMode = distance > 0 ? kScrollsDown : kScrollsUp;
    html->isKeyHeld = 1;
    html->scrollStartTime = now;
    html->scrollStart = html->scroll;
    html->scrollPosition = static_cast<float>(html->scroll);
    html->repeatsWhileHeld = goesOn;
    html->direction = direction;
    html->scrollSpeed = static_cast<float>(direction) * speed * static_cast<float>(html->lineHeight);
    XuiHtmlControl_SetScrollTarget(html, html->scroll + distance, direction);
}

// 0x82A11430 and 0x82A11518
bool BeginScrollByKey(XuiHtmlControlData* html, int32_t distance)
{
    if (html->scrollMode & (distance > 0 ? kScrollsDown : kScrollsUp))
        return true;
    if (!html->presenterData || (distance > 0 ? html->scroll >= html->maxScroll : html->scroll <= 0))
        return false;
    const float lines =
        html->lineHeight ? static_cast<float>(std::abs(distance)) / static_cast<float>(html->lineHeight) : 1.0f;
    BeginScroll(html, distance, lines * html->scrollBaseSpeed, true);
    return true;
}

// What a key scrolls by, or 0.
int32_t KeyDistance(const XuiHtmlControlData* html, const XuiMessage* message)
{
    switch (XuiInput_GetNavDirection(message->payload, 0))
    {
    case kXuiKeyUp:
        return -html->lineHeight;
    case kXuiKeyDown:
        return html->lineHeight;
    case kXuiKeyPageUp:
        return -html->viewHeight;
    case kXuiKeyPageDown:
        return html->viewHeight;
    default:
        return 0;
    }
}

// 0x82A0FAA8. A key let go soon goes on to a whole step from where it started.
void XuiHtmlControl_ScrollByInput(XuiHtmlControlData* html, XuiMessage* message)
{
    const int32_t distance = KeyDistance(html, message);
    if (!distance)
        return;
    message->isHandled = 1;
    html->isKeyHeld = 0;
    if (html->scrollMode != (distance > 0 ? kScrollsDown : kScrollsUp))
        return;
    const bool soon = platform::TickCount() - html->scrollStartTime < kScrollEndHeldTime;
    const int32_t target = (soon ? html->scrollStart : html->scroll) + distance;
    if (distance > 0 ? target > html->scroll : target < html->scroll)
        XuiHtmlControl_SetScrollTarget(html, target, distance > 0 ? 1 : -1);
}

// 0x82A11A00
void XuiHtmlControl_OnTimer(XuiHtmlControlData* html, XuiMessage* message)
{
    if (*static_cast<const uint32_t*>(message->payload) != 0)
        return;
    message->isHandled = 1;
    const uint32_t now = platform::TickCount();
    const float step = std::min(static_cast<float>(now - html->scrollTime), kLongestStep);
    const int32_t speed = static_cast<int32_t>(html->scrollSpeed);
    html->scrollTime = now;
    html->direction = speed;
    html->scrollPosition += step * 0.001f * html->scrollSpeed;
    html->scroll = static_cast<int32_t>(html->scrollPosition);

    const bool up = speed < 0;
    const bool arrived = up ? html->scroll <= html->scrollTarget : html->scroll >= html->scrollTarget;
    if (arrived)
    {
        html->scroll = html->scrollTarget;
    }
    else
    {
        if (html->scrollMode && html->isKeyHeld && html->repeatsWhileHeld)
            XuiHtmlControl_SetScrollTarget(html, html->scrollTarget + html->lineHeight * speed, up ? -1 : 1);
        void* const scrollEnd = up ? html->scrollUp : html->scrollDown;
        int32_t& state = up ? html->scrollUpState : html->scrollDownState;
        if (scrollEnd && state != 2)
        {
            state = 2;
            XuiHtmlControl_SetScrollEndState(scrollEnd, 2);
        }
    }
    SetScroll(html->presenterData, html->scroll);
    if (arrived)
    {
        XuiHtmlControl_StopScrolling(html);
    }
    else if (html->scrollSpeed != 0.0f)
    {
        const float most = static_cast<float>(html->lineHeight) * html->scrollMaxSpeed;
        const float faster = html->scrollAcceleration * html->scrollSpeed + html->scrollSpeed;
        html->scrollSpeed = html->scrollSpeed > 0.0f ? std::min(faster, most) : std::max(faster, -most);
    }
    XuiHtmlControl_UpdateScrollButtons(html, arrived);
}

// 0x82A11E78
void XuiHtmlControl_OnNotify(XuiHtmlControlData* html, XuiMessage* message)
{
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    if (!notify->source)
        return;
    if (notify->kind == kXnPress && (notify->source == html->scrollUp || notify->source == html->scrollDown))
    {
        message->isHandled = 1;
        const int32_t distance = notify->source == html->scrollUp ? -html->lineHeight : html->lineHeight;
        if (distance && html->presenterData)
            BeginScroll(html, distance, html->scrollBaseSpeed, false);
    }
    else if (notify->kind == kXnScrollBarMoved && notify->source == html->scrollBar)
    {
        message->isHandled = 1;
        html->scroll = *static_cast<const int32_t*>(notify->payload);
        XuiHtmlControl_UpdateScrollButtons(html, true);
        SetScroll(html->presenterData, html->scroll);
    }
    else if (notify->kind == kXnHtmlLayout && notify->source == html->presenter)
    {
        message->isHandled = 1;
        XuiHtmlControl_UpdateLayout(html);
        XuiHtmlControl_UpdateScrollButtons(html, true);
        return;
    }
    else
    {
        return;
    }
    if (!XuiElementContainsFocus(html->object))
        XuiElementSetUserFocus(html->object, kXuiAnyUser);
}

// 0x82A12450
void XuiHtmlControl_OnSkinChanged(XuiHtmlControlData* html, XuiMessage* message)
{
    html->presenter = nullptr;
    html->presenterData = nullptr;
    html->scrollUp = nullptr;
    html->scrollDown = nullptr;
    html->scrollBar = nullptr;
    void* base = nullptr;
    XuiGetBaseObject(html->object, &base);
    XuiSendMessage(base, message);
    void* visual = nullptr;
    XuiControlGetVisual(html->object, &visual);
    if (visual)
    {
        XuiElementGetChildById(visual, u"ScrollUp", &html->scrollUp);
        XuiElementGetChildById(visual, u"ScrollDown", &html->scrollDown);
        XuiElementGetChildById(visual, u"ScrollBar", &html->scrollBar);
        XuiElementGetChildById(visual, u"HtmlPresenter", &html->presenter);
        if (html->presenter)
            html->presenterData = static_cast<XuiHtmlTextData*>(XuiObject_XuiGetInstance(html->presenter, g_xuiHtmlPresenterClass));
    }
    message->isHandled = 1;
    XuiHtmlControl_StopScrolling(html);
    html->scrollDownState = 0;
    if (html->scrollDown)
        XuiHtmlControl_SetScrollEndState(html->scrollDown, 0);
    html->scrollUpState = 0;
    if (html->scrollUp)
        XuiHtmlControl_SetScrollEndState(html->scrollUp, 0);
    XuiHtmlControl_UpdateLayout(html);
    XuiHtmlControl_UpdateScrollButtons(html, true);
    SetScroll(html->presenterData, html->scroll);
    if (html->presenterData)
        html->presenterData->teletypeCount = html->teletypeCount;
}

// 0x82A11DC8
void XuiHtmlControl_OnSetText(XuiHtmlControlData* html, XuiMessage* message)
{
    void* base = nullptr;
    XuiGetBaseObject(html->object, &base);
    const int32_t result = XuiSendMessage(base, message);
    message->isHandled = 1;
    if (result < 0 || !html->presenter || !html->presenterData || XuiHtmlPresenterData_Refresh(html->presenterData) != 0)
        return;
    html->scroll = 0;
    html->scrollTarget = 0;
    XuiHtmlControl_StopScrolling(html);
    XuiHtmlControl_UpdateLayout(html);
    XuiHtmlControl_UpdateScrollButtons(html, true);
}

// Messages 2034 and 2035: how it scrolls.
int32_t SmoothScroll(XuiHtmlControlData* html, XuiMessage* message)
{
    auto* const scroll = static_cast<XuiSmoothScrollData*>(message->payload);
    message->isHandled = 1;
    if (scroll->unk00)
        return kXuiErrorArgument;
    if (message->id == kXmGetSmoothScroll)
    {
        scroll->isSmooth = 1;
        scroll->baseSpeed = html->scrollBaseSpeed;
        scroll->acceleration = html->scrollAcceleration;
        scroll->maxSpeed = html->scrollMaxSpeed;
        scroll->currentSpeed = html->scrollSpeed;
        return 0;
    }
    if (scroll->maxSpeed <= 0.0f || scroll->baseSpeed <= 0.0f || scroll->acceleration < 0.0f)
        return kXuiErrorArgument;
    html->scrollBaseSpeed = scroll->baseSpeed;
    html->scrollAcceleration = scroll->acceleration;
    html->scrollMaxSpeed = scroll->maxSpeed;
    return 0;
}

// 0x82A0AD70. Links aren't supported, so left, right, tab and the A button are the parents'.
int32_t XuiHtmlControl_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const html = static_cast<XuiHtmlControlData*>(instance);
    switch (message->id)
    {
    case kXmSkinChanged:
        XuiHtmlControl_OnSkinChanged(html, message);
        break;
    case kXmDestroy:
        html->presenter = nullptr;
        html->presenterData = nullptr;
        html->scrollUp = nullptr;
        html->scrollDown = nullptr;
        html->scrollBar = nullptr;
        break;
    case kXmKillFocus: // 0x82A0FB98
        if (html->scrollMode)
        {
            XuiHtmlControl_SetScrollTarget(html, html->scroll, html->direction > 0 ? 1 : -1);
            html->isKeyHeld = 0;
            html->repeatsWhileHeld = 1;
        }
        break;
    case kXmNotify:
        XuiHtmlControl_OnNotify(html, message);
        break;
    case kXmKeyDown: // 0x82A125B0
    {
        const int32_t distance = KeyDistance(html, message);
        if (distance && BeginScrollByKey(html, distance))
            message->isHandled = 1;
        break;
    }
    case kXmKeyUp:
        XuiHtmlControl_ScrollByInput(html, message);
        break;
    case kXmTimer:
        XuiHtmlControl_OnTimer(html, message);
        break;
    case kXmControlSetText:
        XuiHtmlControl_OnSetText(html, message);
        break;
    case kXmGetSmoothScroll:
    case kXmSetSmoothScroll:
        return SmoothScroll(html, message);
    case kGetExtents: // 0x82A11C78
    {
        auto* const extents = static_cast<int32_t*>(message->payload);
        message->isHandled = 1;
        std::fill_n(extents, 4, 0);
        if (!html->presenter || !html->presenterData)
            break;
        XuiHtmlControl_UpdateLayout(html);
        extents[0] = html->viewWidth;
        extents[1] = html->textHeight;
        extents[2] = html->viewWidth;
        extents[3] = html->viewHeight;
        break;
    }
    case kSetScroll: // 0x82A11D10
        message->isHandled = 1;
        if (!html->presenterData)
            break;
        XuiHtmlControl_StopScrolling(html);
        html->scroll = *static_cast<const int32_t*>(message->payload);
        SetScroll(html->presenterData, html->scroll);
        XuiHtmlControl_UpdateScrollButtons(html, false);
        break;
    case kSetTeletype:
    case kGetCharCount:
    case kGetCharBounds:
        return XuiSendMessage(html->presenter, message);
    default:
        break;
    }
    return 0;
}

// 0x82A078E8
int32_t XuiHtmlControl_SetTeletypeCount(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    const int32_t result = XuiCpp_InstanceFromHandle(object, &instance);
    if (result < 0)
        return result;
    auto* const html = static_cast<XuiHtmlControlData*>(instance);
    if (!html || value->type != kXuiValueInteger)
        return kXuiErrorArgument;
    html->teletypeCount = static_cast<int32_t>(XuiValue_Number(value));
    if (html->presenterData)
        html->presenterData->teletypeCount = html->teletypeCount;
    return 0;
}
} // namespace

// 0x82A07A38
int32_t XuiHtmlControl_SetLineHeight(void* control, int32_t height)
{
    auto* const html = static_cast<XuiHtmlControlData*>(XuiObject_XuiGetInstance(control, g_xuiHtmlControlClass));
    if (!html)
        return kXuiErrorNoElement;
    html->lineHeight = height;
    return 0;
}

// 0x82A07A88
int32_t XuiHtmlControl_GetInfo(void* control, XuiHtmlInfo* info)
{
    const auto* const html = static_cast<XuiHtmlControlData*>(XuiObject_XuiGetInstance(control, g_xuiHtmlControlClass));
    if (!html)
        return kXuiErrorNoElement;
    const int32_t scroll[4] = {html->scrollMode ? 1 : 0, html->scroll, html->scrollTarget, html->direction}; // 0x82A0FCE0
    std::memcpy(info->scrollState, scroll, sizeof(scroll));
    info->maxScroll = html->maxScroll;
    return 0;
}

// 0x82A0E5F0
int32_t XuiHtmlRegister()
{
    using Text = XuiHtmlTextData;
    using Control = XuiHtmlControlData;
    static const XuiPropDef kElementProperties[] = {
        XuiMakeProp(u"Text", kXuiValueString, offsetof(Text, text), XuiDefault_EmptyString(), 4,
                    XuiHtmlElement_SetText),
        XuiMakeProp(u"TeletypeCount", kXuiValueInteger, offsetof(Text, teletypeCount), XuiDefault_Integer(-1)),
    };
    static const XuiPropDef kPresenterProperties[] = {
        XuiMakeProp(u"DataAssociation", kXuiValueUnsigned, offsetof(Text, association), XuiDefault_Unsigned(0)),
    };
    static const XuiPropDef kControlProperties[] = {
        XuiMakeProp(u"LineHeight", kXuiValueInteger, offsetof(Control, lineHeight), XuiDefault_Integer(kDefaultLineHeight),
                    0xC),
        XuiMakeProp(u"TeletypeCount", kXuiValueInteger, offsetof(Control, teletypeCount), XuiDefault_Integer(-1), 0,
                    XuiHtmlControl_SetTeletypeCount),
    };
    int32_t result = XuiClass_Register(u"XuiHtmlElement", u"XuiElement", XuiHtmlElement_ProcessMessage,
                                       XuiInstance_Create<Text>, XuiHtmlText_DestroyInstance, kElementProperties,
                                       static_cast<uint32_t>(std::size(kElementProperties)), &g_xuiHtmlElementClass);
    if (result < 0)
        return result;
    result = XuiClass_Register(u"XuiHtmlPresenter", u"XuiElement", XuiHtmlPresenter_ProcessMessage,
                               XuiInstance_Create<Text>, XuiHtmlText_DestroyInstance, kPresenterProperties,
                               static_cast<uint32_t>(std::size(kPresenterProperties)), &g_xuiHtmlPresenterClass);
    if (result < 0)
        return result;
    return XuiClass_Register(u"XuiHtmlControl", u"XuiControl", XuiHtmlControl_ProcessMessage,
                             XuiInstance_Create<Control>, XuiInstance_Delete<Control>, kControlProperties,
                             static_cast<uint32_t>(std::size(kControlProperties)), &g_xuiHtmlControlClass);
}

// 0x82A079D0
int32_t XuiHtmlControl_UnregisterClasses()
{
    XuiClass_Unregister(u"XuiHtmlControl", &g_xuiHtmlControlClass);
    XuiClass_Unregister(u"XuiHtmlPresenter", &g_xuiHtmlPresenterClass);
    return XuiClass_Unregister(u"XuiHtmlElement", &g_xuiHtmlElementClass);
}
