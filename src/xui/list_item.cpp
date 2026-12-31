#include <algorithm>
#include <iterator>

#include "xui/list.h"

// What a list's visual is made of: its items, its scroll ends and its scroll bar.

void* g_xuiListItemClass = nullptr;
void* g_xuiScrollEndClass = nullptr;
void* g_xuiScrollBarClass = nullptr;

namespace
{
constexpr int32_t kErrorNoList = static_cast<int32_t>(0x8030000Bu);
constexpr int32_t kScrollEndMore = 1;
constexpr int32_t kScrollEndScrolling = 2;

struct XuiScrollBarData // 48 bytes on the Xbox
{
    void* object = nullptr;     // 0x00
    uint32_t direction = 0;     // 0x04, "Direction": 0 vertical, 1 horizontal
    uint32_t total = 0;         // 0x18, the total
    uint32_t firstInView = 0;   // 0x1C, the first in view
    uint32_t inViewCount = 0;   // 0x20, how many are in view
    uint32_t minThumbSize = 10; // 0x24, "MinThumbSize"
    void* body = nullptr;       // 0x28, "ScrollBarBody"
    void* thumb = nullptr;      // 0x2C, "ScrollBarThumb"
};

// Sets a direction or layout, which has to be below the limit.
int32_t SetBelow(uint32_t* number, const XUIElementPropVal* value, uint32_t limit)
{
    if (value->type != kXuiValueUnsigned || XuiValue_Number(value) >= limit)
        return kXuiErrorArgument;
    *number = XuiValue_Number(value);
    return 0;
}

// 0x82A2E1A0
void* XuiListItem_FindParentList(const XuiListItemData* item)
{
    void* parent = nullptr;
    XuiElementGetParent(item->object, &parent);
    while (parent && !XuiGetClassObject(parent, g_xuiListClass))
    {
        void* next = nullptr;
        XuiElementGetParent(parent, &next);
        parent = next;
    }
    return parent;
}

void PlayStates(const XuiListItemData* item, const char16_t* start, const char16_t* end)
{
    XuiControlPlayStateFrames(item->object, start, end, nullptr, nullptr);
}

// 0x82A33310. The list's current item looks selected while the focus is somewhere else.
void XuiListItem_ShowState(const XuiListItemData* item, const XuiShowStateData* data)
{
    void* visual = nullptr;
    XuiControlGetVisual(item->object, &visual);
    if (!visual)
        return;
    const bool focus = data->focusChanged ? data->hasFocus != 0 : XuiElementContainsFocus(item->object);
    void* const outer = XuiGetOuter(item->object);
    const bool enabled = XuiControlIsEnabled(outer) != 0;

    if (!(item->flags & kListItemCheckable) && XuiButton_IsPressed(outer))
    {
        int32_t start = -1;
        int32_t end = -1;
        if (enabled)
        {
            if (focus)
                PlayStates(item, u"Press", u"EndPress");
            else
                PlayStates(item, u"NormalPress", u"EndNormalPress");
            return;
        }
        XuiElementFindNamedFrame(visual, u"PressDisable", &start);
        XuiElementFindNamedFrame(visual, u"EndPressDisable", &end);
        if (start >= 0 && end >= 0)
            PlayStates(item, u"PressDisable", u"EndPressDisable");
        return;
    }

    if (void* const list = focus ? nullptr : XuiListItem_FindParentList(item))
    {
        void* current = nullptr;
        XuiList_GetCurrentItemAndControl(list, &current);
        if (current == outer)
        {
            const bool checked = XuiControl_IsChecked(outer) != 0;
            if (enabled && checked)
                PlayStates(item, u"NormalSelCheck", u"EndNormalSelCheck");
            else if (enabled)
                PlayStates(item, u"NormalSel", u"EndNormalSel");
            else if (checked)
                PlayStates(item, u"NormalSelCheckDisable", u"EndNormalSelCheckDisable");
            else
                PlayStates(item, u"NormalSelDisable", u"EndNormalSelDisable");
            return;
        }
    }

    void* base = nullptr;
    XuiGetBaseObject(item->object, &base);
    if (!base)
        return;
    if (data->focusChanged)
        XuiControl_SendShowFocusState(base, data->hasFocus);
    else
        XuiControl_SendShowState(base);
}

// Message 2015: the list has the text of its items; the item's own is another association of it.
int32_t GetItemText(const XuiListItemData* item, XuiMessage* message)
{
    auto* const data = static_cast<XuiGetTextData*>(message->payload);
    if (data->itemIndex)
        return kXuiErrorItem;
    void* const list = XuiListItem_FindParentList(item);
    if (!list)
        return kErrorNoList;
    XuiMessage ask{};
    XuiGetTextData answer{};
    XuiMsgInit_XM_CONTROL_GET_TEXT(&ask, &answer, XuiControl_GetTabIndex(XuiGetOuter(item->object)), data->association, 1);
    if (answer.itemIndex != -1)
    {
        const int32_t result = XuiSendMessage(list, &ask);
        if (result < 0)
            return result;
    }
    message->isHandled = ask.isHandled;
    data->text = answer.text;
    data->pointSize = answer.pointSize;
    data->runCount = answer.runCount;
    data->runs = answer.runs;
    return 0;
}

// Message 2017: the same for its image.
int32_t GetItemImage(const XuiListItemData* item, XuiMessage* message)
{
    auto* const data = static_cast<XuiGetImageData*>(message->payload);
    if (data->itemIndex)
        return kXuiErrorItem;
    void* const list = XuiListItem_FindParentList(item);
    if (!list)
        return kErrorNoList;
    XuiMessage ask{};
    XuiGetImageData answer{};
    XuiMsgInit_XM_CONTROL_GET_IMAGE(&ask, &answer, XuiControl_GetTabIndex(XuiGetOuter(item->object)), data->association, 1);
    if (answer.itemIndex != -1)
    {
        const int32_t result = XuiSendMessage(list, &ask);
        if (result < 0)
            return result;
    }
    message->isHandled = ask.isHandled;
    data->path = answer.path;
    data->brush = answer.brush;
    data->imageObject = answer.imageObject;
    data->needsReload = answer.needsReload;
    return 0;
}

// 0x82A33540
int32_t XuiListItem_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const item = static_cast<XuiListItemData*>(instance);
    if (!(item->flags & kListItemCheckable))
    {
        if (message->id == kXmKeyDown)
        {
            if (*XuiFocus_GetPressedControlSlot(static_cast<const XuiKeyData*>(message->payload)->user))
            {
                message->isHandled = 1;
                return 0;
            }
        }
        else if (message->id == kXmControlGetCheck)
        {
            message->isHandled = 1;
            *static_cast<int32_t*>(message->payload) = 0;
        }
        else if (message->id == kXmControlSetCheck)
        {
            message->isHandled = 1;
        }
    }

