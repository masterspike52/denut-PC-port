#include <algorithm>
#include <iterator>
#include <string_view>

#include "xui/list.h"

// XuiList: how it makes its items from the skin's one, reuses them as it scrolls, and answers the list messages.

void* g_xuiListClass = nullptr;

namespace
{
constexpr uint32_t kSmoothScrollTimer = 1;
// What a scroll end shows: 0 nothing more, 1 more, 2 scrolling.
constexpr int32_t kScrollEndNone = 0;
constexpr int32_t kScrollEndMore = 1;
constexpr int32_t kScrollEndScrolling = 2;

int32_t ItemsMade(const XuiListData* list)
{
    return static_cast<int32_t>(list->items.size());
}

void* CurrentControl(const XuiListData* list)
{
    return list->currentControlIndex >= 0 && list->currentControlIndex < ItemsMade(list) ? list->items[list->currentControlIndex] : nullptr;
}

// The item's control while it's in view, or null.
void* ControlInView(XuiListData* list, int32_t item)
{
    if (!list->itemCount || list->items.empty() || list->topItem < 0 || item < list->topItem
        || item >= list->topItem + XuiList_util_82A37990(list) || item - list->topItem >= ItemsMade(list))
        return nullptr;
    return list->items[item - list->topItem];
}

// Gives the focus to the current item, for the user who has it on the element.
void FocusCurrent(const XuiListData* list, void* focus)
{
    j_XuiElementSetUserFocus(CurrentControl(list), XuiElementGetFocusUser(focus));
}

// Places all the items again; for lists whose items all have the same size too.
void PlaceAll(XuiListData* list)
{
    if (list->hasItemSizes)
        XuiList_util_82A38860(list, 0);
    else
        XuiList_util_82A3CE50(list);
}

int32_t LastEndState(XuiListData* list)
{
    return !XuiList_util_82A37BD8(list) || XuiList_FixedWraps(list) ? kScrollEndMore : kScrollEndNone;
}

int32_t FirstEndState(const XuiListData* list)
{
    return list->topItem > 0 || XuiList_FixedWraps(list) ? kScrollEndMore : kScrollEndNone;
}

void UpdateScrollBar(XuiListData* list)
{
    if (list->scrollBar)
        XuiHtmlControl_SetScrollBar(list->scrollBar, list->itemCount, list->topItem, XuiList_util_82A37990(list));
}

// 0x82A2D540. Takes the focus from the element back to the list, which won't hand it on to an item.
int32_t XuiList_util_82A2D540(XuiListData* list, void* element)
{
    list->flags |= kListTakesFocus;
    const int32_t result = j_XuiElementSetUserFocus(XuiGetOuter(list->object), XuiElementGetFocusUser(element));
    list->flags &= ~kListTakesFocus;
    return result;
}

// 0x82A343D0. Lets go of everything made from the skin.
void XuiList_util_82A343D0(XuiListData* list)
{
    std::vector<void*> items;
    std::vector<void*> scrollItems;
    items.swap(list->items);
    scrollItems.swap(list->scrollItems);

    void* const focus = XuiElementGetFocusInside(list->object);
    if (focus && XuiElementIsDescendant_thunk(list->object, focus))
    {
        XuiElementUnlink(focus);
        XuiList_util_82A2D540(list, focus);
    }
    for (void* const item : items)
        XuiDestroyObject(item);
    for (void* const item : scrollItems)
        XuiDestroyObject(item);
    for (void** const part : {&list->scrollEndLast, &list->scrollEndFirst, &list->scrollBar, &list->itemGroup, &list->watermark})
    {
        if (*part)
            XuiDestroyObject(*part);
        *part = nullptr;
    }
    list->topSizes = {};
    list->lastPageSizes = {};
    list->skinItem = nullptr;
}

// Makes the hidden items that scroll in, as many as one line has.
int32_t MakeScrollItems(XuiListData* list, int32_t count, void* previous, void* next)
{
    for (int32_t i = 0; i < count; ++i)
    {
        void* item = nullptr;
        const int32_t result = XuiLoad_XuiCreateFromNode_82A29780(list->skinItem, &item, 1, 1, 0);
        if (result < 0)
            return result;
        list->scrollItems.push_back(item);
        XuiElementSetShow(item, 0);
        if (list->itemGroup)
            XuiElementAddChild(list->itemGroup, item);
        else if (previous)
            XuiElementInsertChild(list->object, item, previous, next);
        else
            XuiElementAddChild(list->object, item);
    }
    return 0;
}

// Puts the skin's parts back into the list, on top of the items.
void AddParts(XuiListData* list, bool unlink)
{
    XuiSetLoading(1);
    for (void* const part : {list->scrollEndFirst, list->scrollEndLast, list->scrollBar, list->itemGroup, list->watermark})
    {
        if (!part)
            continue;
        if (unlink)
            XuiElementUnlink(part);
        XuiElementAddChild(list->object, part);
    }
    XuiSetLoading(0);
}

float NodeFloat(const XuiXurObject* node, const char16_t* name, float value)
{
    const XUIElementPropVal* const property = XuiXurObject_Property(node, name);
    return property ? XuiValue_Float(property) : value;
}

// 0x82A3F750. Asks for the number of items again, and brings the ones in view up to date.
void XuiList_util_82A3F750(XuiListData* list)
{
    const int32_t before = list->itemCount;
    void* const outer = XuiGetOuter(list->object);
    list->itemCount = static_cast<int32_t>(Common_util_823B1660(outer));
    if (list->hasItemSizes)
    {
        list->topSizes.count = 0;
        list->topSizes.first = 0;
        list->lastPageSizes.count = 0;
        list->lastPageSizes.first = 0;
    }

    if (!list->itemCount)
    {
        list->topItem = -1;
        list->currentItem = -1;
        list->currentControlIndex = -1;
        for (void* const item : list->items)
        {
            XuiControl_SetTabIndex(item, -1);
            XuiElementSetShow(item, 0);
        }
        if (list->scrollEndLast)
            XuiHtmlControl_SetScrollEndState(list->scrollEndLast, kScrollEndNone);
        if (list->scrollEndFirst)
            XuiHtmlControl_SetScrollEndState(list->scrollEndFirst, kScrollEndNone);
        if (list->scrollBar)
            XuiHtmlControl_SetScrollBar(list->scrollBar, 0, 0, 0);
        return;
    }
    if (!before)
    {
        XuiList_util(outer, 0);
        Common_util_82570CA0(outer, 0);
        if (list->scrollBar)
            XuiHtmlControl_SetScrollBar(list->scrollBar, list->itemCount, 0, XuiList_util_82A37990(list));
        return;
    }
    if (list->currentItem >= list->itemCount)
    {
        list->currentItem = -1;
        list->currentControlIndex = -1;
    }
    const int32_t lastTop = XuiList_util_82A3EB50(list);
    if (list->topItem > lastTop)
    {
        XuiList_util(outer, lastTop);
        UpdateScrollBar(list);
        return;
    }

    void* const focus = XuiElementGetFocusInside(list->object);
    const bool enabled = XuiControlIsEnabled(list->object) != 0;
    for (int32_t i = 0; i < ItemsMade(list); ++i)
    {
        void* const item = list->items[i];
        const int32_t index = list->topItem + i;
        if (index >= list->itemCount)
        {
            XuiControl_SetTabIndex(item, -1);
            if (XuiElementIsShown_82A25F30(item))
                XuiElementSetShow(item, 0);
            continue;
        }
        XuiControl_SetTabIndex(item, index);
        if (!XuiElementIsShown_82A25F30(item))
        {
            XuiElementSetShow(item, 1);
            XuiSend_XM_2006(item);
        }
        if (list->isCheckable)
            XuiSend_XM_2001_82A2FEF8(item, XuiSend_XM_2019(outer, index));
        const int32_t itemEnabled = enabled ? XuiSend_XM_2024(outer, index) : 0;
        if ((itemEnabled != 0) != (XuiControlIsEnabled(item) != 0))
            XuiControl_XuiMessage(item, itemEnabled);
        if (index != list->currentItem)
            continue;

        const int32_t previous = list->currentControlIndex;
        list->currentControlIndex = i;
        if (focus == outer)
        {
            FocusCurrent(list, focus);
        }
        else if (!XuiElementIsDescendant_thunk(list->object, focus) && previous != i)
        {
            XuiSend_XM_2006(item);
            if (previous >= 0 && previous < ItemsMade(list))
                XuiSend_XM_2006(list->items[previous]);
        }
    }
    XuiList_PlaceItems(list);
    if (list->scrollEndLast)
        XuiHtmlControl_SetScrollEndState(list->scrollEndLast, LastEndState(list));
    if (list->scrollEndFirst)
        XuiHtmlControl_SetScrollEndState(list->scrollEndFirst, FirstEndState(list));
    UpdateScrollBar(list);
}

// 0x82A404E0. Makes the list's items from the skin's, as many as fit the list.
int32_t UsesStr_Width(XuiListData* list, const XuiXurObject* visual)
{
    void* item = nullptr;
    int32_t result = XuiLoad_XuiCreateFromNode_82A29780(list->skinItem, &item, 1, 1, 0);
    if (result < 0)
        return result;
    result = XuiElementGetBounds(item, &list->skinItemWidth, &list->skinItemHeight);
    XuiDestroyObject(item);
    if (result < 0)
        return result;

    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(list->object, &width, &height);
    XuiList_SetItemSizes(list, NodeFloat(visual, u"Width", width), NodeFloat(visual, u"Height", height));

    int32_t count = 1;
    if (list->makesItemsToFit)
    {
        XuiList_util_82A34530(list, &width, &height);
        result = XuiList_FitItems(list, width, height, &count);
        if (result < 0)
            return result;
    }
    else
    {
        list->itemsPerColumn = 1;
        list->itemsPerRow = 1;
    }
    if (list->currentControlIndex >= count)
        list->currentItem += list->currentControlIndex - count - 1;

    list->items.assign(static_cast<size_t>(count), nullptr);
    for (int32_t i = 0; i < count; ++i)
    {
        result = XuiList_util_82A378E8(list, i);
        if (result < 0)
            return result;
    }
    result = MakeScrollItems(list, XuiList_IsRow(list) ? list->itemsPerColumn : list->itemsPerRow, nullptr, nullptr);
    if (result < 0)
        return result;
    AddParts(list, false);

    list->focusDidNotFit = 0;
    XuiList_util_82A3F750(list);
    if (list->currentItem != -1 && list->focusDidNotFit)
    {
        // The item with the focus didn't fit, so the list scrolls on until it does.
        const int32_t lastTop = XuiList_util_82A3EB50(list);
        for (int32_t top = list->topItem + 1; list->focusDidNotFit && top <= lastTop; ++top)
        {
            list->focusDidNotFit = 0;
            XuiList_util(list->object, top);
        }
    }
    return 0;
}

// 0x82A2E340. Items of a list that fits as many as it can don't grow along the way it scrolls.
void UsesStr_InterItemSpacing_helper_82A2E340(XuiListData* list)
{
    list->makesItemsToFit = 0;
    switch (list->layout)
    {
    case kListVertical:
        list->itemAnchor &= ~(kAnchorTop | kAnchorBottom);
        break;
    case kListHorizontal:
        list->itemAnchor &= ~(kAnchorLeft | kAnchorRight);
        break;
    case kListVerticalGrid:
    case kListHorizontalGrid:
        list->itemAnchor &= ~(kAnchorLeft | kAnchorTop | kAnchorRight | kAnchorBottom);
        break;
    default:
        return;
    }
    list->makesItemsToFit = 1;
}

// Inlined in 0x82A40C88: what the skin's item says of all of them.
int32_t ReadSkinItem(XuiListData* list, void* item)
{
    int32_t result = XuiElementGetPosition(item, &list->firstItemPosition);
    if (result >= 0)
        result = XuiElementGetBounds(item, &list->itemWidth, &list->itemHeight);
    if (result >= 0)
        result = XuiElementGetAnchor(item, &list->itemAnchor);
    if (result < 0)
        return result;
    const auto* const data = static_cast<const XuiListItemData*>(XuiObject_XuiGetInstance(item, g_xuiListItemClass));
    if (!data)
        return kXuiErrorNoElement;
    list->layout = data->layout;
    list->isCheckable = (data->flags & kListItemCheckable) != 0;
    list->keepsSizeUnfocused = (data->flags & kListItemKeepSizeUnfocused) != 0;
    list->scrollsSmoothly = (data->flags & kListItemSmoothScroll) != 0;
    list->scrollBaseSpeed = std::max(data->scrollBaseSpeed, 0.0f);
    list->scrollSpeed = 0.0f;
    list->scrollMaxSpeed = std::max(data->scrollMaxSpeed, 0.0f);
    list->scrollAcceleration = std::max(data->scrollAcceleration, 0.0f);
    list->currentHeight = list->itemHeight;
    list->currentWidth = list->itemWidth;
    list->skinCurrentWidth = std::max(list->skinItemWidth, data->selectedSize[0]);
    list->skinCurrentHeight = std::max(list->skinItemHeight, data->selectedSize[1]);
    list->spacingDown = std::max(data->itemSpacing[1], 0.0f);
    list->spacingAcross = std::max(data->itemSpacing[0], 0.0f);
    UsesStr_InterItemSpacing_helper_82A2E340(list);
    return 0;
}

bool HasId(void* element, std::u16string_view name)
{
    const char16_t* id = nullptr;
    XuiObject_XuiGetInstance_wrapper_82242A68(element, &id);
    return id && name == id;
}

// The first child of the class, or null.
void* FindChildOfClass(void* parent, void* objectClass)
{
    void* child = nullptr;
    XuiElementGetFirstChild(parent, &child);
    while (child && !XuiGetClassObject(child, objectClass))
    {
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
    return child;
}

// Takes the visual's child when it's a part of the list; template_ gets the skin's item.
int32_t TakePart(XuiListData* list, void* child, void** template_)
{
    if (const void* const end = XuiObject_XuiGetInstance(child, g_xuiScrollEndClass))
    {
        const uint32_t direction = static_cast<const XuiScrollEndData*>(end)->direction;
        void*& part = direction == 0 || direction == 2 ? list->scrollEndFirst : list->scrollEndLast;
        if (!part)
            part = child;
        return 0;
    }
    if (XuiGetClassObject(child, g_xuiScrollBarClass))
    {
        if (!list->scrollBar)
            list->scrollBar = child;
        return 0;
    }
    if (HasId(child, u"ListWatermark"))
    {
        list->watermark = child;
        return 0;
    }
    if (*template_)
        return 0;
    if (XuiGetClassObject(child, g_xuiGroupClass))
    {
        if (!HasId(child, u"ListItemGroup"))
            return 0;
        list->itemGroup = child;
        *template_ = FindChildOfClass(child, g_xuiListItemClass);
    }
    else if (XuiGetClassObject(child, g_xuiListItemClass))
    {
        *template_ = child;
    }
    return *template_ ? ReadSkinItem(list, *template_) : 0;
}

XuiXurObject* FindNode(XuiXurObject* parent, void* objectClass, const char16_t* id)
{
    for (uint32_t i = 0; i < XuiXurObject_ChildCount(parent); ++i)
    {
        XuiXurObject* const node = XuiXurObject_Child(parent, i);
        if (!XuiClassDerivesFrom(XuiFindClass(XuiXurObject_ClassName(node)), objectClass))
            continue;
        if (!id)
            return node;
        const XUIElementPropVal* const property = XuiXurObject_Property(node, u"Id");
        const char16_t* const nodeId = property ? XuiValue_String(property) : nullptr;
        if (nodeId && std::u16string_view(nodeId) == id)
            return node;
    }
    return nullptr;
}

// 0x82A40C88. Takes the visual's parts for the list, and its item to make the others like.
int32_t UsesStr_InterItemSpacing(XuiListData* list, void* visual)
{
    XuiList_util_82A343D0(list);
    void* skinItem = nullptr;
    void* child = nullptr;
    XuiElementGetFirstChild(visual, &child);
    while (child)
    {
        const int32_t result = TakePart(list, child, &skinItem);
        if (result < 0)
            return result;
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
    if (!skinItem)
        return kXuiErrorNoListItem;

    XuiSetLoading(1);
    for (void* const part : {list->scrollEndFirst, list->scrollEndLast, list->scrollBar, list->itemGroup, list->watermark, skinItem})
    {
        if (part)
            XuiElementUnlink(part);
    }
    XuiSetLoading(0);
    XuiDestroyObject(skinItem);

    const char16_t* id = nullptr;
    int32_t result = XuiObject_XuiGetInstance_wrapper_82242A68(visual, &id);
    if (result < 0)
        return result;
    XuiXurObject* node = nullptr;
    const char16_t* path = nullptr;
    int32_t prefixed = 0;
    result = XuiVisual_Find(id, XuiElementGetVisualPrefix(list->object), &node, &path, &prefixed);
    if (result < 0)
        return result;
    XuiXurObject* const parent = list->itemGroup ? FindNode(node, g_xuiGroupClass, u"ListItemGroup") : node;
    list->skinItem = parent ? FindNode(parent, g_xuiListItemClass, nullptr) : nullptr;
    if (!list->skinItem)
        return kXuiErrorUnexpected;
    return std::min(UsesStr_Width(list, node), 0);
}

// 0x82A3FBB8. Lays the list out for its new size, and makes or destroys items when more or fewer fit.
int32_t XuiList_ObjectProc_helper_82A3FBB8(XuiListData* list, const XuiSizeData* sizes)
{
    if (list->items.empty())
        return 0;
    uint32_t anchor = 0;
    int32_t result = 0;
    for (void* const part : {list->scrollEndFirst, list->scrollEndLast, list->scrollBar, list->watermark})
    {
        if (!part)
            continue;
        result = XuiElementGetAnchor(part, &anchor);
        if (result < 0)
            return result;
        XuiElement_ApplyAnchor(part, anchor, sizes->newWidth, sizes->newHeight, 0);
    }
    float oldWidth = sizes->oldWidth;
    float oldHeight = sizes->oldHeight;
    float width = sizes->newWidth;
    float height = sizes->newHeight;
    if (list->itemGroup)
    {
        XuiElementGetBounds(list->itemGroup, &oldWidth, &oldHeight);
        result = XuiElementGetAnchor(list->itemGroup, &anchor);
        if (result < 0)
            return result;
        XuiElement_ApplyAnchor(list->itemGroup, anchor, width, height, 0);
        XuiElementGetBounds(list->itemGroup, &width, &height);
    }

    if (list->layout == kListVerticalGrid || list->layout == kListHorizontalGrid)
    {
        PlaceAll(list);
    }
    else
    {
        for (void* const item : list->items)
            XuiElement_ApplyAnchor(item, list->itemAnchor, width, height, 0);
    }
    if (!list->currentIsHigher && !list->currentIsWider)
    {
        result = XuiElementGetBounds(list->items[0], &list->itemWidth, &list->itemHeight);
        if (result < 0)
            return result;
    }
    else
    {
        float scale[3] = {1.0f, 1.0f, 1.0f};
        result = XuiElementGetAnchor(list->items[0], &anchor);
        if (result >= 0)
            result = MultiPlayerCollectPoints_util(list->items[0], scale);
        if (result < 0)
            return result;
        constexpr uint32_t kAcross = kAnchorLeft | kAnchorRight;
        constexpr uint32_t kDown = kAnchorTop | kAnchorBottom;
        if ((anchor & kAcross) == kAcross)
            list->itemWidth += (width - oldWidth) / scale[0];
        if ((anchor & kDown) == kDown)
            list->itemHeight += (height - oldHeight) / scale[1];
    }
    if (!list->makesItemsToFit)
        return 0;

    int32_t count = 0;
    result = XuiList_FitItems(list, width, height, &count);
    if (result < 0)
        return result;
    const int32_t before = ItemsMade(list);
    if (count < before)
    {
        if (list->currentControlIndex >= count)
            Common_util_82570CA0(list->object, list->topItem + count - 1);
        for (int32_t i = count; i < before; ++i)
            XuiDestroyObject(list->items[i]);
        list->items.resize(static_cast<size_t>(count));
        if (list->currentControlIndex >= count)
            list->currentControlIndex = count - 1;
        PlaceAll(list);
        XuiList_util_82A3F750(list);
    }
    else if (count > before)
    {
        const XuiElementData* const first = XuiElement_FromHandle(list->items[0]);
        list->items.resize(static_cast<size_t>(count), nullptr);
        for (int32_t i = before; i < count; ++i)
        {
            result = XuiList_util_82A378E8(list, i);
            if (result < 0)
            {
                list->items.resize(static_cast<size_t>(i));
                return result;
            }
            XuiElement_CopyLayoutReference(XuiElement_FromHandle(list->items[i]), first);
        }
        PlaceAll(list);
        AddParts(list, true);
        XuiList_util_82A3F750(list);
    }
    else if (list->currentIsHigher || list->currentIsWider)
    {
        PlaceAll(list);
    }

    const int32_t line = XuiList_IsRow(list) ? list->itemsPerColumn : list->itemsPerRow;
    if (static_cast<int32_t>(list->scrollItems.size()) >= line)
        return 0;
    for (void* const item : list->scrollItems)
        XuiDestroyObject(item);
    list->scrollItems.clear();
    void* previous = nullptr;
    void* next = nullptr;
    if (!list->itemGroup)
    {
        XuiElementGetFirstChild(list->object, &previous);
        XuiElementGetNext(previous, &next);
    }
    return MakeScrollItems(list, line, previous, next);
}

// Inlined in message 2011: how many of the sizes in topSizes are in view, starting with the top item.
int32_t CountMeasuredInView(XuiListData* list)
{
    float width = 0.0f;
    float height = 0.0f;
    XuiList_util_82A34530(list, &width, &height);
    XuiList_util_82A37CE8(list, list->topItem, list->currentItem);
    const bool vertical = list->layout == kListVertical;
    const float space = vertical ? height : width;
    const float spacing = vertical ? list->spacingDown : list->spacingAcross;
    XuiListSizeRing& sizes = list->topSizes;
    if (!sizes.count)
        return 1;
    int32_t count = 1;
    float used = (vertical ? sizes[0].height : sizes[0].width) + spacing;
    while (count < ItemsMade(list) && count < sizes.count && list->topItem + count < list->itemCount)
    {
        used += vertical ? sizes[count].height : sizes[count].width;
        if (used > space)
            break;
        used += spacing;
        ++count;
    }
    return count;
}

// Message 2011: shows the items from another one on.
int32_t ScrollTo(XuiListData* list, int32_t* top)
{
    if (*top < 0)
        return kXuiErrorArgument;
    if (!list->itemCount)
    {
        *top = -1;
        return 0;
    }
    if (*top == list->topItem)
        return 0;
    *top = std::min(*top, XuiList_util_82A3EB50(list));
    if (const int32_t line = XuiList_LineLength(list))
        *top -= *top % line;
    if (*top == list->topItem)
        return 0;

    // Going round from one end to the other counts as going on the same way.
    bool forward = list->topItem < *top;
    if (XuiList_FixedWraps(list))
    {
        if (list->topItem == list->itemCount - 1 && *top == 0)
            forward = true;
        else if (list->topItem == 0 && *top == list->itemCount - 1)
            forward = false;
    }
    list->topItem = *top;
    const int32_t inView = list->hasItemSizes ? CountMeasuredInView(list) : XuiList_util_82A37990(list);
    list->currentControlIndex = list->currentItem >= list->topItem && list->currentItem < list->topItem + inView ? list->currentItem - list->topItem : -1;

    void* const outer = XuiGetOuter(list->object);
    const bool enabled = XuiControlIsEnabled(list->object) != 0;
    for (int32_t i = 0; i < ItemsMade(list); ++i)
    {
        void* const item = list->items[i];
        const int32_t index = list->topItem + i;
        if (index >= list->itemCount)
        {
            XuiControl_SetTabIndex(item, -1);
            XuiElementSetShow(item, 0);
            continue;
        }
        XuiControl_SetTabIndex(item, index);
        XuiElementSetShow(item, 1);
        if (list->isCheckable)
            XuiSend_XM_2001_82A2FEF8(item, XuiSend_XM_2019(outer, index));
        XuiControl_XuiMessage(item, enabled ? XuiSend_XM_2024(outer, index) : 0);
    }

    void* const focus = XuiElementGetFocusInside(list->object);
    const bool inside = focus && XuiElementIsDescendant_thunk(list->object, focus);
    if (list->currentControlIndex == -1)
    {
        if (inside)
            XuiList_util_82A2D540(list, focus);
    }
    else if (focus && (focus == outer || inside) && focus != CurrentControl(list))
    {
        FocusCurrent(list, focus);
    }

    XuiList_PlaceItems(list);
    const bool wraps = XuiList_FixedWraps(list);
    if (list->scrollEndLast)
    {
        const bool more = wraps || !XuiList_util_82A37BD8(list);
        XuiHtmlControl_SetScrollEndState(
            list->scrollEndLast, more ? (forward ? kScrollEndScrolling : kScrollEndMore) : kScrollEndNone);
    }
    if (list->scrollEndFirst)
    {
        const bool more = wraps || list->topItem > 0;
        XuiHtmlControl_SetScrollEndState(
            list->scrollEndFirst, more ? (forward ? kScrollEndMore : kScrollEndScrolling) : kScrollEndNone);
    }
    UpdateScrollBar(list);
    return 0;
}

// Message 2008: makes another item the current one, and tells the list's parents.
void SetCurrent(XuiListData* list, int32_t* index)
{
    *index = std::min(std::max(*index, -1), list->itemCount - 1);
    if (*index == list->currentItem)
        return;
    const int32_t previous = list->currentItem;
    const int32_t previousPlace = list->currentControlIndex;
    list->currentItem = *index;
    list->currentControlIndex = *index >= list->topItem && *index < list->topItem + XuiList_util_82A37990(list)
        ? *index - list->topItem
        : -1;

    void* const outer = XuiGetOuter(list->object);
    if (!list->items.empty())
    {
        XuiList_PlaceItems(list);
        void* const focus = XuiElementGetFocusInside(list->object);
        if (focus && focus == outer)
        {
            if (list->currentControlIndex != -1)
                FocusCurrent(list, focus);
        }
        else if (!focus || !XuiElementIsDescendant_thunk(list->object, focus))
        {
            if (previousPlace >= 0 && previousPlace < ItemsMade(list))
                XuiSend_XM_2006(list->items[previousPlace]);
            if (void* const control = CurrentControl(list))
                XuiSend_XM_2006(control);
        }
        else if (list->currentControlIndex != -1)
        {
            FocusCurrent(list, focus);
        }
        else if (XuiList_util_82A2D540(list, focus) < 0)
        {
            list->currentControlIndex = previousPlace;
            list->currentItem = previous;
        }
    }
    XuiBubble_XM_NOTIFY_4(outer, list->currentItem, previous);
}

// Scrolls on until the current item is in view; the Xbox has no end to it when that can't be.
void ScrollToCurrent(XuiListData* list)
{
    while (list->currentControlIndex == -1)
    {
        const int32_t top = list->topItem;
        XuiList_util(XuiGetOuter(list->object), top + 1);
        if (list->topItem == top)
            return;
    }
}

// 0x82A3CEB0. A page of a list whose items have sizes of their own.
void XuiList_ObjectProc_helper_82A3CEB0(XuiListData* list, int32_t key)
{
    void* const outer = XuiGetOuter(list->object);
    const int32_t inView = XuiList_util_82A37990(list);
    if (key == kXuiKeyPageUp)
    {
        if (list->currentControlIndex > 0)
        {
            Common_util_82570CA0(outer, list->topItem);
            return;
        }
        if (list->topItem <= 0)
            return;
        const int32_t last = list->currentItem - 1;
        int32_t top = std::max(list->topItem - inView, 0);
        while (true)
        {
            const int32_t before = list->topItem;
            XuiList_util(outer, top);
            Common_util_82570CA0(outer, list->topItem);
            if (list->topItem + XuiList_util_82A37990(list) - 1 >= last || list->topItem == before)
                return;
            top = list->topItem + 1;
        }
    }
    if (list->currentControlIndex < inView - 1)
    {
        Common_util_82570CA0(outer, list->topItem + inView - 1);
        ScrollToCurrent(list);
        return;
    }
    if (list->currentItem >= list->itemCount - 1)
        return;
    // The current item can be bigger than the others, so the page is measured until its last item stays the same.
    const int32_t top = list->currentItem + 1;
    XuiList_util_82A37CE8(list, top, list->currentItem);
    int32_t last = XuiList_ObjectProc_helper_82A345A8(list);
    while (true)
    {
        XuiList_util_82A37CE8(list, top, last);
        const int32_t next = XuiList_ObjectProc_helper_82A345A8(list);
        if (next >= last)
            break;
        last = next;
    }
    Common_util_82570CA0(outer, last);
    XuiList_util(outer, top);
}

// Message 36: a page up or down, first to the edge of the view and then on.
void OnPageKey(XuiListData* list, XuiMessage* message)
{
    const int32_t key = XuiInput_GetNavDirection(message->payload, 0);
    if (key != kXuiKeyPageUp && key != kXuiKeyPageDown)
        return;
    message->isHandled = 1;
    if (list->topItem < 0)
        return;
    if (list->hasItemSizes)
    {
        XuiList_ObjectProc_helper_82A3CEB0(list, key);
        return;
    }

    void* const outer = XuiGetOuter(list->object);
    const bool shown = XuiList_shared_82A37AD0(list);
    const int32_t inView = XuiList_util_82A37990(list);
    int32_t top = list->topItem;
    if (key == kXuiKeyPageUp)
    {
        const bool atEdge = XuiList_ObjectProc_helper_82A37B38(list);
        if (list->itemCount <= inView || !top)
        {
            if (!atEdge && shown)
                Common_util_82570CA0(outer, 0);
            return;
        }
        if (!atEdge && shown)
        {
            Common_util_82570CA0(outer, top);
            return;
        }
        top = std::max(top - inView, 0);
        if (shown)
            Common_util_82570CA0(outer, std::max(list->currentItem - list->topItem + top, 0));
    }
    else
    {
        const bool atEdge = XuiList_ObjectProc_helper_82A37B80(list);
        if (list->itemCount <= inView || top + inView >= list->itemCount)
        {
            if (!atEdge && shown)
                Common_util_82570CA0(outer, list->itemCount - 1);
            return;
        }
        if (!atEdge && shown)
        {
            Common_util_82570CA0(outer, top + inView - 1);
            return;
        }
        top += inView;
        if (top + inView >= list->itemCount)
            top = list->itemCount - inView;
        const int32_t line = XuiList_LineLength(list);
        if (line && top % line)
            top += line - top % line;
        if (shown)
            Common_util_82570CA0(outer, std::min(list->currentItem - list->topItem + top, list->itemCount - 1));
    }
    XuiList_util(outer, top);
}

// Makes the item current; whether the view has to scroll for it as well, by the lines given.
bool MoveBeyondView(XuiListData* list, int32_t item, int32_t by)
{
    void* const outer = XuiGetOuter(list->object);
    const int32_t top = list->topItem;
    Common_util_82570CA0(outer, item);
    if (item == list->currentItem && top == list->topItem)
        XuiList_util(outer, top + by);
    return true;
}

// A step towards the start; whether the list moved without the place in view changing.
bool StepBack(XuiListData* list, int32_t place, int32_t line)
{
    void* const outer = XuiGetOuter(list->object);
    const int32_t current = list->currentItem;
    if (place >= line)
    {
        Common_util_82570CA0(outer, current - line);
        return false;
    }
    if (list->topItem > 0)
        return MoveBeyondView(list, current - line, -line);
    if (list->topItem || !(list->flags & kListWrap))
        return false;
    // Round to the same place in the last line, or to the last item when that line is shorter.
    const int32_t rest = list->itemCount % line;
    int32_t item = list->itemCount - 1;
    if (!rest)
        item += current + 1 - line;
    else if (current < rest)
        item += current + 1 - rest;
    XuiList_ObjectProc_helper_82A301A8(outer, item);
    return true;
}

// A step towards the end; whether the list moved without the place in view changing.
bool StepOn(XuiListData* list, int32_t place, int32_t line)
{
    void* const outer = XuiGetOuter(list->object);
    const int32_t current = list->currentItem;
    const bool wraps = (list->flags & kListWrap) != 0;
    if (list->hasItemSizes)
    {
        if (current >= list->itemCount - 1)
        {
            if (wraps)
                XuiList_ObjectProc_helper_82A301A8(outer, 0);
            return wraps;
        }
        Common_util_82570CA0(outer, current + 1);
        if (list->currentControlIndex != -1)
            return false;
        ScrollToCurrent(list);
        return true;
    }
    const int32_t next = std::min(current + line, list->itemCount - 1);
    const int32_t rest = list->itemCount % line;
    const int32_t lastLine = list->itemCount - (rest ? rest : line);
    const int32_t lastInView = (std::max(XuiList_util_82A37990(list), 1) - 1) / line * line;
    if (place < std::min(lastLine, lastInView))
    {
        Common_util_82570CA0(outer, next);
        return false;
    }
    if (current - current % line + line < list->itemCount)
        return MoveBeyondView(list, next, line);
    if (wraps)
        XuiList_ObjectProc_helper_82A301A8(outer, current % line);
    return wraps;
}

// Message 2022: moves the current item; unhandled at the ends, so that the focus can leave the list.
void OnNavigate(XuiListData* list, XuiMessage* message)
{
    auto* const data = static_cast<XuiNavigateData*>(message->payload);
    if (data->direction == kXuiNavigateTabForward || data->direction == kXuiNavigateTabBackward)
    {
        data->source = list->object;
        return;
    }
    if (XuiGetClassObject(data->source, g_xuiListClass) == list->object)
        return;
    const bool smooth = XuiList_ObjectProc_helper_82A39B30(list, data);
    if (!smooth)
    {
        const auto found = std::find(list->items.begin(), list->items.end(), data->source);
        if (found == list->items.end())
            return;
        const auto place = static_cast<int32_t>(found - list->items.begin());
        const int32_t line = std::max(XuiList_LineLength(list), 1);
        const bool row = XuiList_IsRow(list);
        const bool grid = list->layout == kListVerticalGrid || list->layout == kListHorizontalGrid;
        void* const outer = XuiGetOuter(list->object);
        bool moved = false;
        if (data->direction == (row ? kXuiNavigateLeft : kXuiNavigateUp))
        {
            moved = StepBack(list, place, line);
        }
        else if (data->direction == (row ? kXuiNavigateRight : kXuiNavigateDown))
        {
            moved = StepOn(list, place, line);
        }
        else if (grid && data->direction == (row ? kXuiNavigateUp : kXuiNavigateLeft))
        {
            if (place % line)
                Common_util_82570CA0(outer, list->currentItem - 1);
        }
        else if (grid && data->direction == (row ? kXuiNavigateDown : kXuiNavigateRight))
        {
            if (place % line < line - 1 && list->currentItem < list->itemCount)
                Common_util_82570CA0(outer, list->currentItem + 1);
        }
        if (list->currentControlIndex == place && !moved)
            return;
    }
    message->isHandled = 1;
    data->isStopped = 1;
}

// Message 12: the list hands the focus on to its current item.
void OnSetFocus(XuiListData* list, XuiMessage* message)
{
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    message->isHandled = 1;
    void* const outer = XuiGetOuter(list->object);
    XuiMessage notify{};
    XuiNotifyData data;
    void* previous = nullptr;
    XuiMsgInit_XM_NOTIFY_2(&notify, &data, &previous, outer, focus->otherElement);
    void* parent = nullptr;
    XuiElementGetParent(outer, &parent);
    XuiBubbleMessage(parent, &notify);

    void* const control = CurrentControl(list);
    if (control && !(list->flags & kListTakesFocus))
    {
        j_XuiElementSetUserFocus(control, focus->user);
        if (list->scrollEndLast)
            XuiHtmlControl_SetScrollEndState(list->scrollEndLast, LastEndState(list));
    }
    list->flags &= ~kListTakesFocus;
    if (!focus->otherElement || !XuiElementIsDescendant_thunk(list->object, focus->otherElement))
        XuiSend_XM_2006_Focus(outer, 1);
    list->hasFocus = 1;
}

// Message 13: the focus goes; its items' loss of it is told of by notify 3.
void OnKillFocus(XuiListData* list, XuiMessage* message)
{
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    if (XuiElementIsDescendant_thunk(list->object, focus->otherElement))
    {
        message->isHandled = 1;
        void* const outer = XuiGetOuter(list->object);
        XuiMessage notify{};
        XuiNotifyData data;
        void* next = nullptr;
        XuiMsgInit_XM_NOTIFY_3(&notify, &data, &next, outer, focus->otherElement);
        void* parent = nullptr;
        XuiElementGetParent(outer, &parent);
        XuiBubbleMessage(parent, &notify);
    }
    list->hasFocus = 0;
}

bool IsInList(const XuiListData* list, void* element)
{
    return element
        && (XuiElementIsDescendant_thunk(list->object, element) || XuiGetOuter(element) == XuiGetOuter(list->object));
}

// The sizes change with the focus when the current item only stays big while it has it.
void PlaceForFocus(XuiListData* list)
{
    if (!list->hasItemSizes && (list->currentIsHigher || list->currentIsWider))
        XuiList_util_82A3CE50(list);
}

// Message 14 of kind 2: an item got the focus.
void OnItemFocus(XuiListData* list, void* source, void* previous)
{
    if (XuiElementIsDescendant_thunk(list->object, source))
    {
        if (XuiGetClassObject(source, g_xuiListItemClass))
        {
            void* const control = CurrentControl(list);
            if (!control)
            {
                XuiList_util_82A2D540(list, source);
            }
            else if (control != source)
            {
                FocusCurrent(list, source);
                XuiSend_XM_2006(source);
            }
        }
        if (!IsInList(list, previous))
            XuiControlShowFocusState(list->object, 1);
    }
    list->hasFocus = 1;
    PlaceForFocus(list);
}

// Message 14 of kind 3: an item lost it.
void OnItemKillFocus(XuiListData* list, void* next)
{
    const bool left = !IsInList(list, next);
    if (left)
    {
        XuiControlShowFocusState(list->object, 0);
        XuiKillTimer(list->object, kSmoothScrollTimer);
        list->scrollTarget = list->currentItem;
    }
    list->hasFocus = 0;
    PlaceForFocus(list);
    if (left && list->scrollEndLast)
        XuiHtmlControl_SetScrollEndState(list->scrollEndLast, LastEndState(list));
}

// Message 14 of kind 1: an item was pressed, which also changed its check.
void OnItemPress(XuiListData* list, void* source, uint8_t user)
{
    if (list->isCheckable)
    {
        void* const outer = XuiGetOuter(list->object);
        const int32_t check = XuiSend_XM_2000(source);
        if ((XuiSend_XM_2019(outer, XuiControl_GetTabIndex(source)) != 0) != (check != 0))
            XuiSend_XM_2020(outer, XuiControl_GetTabIndex(source), check);
    }
    Common_util_82A31578(list->object, user);
}

void OnNotify(XuiListData* list, XuiMessage* message)
{
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    void* const source = notify->source;
    switch (notify->kind)
    {
    case kXnPress:
        message->isHandled = 1;
        OnItemPress(list, source, *static_cast<const uint8_t*>(notify->payload));
        break;
    case kXnSetFocus:
        OnItemFocus(list, source, *static_cast<void* const*>(notify->payload));
        break;
    case kXnKillFocus:
        OnItemKillFocus(list, *static_cast<void* const*>(notify->payload));
        break;
    case kXnScrollEnd:
        message->isHandled = 1;
        if (source == list->scrollEndFirst)
            XuiHtmlControl_SetScrollEndState(source, FirstEndState(list));
        else if (source == list->scrollEndLast)
            XuiHtmlControl_SetScrollEndState(source, LastEndState(list));
        break;
    case kXnPressing:
    {
        message->isHandled = 1;
        auto* const data = static_cast<XuiNotify7Data*>(notify->payload);
        int32_t again = 0;
        std::memcpy(&again, data->repeatBytes, sizeof(again));
        data->blocksPress = XuiList_util_82A31500(list->object, data->userIndex, again);
        break;
    }
    case kXnScrollBarMoved:
        message->isHandled = 1;
        if (source == list->scrollBar)
        {
            XuiList_util(list->object, *static_cast<const int32_t*>(notify->payload));
            if (!XuiElementContainsFocus(list->object))
                XuiElementSetUserFocus(list->object, kXuiAnyUser);
        }
        break;
    default:
        break;
    }
}

// Message 33: the parts and items the list made belong to it, not to the scene that's saved.
void OnChildSaving(XuiListData* list, XuiMessage* message)
{
    auto* const data = static_cast<XuiChildSavingData*>(message->payload);
    void* parent = nullptr;
    XuiElementGetParent(data->child, &parent);
    if (parent != XuiGetOuter(list->object))
        return;
    void* const child = XuiGetOuter(data->child);
    const bool part = child == list->scrollEndLast || child == list->scrollEndFirst || child == list->scrollBar || child == list->itemGroup
        || child == list->watermark;
    if (!part && std::find(list->items.begin(), list->items.end(), child) == list->items.end())
        return;
    message->isHandled = 1;
    data->answer = 1;
}

// Message 9: a new visual, and new items from it.
int32_t OnSkinChanged(XuiListData* list, XuiMessage* message)
{
    message->isHandled = 1;
    if (KeTlsGetValue_wrapper())
        return 0;
    const int32_t result = XuiControl_ApplyVisualFromHandle(list->object);
    if (result < 0)
    {
        XuiList_util_82A343D0(list);
        return result;
    }
    void* visual = nullptr;
    XuiControlGetVisual(list->object, &visual);
    if (!visual)
        return kXuiErrorUnexpected;
    if (UsesStr_InterItemSpacing(list, visual) < 0)
        XuiList_util_82A343D0(list);
    XuiSend_XM_2006(XuiGetOuter(list->object));
    return 0;
}

// Message 2003: the items follow the list, as far as each is enabled itself.
void OnEnable(XuiListData* list, int32_t enable)
{
    for (int32_t i = 0; i < ItemsMade(list); ++i)
    {
        const int32_t index = list->topItem + i;
        if (index >= list->itemCount)
            continue;
        const int32_t itemEnabled = enable ? XuiSend_XM_2024(XuiGetOuter(list->object), index) : 0;
        if ((itemEnabled != 0) != (XuiControlIsEnabled(list->items[i]) != 0))
            XuiControl_XuiMessage(list->items[i], itemEnabled);
    }
}

// Message 2012; kind 0, all the items, is for the list's owner to answer.
void CountItems(XuiListData* list, XuiMessage* message)
{
    auto* const data = static_cast<int32_t*>(message->payload);
    const bool row = XuiList_IsRow(list);
    switch (data[0])
    {
    case 1:
        data[1] = XuiList_util_82A37990(list);
        break;
    case 3:
        data[1] = ItemsMade(list);
        break;
    case 4:
        data[1] = row ? list->itemsPerRow : list->itemsPerColumn;
        break;
    case 5:
        data[1] = row ? list->itemsPerColumn : list->itemsPerRow;
        break;
    default:
        return;
    }
    message->isHandled = 1;
}

// Message 2020: an item's check changed; its control and the list's parents are told.
void SetItemCheck(XuiListData* list, const int32_t* data)
{
    if (!list->isCheckable || data[0] < 0 || data[0] >= list->itemCount)
        return;
    void* const control = ControlInView(list, data[0]);
    if (control && (XuiSend_XM_2000(control) != 0) != (data[1] != 0))
        XuiSend_XM_2001_82A2FEF8(control, data[1]);
    void* const outer = XuiGetOuter(list->object);
    XuiMessage message{};
    XuiNotifyData notify;
    int32_t check[2];
    XuiMsgInit_XM_NOTIFY_6(&message, &notify, check, outer, data[0], data[1]);
    XuiBubbleMessage(outer, &message);
}

void SetSmoothScroll(XuiListData* list, const XuiSmoothScrollData* data)
{
    list->scrollsSmoothly = data->isSmooth;
    list->scrollBaseSpeed = std::max(data->baseSpeed, 0.0f);
    list->scrollMaxSpeed = std::max(std::max(data->maxSpeed, 0.0f), list->scrollBaseSpeed);
    list->scrollAcceleration = std::max(data->acceleration, 0.0f);
    list->scrollSpeed = std::min(std::max(list->scrollSpeed, list->scrollBaseSpeed), list->scrollMaxSpeed);
}

void GetSmoothScroll(const XuiListData* list, XuiSmoothScrollData* data)
{
    data->isSmooth = list->scrollsSmoothly;
    data->baseSpeed = list->scrollBaseSpeed;
    data->maxSpeed = list->scrollMaxSpeed;
    data->acceleration = list->scrollAcceleration;
    data->currentSpeed = list->scrollState == 2 || list->scrollState == 4 ? -list->scrollSpeed : list->scrollSpeed;
}

// Message 2048: a tab stop or a scene that opens starts at the current item.
void OnEnterTab(XuiListData* list, XuiMessage* message)
{
    auto* const data = static_cast<XuiNavigateData*>(message->payload);
    if (data->direction != 2 && data->direction != 3)
        return;
    void* control = nullptr;
    const int32_t current = Common_util_823B1600(list->object, &control);
    if (current < 0)
        return;
    XuiList_ObjectProc_helper_82A301A8(list->object, current);
    data->isStopped = 1;
    message->isHandled = 1;
}

// 0x82A41410
int32_t XuiList_ObjectProc(void* object, XuiMessage* message, void* instance)
{
    auto* const list = static_cast<XuiListData*>(instance);
    auto* const numbers = static_cast<int32_t*>(message->payload);
    switch (message->id)
    {
    case kXmRender:
        XuiList_ObjectProc_helper_82A399B0(list);
        break;
    case kXmSkinChanged:
        return OnSkinChanged(list, message);
    case kXmDestroy:
        XuiList_util_82A343D0(list);
        break;
    case kXmSetFocus:
        OnSetFocus(list, message);
        break;
    case kXmKillFocus:
        OnKillFocus(list, message);
        break;
    case kXmNotify:
        OnNotify(list, message);
        break;
    case kXmSize:
        message->isHandled = 1;
        XuiList_ObjectProc_helper_82A3FBB8(list, static_cast<const XuiSizeData*>(message->payload));
        break;
    case kXm33:
        OnChildSaving(list, message);
        break;
    case kXmKeyDown:
        OnPageKey(list, message);
        break;
    case kXmKeyUp:
        if (list->scrollState == 3 || list->scrollState == 4)
        {
            XuiKillTimer(object, kSmoothScrollTimer);
            list->scrollTarget = list->currentItem;
            message->isHandled = 1;
        }
        break;
    case kXmTimer:
        list->scrollSpeed = std::min(list->scrollSpeed + list->scrollAcceleration, list->scrollMaxSpeed);
        message->isHandled = 1;
        break;
    case kXmControlSetEnable:
        OnEnable(list, *numbers);
        break;
    case kXm2007:
    {
        auto* const data = static_cast<XuiCurrentItemData*>(message->payload);
        message->isHandled = 1;
        data->index = list->currentItem;
        data->control = CurrentControl(list);
        break;
    }
    case kXm2008:
        message->isHandled = 1;
        SetCurrent(list, numbers);
        break;
    case kXm2010:
        message->isHandled = 1;
        *numbers = list->topItem;
        break;
    case kXm2011:
        message->isHandled = 1;
        return ScrollTo(list, numbers);
    case kXm2012:
        CountItems(list, message);
        break;
    case kXm2013:
    {
        message->isHandled = 1;
        void* visual = nullptr;
        XuiControlGetVisual(object, &visual);
        if (!visual)
        {
            XuiMessage resources{};
            XuiObject_XuiMessage_82A661E0(&resources, kXmInitResources);
            XuiSendMessage(XuiGetOuter(object), &resources);
        }
        XuiList_util_82A3F750(list);
        break;
    }
    case kXm2014:
        message->isHandled = 1;
        XuiList_util_82A3F750(list);
        break;
    case kXm2020:
        message->isHandled = 1;
        SetItemCheck(list, numbers);
        break;
    case kXm2022:
        OnNavigate(list, message);
        break;
    case kXm2024:
        message->isHandled = 1;
        numbers[1] = 1;
        break;
    case kXm2025:
    {
        message->isHandled = 1;
        void* const control = ControlInView(list, numbers[0]);
        if (control && (XuiControlIsEnabled(control) != 0) != (numbers[1] != 0))
            XuiControl_XuiMessage(control, numbers[1]);
        break;
    }
    case kXm2034:
        message->isHandled = 1;
        GetSmoothScroll(list, static_cast<XuiSmoothScrollData*>(message->payload));
        break;
    case kXm2035:
        message->isHandled = 1;
        SetSmoothScroll(list, static_cast<const XuiSmoothScrollData*>(message->payload));
        break;
    case kXm2048:
        OnEnterTab(list, message);
        break;
    default:
        break;
    }
    return 0;
}

// Port-only: XuiListData has vectors, so XUI can't be given an offset in it.
int32_t XuiList_GetWrap(uint32_t, void* object, XUIElementPropVal* value)
{
    const auto* const list = static_cast<const XuiListData*>(XuiObject_XuiGetInstance(object, g_xuiListClass));
    if (!list)
        return kXuiErrorNoElement;
    XUIElementPropVal_SetBool(value, (list->flags & kListWrap) != 0);
    return 0;
}

int32_t XuiList_SetWrap(uint32_t, void* object, const XUIElementPropVal* value)
{
    auto* const list = static_cast<XuiListData*>(XuiObject_XuiGetInstance(object, g_xuiListClass));
    if (!list)
        return kXuiErrorNoElement;
    if (value->type != kXuiValueBool)
        return kXuiErrorArgument;
    if (XuiValue_Number(value))
        list->flags |= kListWrap;
    else
        list->flags &= ~kListWrap;
    return 0;
}
} // namespace

int32_t XuiList_Register()
{
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"Wrap", kXuiValueBool, 0, XuiDefault_False(), 0, XuiList_SetWrap, XuiList_GetWrap)};
    return XuiClass_Register(u"XuiList", u"XuiControl", XuiList_ObjectProc, XuiInstance_Create<XuiListData>,
                             XuiInstance_Delete<XuiListData>, kProperties,
                             static_cast<uint32_t>(std::size(kProperties)), &g_xuiListClass);
}