    switch (message->id)
    {
    case kXmKeyUp:
    {
        void* const list = XuiListItem_FindParentList(item);
        if (!list)
            break;
        const int32_t direction = XuiInput_GetNavDirection(message->payload, 0);
        if (direction == kXuiKeyUp || direction == kXuiKeyDown)
        {
            XuiSendMessage(list, message);
            message->isHandled = 1;
        }
        break;
    }
    case kXmShowVisualState:
        message->isHandled = 1;
        XuiListItem_ShowState(item, static_cast<const XuiShowStateData*>(message->payload));
        break;
    case kXmControlGetText:
        return GetItemText(item, message);
    case kXmControlGetImage:
        return GetItemImage(item, message);
    case kXmNavigate:
    {
        const auto* const data = static_cast<const XuiNavigateData*>(message->payload);
        if (XuiGetClassObject(data->source, g_xuiListItemClass) != item->object)
            break;
        if (void* const list = XuiListItem_FindParentList(item))
        {
            const int32_t result = XuiSendMessage(list, message);
            if (result < 0)
                return result;
        }
        break;
    }
    case kXmGetTabStopControl:
    {
        auto* const data = static_cast<XuiNavigateData*>(message->payload);
        if (data->direction != 0 && data->direction != 1)
            break;
        if (void* const list = XuiListItem_FindParentList(item))
        {
            XuiMessage ask{};
            XuiNavigateData answer{};
            XuiMessage_InitGetTabStopControl(&ask, &answer, data->direction, list);
            XuiSendMessage(list, &ask);
            *data = answer;
        }
        message->isHandled = 1;
        break;
    }
    default:
        break;
    }
    return 0;
}

// 0x82A33848
void XuiScrollEnd_ShowState(const XuiScrollEndData* end)
{
    void* visual = nullptr;
    XuiControlGetVisual(end->object, &visual);
    if (!visual)
        return;
    const bool enabled = XuiControlIsEnabled(XuiGetOuter(end->object)) != 0;
    if (end->state == kScrollEndScrolling)
    {
        if (enabled)
            XuiControlPlayStateFrames(end->object, u"Scrolling", u"EndScrolling", nullptr, nullptr);
    }
    else if (end->state != kScrollEndMore)
    {
        XuiControlShowState(end->object);
    }
    else if (enabled)
    {
        XuiControlPlayStateFrames(end->object, u"ScrollMore", u"EndScrollMore", nullptr, nullptr);
    }
    else
    {
        XuiControlPlayStateFrames(end->object, u"ScrollMoreDisable", u"EndScrollMoreDisable", nullptr, nullptr);
    }
}

// 0x82A33930
int32_t XuiScrollEnd_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const end = static_cast<XuiScrollEndData*>(instance);
    if (message->id == kXmTimelineEnd)
    {
        // The list sets what the end shows once it has scrolled.
        if (end->state == kScrollEndScrolling)
            XuiHtmlPresenter_NotifyParents(object, kXnScrollEnd);
    }
    else if (message->id == kXmShowVisualState)
    {
        message->isHandled = 1;
        XuiScrollEnd_ShowState(end);
    }
    else if (message->id == kXmSetScrollEndState)
    {
        const int32_t state = *static_cast<const int32_t*>(message->payload);
        message->isHandled = 1;
        if (state == kScrollEndScrolling || state != end->state)
        {
            end->state = state;
            XuiScrollEnd_ShowState(end);
        }
    }
    return 0;
}

// 0x82A339E8. The thumb's place in the body for what's in view; it keeps its own across the bar.
void XuiScrollBar_ComputeThumbRect(const XuiScrollBarData* bar, Vec4* place, float* width, float* height)
{
    Vec4 position{};
    float bodyWidth = 0.0f;
    float bodyHeight = 0.0f;
    if (bar->body)
        XuiElementGetPosition(bar->body, &position);
    XuiElementGetBounds(bar->body ? bar->body : bar->object, &bodyWidth, &bodyHeight);
    *place = {position.x, position.y, 0.0f, 0.0f};
    *width = bodyWidth;
    *height = bodyHeight;

    const bool vertical = bar->direction == 0;
    Vec4 thumb{};
    float thumbWidth = 0.0f;
    float thumbHeight = 0.0f;
    XuiElementGetPosition(bar->thumb, &thumb);
    XuiElementGetBounds(bar->thumb, &thumbWidth, &thumbHeight);
    if (vertical)
    {
        place->x = thumb.x;
        *width = thumbWidth;
    }
    else
    {
        place->y = thumb.y;
        *height = thumbHeight;
    }

    const float bodyStart = vertical ? position.y : position.x;
    const float bodyLength = vertical ? bodyHeight : bodyWidth;
    const float inView = static_cast<float>(bar->inViewCount) * (bodyLength / static_cast<float>(bar->total));
    const float length = std::min(std::max(static_cast<float>(bar->minThumbSize), inView), bodyLength);
    float start = bodyStart;
    if (bar->total > 1 && bar->total > bar->inViewCount)
    {
        const float step = (bodyLength - length) / static_cast<float>(bar->total - bar->inViewCount);
        start = std::min(start + static_cast<float>(bar->firstInView) * step, bodyStart + bodyLength - length);
    }
    (vertical ? place->y : place->x) = start;
    (vertical ? *height : *width) = length;
}

// 0x82A33D00
void XuiScrollBar_UpdateThumb(const XuiScrollBarData* bar)
{
    if (!bar->thumb)
        return;
    if (!bar->total || !bar->inViewCount)
    {
        XuiElementSetShow(bar->thumb, 0);
        return;
    }
    XuiElementSetShow(bar->thumb, 1);
    Vec4 place{};
    float width = 0.0f;
    float height = 0.0f;
    XuiScrollBar_ComputeThumbRect(bar, &place, &width, &height);
    XuiElement_SetPositionFromHandle(bar->thumb, &place);
    XuiElementSetBounds(bar->thumb, width, height);
}

// 0x82A37638
int32_t XuiScrollBar_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const bar = static_cast<XuiScrollBarData*>(instance);
    switch (message->id)
    {
    case kXmSkinChanged:
    {
        bar->body = nullptr;
        bar->thumb = nullptr;
        void* base = nullptr;
        XuiGetBaseObject(object, &base);
        XuiSendMessage(base, message);
        message->isHandled = 1;
        void* visual = nullptr;
        XuiControlGetVisual(object, &visual);
        if (visual)
        {
            XuiElementGetChildById(visual, u"ScrollBarBody", &bar->body);
            XuiElementGetChildById(visual, u"ScrollBarThumb", &bar->thumb);
        }
        XuiScrollBar_UpdateThumb(bar);
        break;
    }
    case kXmShowVisualState:
    {
        message->isHandled = 1;
        void* visual = nullptr;
        XuiControlGetVisual(object, &visual);
        if (visual)
            XuiControlPlayStateFrames(object, u"Normal", u"EndNormal", nullptr, nullptr);
        break;
    }
    case kXmSetScrollRange:
    {
        const auto* const range = static_cast<const XuiScrollRangeData*>(message->payload);
        message->isHandled = 1;
        bar->total = static_cast<uint32_t>(range->total);
        bar->firstInView = static_cast<uint32_t>(range->firstInView);
        bar->inViewCount = static_cast<uint32_t>(range->inViewCount);
        XuiScrollBar_UpdateThumb(bar);
        break;
    }
    case kXmLaidOut:
        message->isHandled = 1;
        XuiScrollBar_UpdateThumb(bar);
        break;
    default:
        break;
    }
    return 0;
}

// 0x82A16608
int32_t XuiListItem_SetLayout(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const item = static_cast<XuiListItemData*>(XuiObject_XuiGetInstance(object, g_xuiListItemClass));
    return item ? SetBelow(&item->layout, value, kListHorizontalGrid + 1) : kXuiErrorNoElement;
}

// 0x82A16670
int32_t XuiScrollEnd_SetDirection(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const end = static_cast<XuiScrollEndData*>(XuiObject_XuiGetInstance(object, g_xuiScrollEndClass));
    return end ? SetBelow(&end->direction, value, 4) : kXuiErrorNoElement;
}

// 0x82A166D8
int32_t XuiScrollBar_SetDirection(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const bar = static_cast<XuiScrollBarData*>(XuiObject_XuiGetInstance(object, g_xuiScrollBarClass));
    return bar ? SetBelow(&bar->direction, value, 2) : kXuiErrorNoElement;
}
} // namespace

int32_t XuiListControls_Register()
{
    using Item = XuiListItemData;
    const void* const zero = XuiDefault_Unsigned(0);
    const void* const none = XuiDefault_Vector(0.0f, 0.0f, 0.0f);
    static const XuiPropDef kItem[] = {
        XuiMakeProp(u"Layout", kXuiValueUnsigned, offsetof(Item, layout), zero, 0, XuiListItem_SetLayout),
        XuiMakeBoolProp(u"Checkable", offsetof(Item, flags), kListItemCheckable, XuiDefault_False()),
        XuiMakeProp(u"SelectedSize", kXuiValueVector, offsetof(Item, selectedSize), none),
        XuiMakeBoolProp(u"KeepSizeUnfocused", offsetof(Item, flags), kListItemKeepSizeUnfocused, XuiDefault_False()),
        XuiMakeProp(u"InterItemSpacing", kXuiValueVector, offsetof(Item, itemSpacing), none),
        XuiMakeBoolProp(u"SmoothScroll", offsetof(Item, flags), kListItemSmoothScroll, XuiDefault_False()),
        XuiMakeProp(u"SmoothScrollBaseSpeed", kXuiValueFloat, offsetof(Item, scrollBaseSpeed), XuiDefault_Float(180.0f)),
        XuiMakeProp(u"SmoothScrollMaxSpeed", kXuiValueFloat, offsetof(Item, scrollMaxSpeed), XuiDefault_Float(1080.0f)),
        XuiMakeProp(u"SmoothScrollAcceleration", kXuiValueFloat, offsetof(Item, scrollAcceleration), XuiDefault_Float(3.0f)),
    };
    static const XuiPropDef kEnd[] = {XuiMakeProp(u"Direction", kXuiValueUnsigned, offsetof(XuiScrollEndData, direction),
                                                  zero, 0, XuiScrollEnd_SetDirection)};
    static const XuiPropDef kBar[] = {
        XuiMakeProp(u"Direction", kXuiValueUnsigned, offsetof(XuiScrollBarData, direction), zero, 0,
                    XuiScrollBar_SetDirection),
        XuiMakeProp(u"MinThumbSize", kXuiValueUnsigned, offsetof(XuiScrollBarData, minThumbSize), XuiDefault_Unsigned(10)),
    };

    int32_t result = XuiClass_Register(u"XuiListItem", u"XuiCheckbox", XuiListItem_ProcessMessage,
                                       XuiInstance_Create<XuiListItemData>, XuiInstance_Delete<XuiListItemData>, kItem,
                                       static_cast<uint32_t>(std::size(kItem)), &g_xuiListItemClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiScrollEnd", u"XuiControl", XuiScrollEnd_ProcessMessage,
                                   XuiInstance_Create<XuiScrollEndData>, XuiInstance_Delete<XuiScrollEndData>, kEnd,
                                   static_cast<uint32_t>(std::size(kEnd)), &g_xuiScrollEndClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiScrollBar", u"XuiControl", XuiScrollBar_ProcessMessage,
                                   XuiInstance_Create<XuiScrollBarData>, XuiInstance_Delete<XuiScrollBarData>, kBar,
                                   static_cast<uint32_t>(std::size(kBar)), &g_xuiScrollBarClass);
    if (result >= 0)
        result = XuiList_Register();
    return result;
}
