#include <algorithm>
#include <cmath>

#include "platform/platform.h"
#include "xui/list.h"

// Where a list's items go: how many there are, the place and size of each, and the smooth scrolling.

namespace
{
constexpr uint32_t kSmoothScrollTimer = 1;
constexpr uint32_t kSmoothScrollRepeat = 16;
constexpr uint32_t kLongestStep = 34;
constexpr float kSecondsPerMillisecond = 0.001f;
constexpr float kSmallestDifference = 0.00000011920929f;
constexpr float kSmallestItem = 1.0f;

// Inlined at each use: how many items of the size and spacing fit; a last one without its spacing counts too.
int32_t CountThatFit(float space, float size, float spacing)
{
    const float count = space / (size + spacing);
    double whole = 0.0;
    const double part = std::modf(static_cast<double>(count), &whole);
    return static_cast<int32_t>(part * (size + spacing) < size ? std::floor(count) : std::ceil(count));
}

float RoundedScale(float size, float from, float to)
{
    return std::floor(to / from * size + 0.5f);
}

float AtLeastZero(float value)
{
    return value >= 0.0f ? value : 0.0f;
}

int32_t ItemsMade(const XuiListData* list)
{
    return static_cast<int32_t>(list->items.size());
}

// Inlined at each use: asks the list's owner for the item's size, which starts as the list's.
void AskItemSize(XuiListData* list, int32_t item, bool current, float* width, float* height)
{
    XuiMessage message;
    XuiItemSizeData data;
    XuiMessage_InitGetItemSize(&message, &data, item, current, *width, *height);
    if (XuiSendMessage(XuiGetOuter(list->object), &message) >= 0 && message.isHandled)
    {
        *width = AtLeastZero(data.width);
        *height = AtLeastZero(data.height);
    }
}

void MeasureItem(XuiListData* list, XuiListItemSize* size, int32_t item, bool current)
{
    float width = list->currentIsWider && current ? list->currentWidth : list->itemWidth;
    float height = list->currentIsHigher && current ? list->currentHeight : list->itemHeight;
    AskItemSize(list, item, current, &width, &height);
    size->itemIndex = item;
    size->width = width;
    size->height = height;
    size->isCurrent = current;
    size->needsMeasure = 0;
}

// Marks the size as old once the item became or stopped being the current one.
void UpdateCurrent(XuiListItemSize* size, bool current)
{
    if ((size->isCurrent != 0) != current)
    {
        size->isCurrent = current;
        size->needsMeasure = 1;
    }
}

// 0x82A36B50
void XuiRingBuffer_Reallocate(XuiListSizeRing* ring, int32_t capacity)
{
    ring->sizes.assign(static_cast<size_t>(std::max(capacity, 0)), XuiListItemSize{});
    ring->count = 0;
    ring->first = 0;
}

// 0x82A36A28
void XuiRingBuffer_PushBack(XuiListSizeRing* ring, const XuiListItemSize& size)
{
    if (ring->count == ring->Capacity())
        return;
    (*ring)[ring->count] = size;
    ++ring->count;
}

// 0x82A36AC0
void XuiRingBuffer_PushFront(XuiListSizeRing* ring, const XuiListItemSize& size)
{
    if (ring->count == ring->Capacity())
        return;
    if (--ring->first < 0)
        ring->first += ring->Capacity();
    (*ring)[0] = size;
    ++ring->count;
}

// 0x82A2EA88
void XuiRingBuffer_PopFront(XuiListSizeRing* ring)
{
    if (ring->count <= 0)
        return;
    --ring->count;
    ring->first = (ring->first + 1) % ring->Capacity();
}

XuiListItemSize OldSize(int32_t item, bool current)
{
    XuiListItemSize size;
    size.itemIndex = item;
    size.isCurrent = current;
    size.needsMeasure = 1;
    return size;
}

void HideScrollItems(XuiListData* list, int32_t count)
{
    for (int32_t i = 0; i < count && i < static_cast<int32_t>(list->scrollItems.size()); ++i)
        XuiElementSetShow(list->scrollItems[i], 0);
}

void StopSmoothScroll(XuiListData* list)
{
    list->scrollState = 0;
    list->scrollSpeed = 0.0f;
}

// The place and size along the way a list scrolls, so that columns and rows share their code below.
float& Along(Vec4& position, bool vertical)
{
    return vertical ? position.y : position.x;
}

float ItemExtent(void* item, bool vertical)
{
    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(item, &width, &height);
    return vertical ? height : width;
}

float ItemPlace(void* item, bool vertical)
{
    Vec4 position{};
    XuiElementGetPosition(item, &position);
    return Along(position, vertical);
}

// 0x82A38D70, a column's, and 0x82A39390, a row's: scrolls towards the end and gives how far the items move.
float ScrollForward(XuiListData* list, bool vertical)
{
    const int32_t line = vertical ? list->itemsPerRow : list->itemsPerColumn;
    const float spacing = vertical ? list->spacingDown : list->spacingAcross;
    const float origin = vertical ? list->firstItemPosition.y : list->firstItemPosition.x;
    float move = -(list->elapsedTime * list->scrollSpeed);

    int32_t topLine = list->topItem / line;
    const int32_t targetLine = list->scrollTarget / line;
    const int32_t inView = XuiList_CountItemsInView(list);
    const bool passes = (list->scrollState == 3 && targetLine >= inView / line + topLine)
        || (list->scrollState == 1 && targetLine > topLine);
    if (passes && ItemPlace(list->items[0], vertical) + move < origin)
    {
        do
        {
            move += spacing + ItemExtent(list->items[0], vertical);
            XuiList_SetTopItem(list->object, line + list->topItem);
            topLine = list->topItem / line;
        } while (ItemPlace(list->items[0], vertical) + move < origin);

        if (list->scrollState == 3)
        {
            const int32_t lastLine = (XuiList_CountItemsInView(list) / line + topLine - 1) * line;
            const int32_t item = lastLine + list->currentItem % line;
            if (item != list->currentItem)
                XuiList_SetCurrentItem(list->object, item);
        }
    }

    const float place = ItemPlace(list->items[0], vertical);
    if (place + move < origin)
    {
        if (list->scrollState == 3)
            XuiList_SetCurrentItem(list->object, list->scrollTarget);
        StopSmoothScroll(list);
        HideScrollItems(list, line);
        return origin - place;
    }
    if (list->topItem <= 0)
        return move;

    float width = 0.0f;
    float height = 0.0f;
    if (vertical)
    {
        width = list->layout != kListVertical ? list->skinItemWidth : list->itemWidth;
        height = list->skinItemHeight;
        if (list->hasItemSizes)
            XuiList_GetItemSize(list, list->topItem - 1, nullptr, &height);
    }
    else
    {
        width = list->skinItemWidth;
        height = list->layout == kListHorizontal ? list->itemHeight : list->skinItemHeight;
        if (list->hasItemSizes)
            XuiList_GetItemSize(list, list->topItem - 1, &width, nullptr);
    }
    const float extent = vertical ? height : width;
    for (int32_t i = 0; i < line && i < static_cast<int32_t>(list->scrollItems.size()); ++i)
    {
        void* const item = list->scrollItems[i];
        XuiElementSetShow(item, 1);
        Vec4 position{};
        XuiElementGetPosition(list->items[i], &position);
        Along(position, vertical) += move - (spacing + extent);
        XuiElement_SetPositionFromHandle(item, &position);
        XuiElementSetBounds(item, width, height);
        XuiControl_SetTabIndex(item, i - line + list->topItem);
    }
    return move;
}

// 0x82A390D8, a column's, and 0x82A396F8, a row's: scrolls towards the start and gives how far the items move.
float ScrollBackward(XuiListData* list, bool vertical)
{
    const int32_t line = vertical ? list->itemsPerRow : list->itemsPerColumn;
    const float spacing = vertical ? list->spacingDown : list->spacingAcross;
    const float origin = vertical ? list->firstItemPosition.y : list->firstItemPosition.x;
    float move = list->elapsedTime * list->scrollSpeed;

    if (list->scrollTarget < list->topItem)
    {
        const float start = ItemPlace(list->items[0], vertical);
        if (start + move > origin)
        {
            do
            {
                XuiList_SetTopItem(list->object, list->topItem - line);
                move -= spacing + ItemExtent(list->items[0], vertical);
            } while (start + move > origin);

            if (list->scrollState == 4)
                XuiList_SetCurrentItem(list->object, list->currentItem % line + list->topItem);
        }
    }

    const int32_t inView = XuiList_CountItemsInView(list);
    const float place = ItemPlace(list->items[0], vertical);
    if (place + move > origin)
    {
        if (list->scrollState == 4)
            XuiList_SetCurrentItem(list->object, list->scrollTarget);
        StopSmoothScroll(list);
        HideScrollItems(list, line);
        return origin - place;
    }
    if (list->topItem + inView >= list->itemCount)
        return move;

    for (int32_t i = 0; i < line && i < static_cast<int32_t>(list->scrollItems.size()); ++i)
    {
        const int32_t item = list->topItem + i + inView;
        const int32_t before = i - line + inView;
        if (item >= list->itemCount)
            break;
        if (before < 0)
            continue;
        void* const element = list->scrollItems[i];
        XuiElementSetShow(element, 1);
        Vec4 position{};
        XuiElementGetPosition(list->items[before], &position);
        Along(position, vertical) += spacing + ItemExtent(list->items[before], vertical) + move;
        XuiElement_SetPositionFromHandle(element, &position);
        float width = 0.0f;
        float height = 0.0f;
        XuiList_GetItemSize(list, item, &width, &height);
        XuiElementSetBounds(element, width, height);
        XuiControl_SetTabIndex(element, item);
    }
    return move;
}

// 0x82A3D048. The first item of the last page of items with sizes of their own.
int32_t XuiList_GetLastTopItemFromSizes(XuiListData* list)
{
    int32_t top = list->itemCount - 1;
    if (XuiList_UpdateMeasuredSizes(list, list->topItem, list->currentItem) < 0)
        return top;
    float width = 0.0f;
    float height = 0.0f;
    XuiList_GetItemAreaSize(list, &width, &height);
    const bool vertical = list->layout == kListVertical;
    const float space = vertical ? height - list->firstItemPosition.y - list->marginBottom : width - list->firstItemPosition.x - list->marginRight;
    const float spacing = vertical ? list->spacingDown : list->spacingAcross;
    XuiListSizeRing& sizes = list->lastPageSizes;
    float used = 0.0f;
    for (int32_t i = sizes.count - 1; i >= 0; --i)
    {
        const float extent = vertical ? sizes[i].height : sizes[i].width;
        if (extent + used <= space)
            top = sizes[0].itemIndex + i;
        used += spacing + extent;
        if (used > space)
            break;
    }
    return top;
}
} // namespace

bool XuiList_IsRow(const XuiListData* list)
{
    return list->layout == kListHorizontal || list->layout == kListHorizontalFixed || list->layout == kListHorizontalGrid;
}

int32_t XuiList_LineLength(const XuiListData* list)
{
    return XuiList_IsRow(list) ? list->itemsPerColumn : list->itemsPerRow;
}

bool XuiList_FixedWraps(const XuiListData* list)
{
    return (list->layout == kListVerticalFixed || list->layout == kListHorizontalFixed) && (list->flags & kListWrap);
}

// 0x82A34530. The size of what the items are in: the list's "ListItemGroup", or the list.
void XuiList_GetItemAreaSize(XuiListData* list, float* width, float* height)
{
    float itemsWidth = 0.0f;
    float itemsHeight = 0.0f;
    XuiElementGetBounds(list->itemGroup ? list->itemGroup : list->object, &itemsWidth, &itemsHeight);
    if (width)
        *width = itemsWidth;
    if (height)
        *height = itemsHeight;
}

// 0x82A33DB0. The size and place of the item in view; the current one can be bigger than the others.
void XuiList_GetItemPlacement(XuiListData* list, int32_t index, float* size, Vec4* position)
{
    *position = {};
    size[0] = 0.0f;
    size[1] = 0.0f;

    int32_t current = list->currentControlIndex;
    if ((list->currentIsWider || list->currentIsHigher) && current == -1 && list->currentItem >= 0 && list->topItem >= 0)
    {
        const int32_t inView = list->currentItem - list->topItem;
        if (inView >= 0 && inView < ItemsMade(list))
            current = inView;
    }
    const bool showsCurrent = list->hasFocus || list->keepsSizeUnfocused;

    switch (list->layout)
    {
    case kListVertical:
        *position = list->firstItemPosition;
        if (index > current && current >= 0 && showsCurrent)
            position->y += (list->spacingDown + list->skinItemHeight) * static_cast<float>(index - 1) + (list->currentHeight + list->spacingDown);
        else
            position->y += (list->spacingDown + list->skinItemHeight) * static_cast<float>(index);
        if (index == current && showsCurrent)
        {
            position->x = std::floor(list->firstItemPosition.x - (list->currentWidth - list->itemWidth) * 0.5f + 0.5f);
            size[0] = list->currentWidth;
            size[1] = list->currentHeight;
        }
        else
        {
            size[0] = list->itemWidth;
            size[1] = list->skinItemHeight;
        }
        break;
    case kListHorizontal:
        *position = list->firstItemPosition;
        if (index > current && current >= 0 && showsCurrent)
            position->x += (list->spacingAcross + list->skinItemWidth) * static_cast<float>(index - 1) + (list->currentWidth + list->spacingAcross);
        else
            position->x += (list->spacingAcross + list->skinItemWidth) * static_cast<float>(index);
        if (index == current && showsCurrent)
        {
            position->y = std::floor(list->firstItemPosition.y - (list->currentHeight - list->itemHeight) * 0.5f + 0.5f);
            size[0] = list->currentWidth;
            size[1] = list->currentHeight;
        }
        else
        {
            size[0] = list->skinItemWidth;
            size[1] = list->itemHeight;
        }
        break;
    case kListVerticalFixed:
    case kListHorizontalFixed:
        *position = list->firstItemPosition;
        size[0] = list->itemWidth;
        size[1] = list->itemHeight;
        break;
    case kListVerticalGrid:
        position->x = static_cast<float>(index % list->itemsPerRow) * (list->skinItemWidth + list->spacingAcross) + list->firstItemPosition.x;
        position->y = static_cast<float>(index / list->itemsPerRow) * (list->skinItemHeight + list->spacingDown) + list->firstItemPosition.y;
        position->z = list->firstItemPosition.z;
        size[0] = list->skinItemWidth;
        size[1] = list->skinItemHeight;
        break;
    case kListHorizontalGrid:
        position->x = static_cast<float>(index / list->itemsPerColumn) * (list->skinItemWidth + list->spacingAcross) + list->firstItemPosition.x;
        position->y = static_cast<float>(index % list->itemsPerColumn) * (list->skinItemHeight + list->spacingDown) + list->firstItemPosition.y;
        position->z = list->firstItemPosition.z;
        size[0] = list->skinItemWidth;
        size[1] = list->skinItemHeight;
        break;
    default:
        break;
    }
}

// 0x82A345A8. The last item that fits when the sizes in topSizes start the view, or -1.
int32_t XuiList_GetLastItemThatFits(XuiListData* list)
{
    float width = 0.0f;
    float height = 0.0f;
    XuiList_GetItemAreaSize(list, &width, &height);
    XuiListSizeRing& sizes = list->topSizes;
    if (!sizes.count)
        return -1;

    const bool vertical = list->layout == kListVertical;
    const float space = vertical ? height - list->firstItemPosition.y - list->marginBottom : width - list->firstItemPosition.x - list->marginRight;
    const float spacing = vertical ? list->spacingDown : list->spacingAcross;
    int32_t last = sizes[0].itemIndex;
    float used = (vertical ? sizes[0].height : sizes[0].width) + spacing;
    for (int32_t i = 1; i < sizes.count; ++i)
    {
        used += vertical ? sizes[i].height : sizes[i].width;
        if (used > space)
            break;
        used += spacing;
        last = sizes[i].itemIndex;
    }
    return last;
}

// 0x82A347E0. The size of an item that isn't placed yet.
int32_t XuiList_GetItemSize(XuiListData* list, int32_t item, float* width, float* height)
{
    float itemWidth = 0.0f;
    float itemHeight = 0.0f;
    const bool showsCurrent = item == list->currentControlIndex && (list->hasFocus || list->keepsSizeUnfocused);
    switch (list->layout)
    {
    case kListVertical:
        itemWidth = showsCurrent ? list->currentWidth : list->itemWidth;
        itemHeight = showsCurrent ? list->currentHeight : list->skinItemHeight;
        break;
    case kListHorizontal:
        itemWidth = showsCurrent ? list->currentWidth : list->skinItemWidth;
        itemHeight = showsCurrent ? list->currentHeight : list->itemHeight;
        break;
    case kListVerticalFixed:
    case kListHorizontalFixed:
        itemWidth = list->itemWidth;
        itemHeight = list->itemHeight;
        break;
    case kListVerticalGrid:
    case kListHorizontalGrid:
        itemWidth = list->skinItemWidth;
        itemHeight = list->skinItemHeight;
        break;
    default:
        break;
    }
    if (list->hasItemSizes)
        AskItemSize(list, item, list->currentItem == item, &itemWidth, &itemHeight);
    if (width)
        *width = itemWidth;
    if (height)
        *height = itemHeight;
    return 0;
}

// 0x82A37750. Places the item in view, and hides or shows it as it stops or starts to fit.
int32_t XuiList_PlaceItemInView(XuiListData* list, int32_t index, void* item)
{
    float size[2];
    Vec4 position;
    XuiList_GetItemPlacement(list, index, size, &position);
    int32_t result = XuiElement_SetPositionFromHandle(item, &position);
    if (result < 0)
        return result;
    result = XuiElementSetBounds(item, size[0], size[1]);
    if (result < 0)
        return result;

    const bool vertical = list->layout == kListVertical;
    if (!(vertical && list->currentIsHigher) && !(list->layout == kListHorizontal && list->currentIsWider))
        return 0;

    float width = 0.0f;
    float height = 0.0f;
    XuiList_GetItemAreaSize(list, &width, &height);
    const bool shown = XuiElementGetShowState(item) != 0;
    const bool fits = vertical ? position.y + size[1] <= height : position.x + size[0] <= width;
    if (!fits)
    {
        if (shown && index)
        {
            if (XuiElementHasFocus(item))
                list->focusDidNotFit = 1;
            else
                XuiElementSetShow(item, 0);
        }
    }
    else if (!shown && index < list->itemCount - list->topItem)
    {
        XuiElementSetShow(item, 1);
    }
    return 0;
}

// 0x82A378E8. Makes the item in view from the skin's.
int32_t XuiList_CreateItem(XuiListData* list, int32_t index)
{
    void* item = nullptr;
    int32_t result = XuiXur_CreateFromNode(list->skinItem, &item, 1, 1, 0);
    if (result < 0)
        return result;
    result = XuiList_PlaceItemInView(list, index, item);
    if (result < 0)
        return result;
    XuiElementSetShow(item, 0);
    XuiElementAddChild(XuiGetOuter(list->itemGroup ? list->itemGroup : list->object), item);
    list->items[index] = item;
    return 0;
}

// 0x82A37990. How many items are in view.
int32_t XuiList_CountItemsInView(XuiListData* list)
{
    if (list->hasItemSizes)
    {
        int32_t count = ItemsMade(list);
        while (count > 0 && !XuiElementGetShowState(list->items[count - 1]))
            --count;
        return count;
    }
    const int32_t filled = std::min(list->itemCount, ItemsMade(list));
    if (!list->currentIsHigher && !list->currentIsWider)
        return filled;

    float width = 0.0f;
    float height = 0.0f;
    XuiList_GetItemAreaSize(list, &width, &height);
    for (int32_t i = ItemsMade(list) - 1; i >= 0; --i)
    {
        float size[2];
        Vec4 position;
        XuiList_GetItemPlacement(list, i, size, &position);
        if ((list->layout == kListVertical && position.y + size[1] <= height)
            || (list->layout == kListHorizontal && position.x + size[0] <= width))
            return i + 1;
    }
    return std::min(filled, 1);
}

// 0x82A37AD0. Whether the current item is in view.
bool XuiList_IsCurrentInView(XuiListData* list)
{
    return list->currentItem >= 0 && list->currentItem < list->itemCount && list->currentControlIndex >= 0
        && list->currentControlIndex < XuiList_CountItemsInView(list);
}

// 0x82A37B38
bool XuiList_IsCurrentFirstInView(XuiListData* list)
{
    return XuiList_IsCurrentInView(list) && list->currentControlIndex == 0;
}

// 0x82A37B80
bool XuiList_IsCurrentLastInView(XuiListData* list)
{
    return XuiList_IsCurrentInView(list) && list->currentControlIndex + 1 == XuiList_CountItemsInView(list);
}

// 0x82A37BD8. Whether the last item is in view.
bool XuiList_IsLastItemInView(XuiListData* list)
{
    if (!list->hasItemSizes && !list->currentIsHigher && !list->currentIsWider)
        return list->topItem + ItemsMade(list) >= list->itemCount;

    const int32_t last = list->itemCount - list->topItem - 1;
    if (last < 0 || last >= ItemsMade(list))
        return false;
    if (list->hasItemSizes)
        return XuiElementGetShowState(list->items[last]) != 0;

    float height = 0.0f;
    XuiList_GetItemAreaSize(list, nullptr, &height);
    float size[2];
    Vec4 position;
    XuiList_GetItemPlacement(list, last, size, &position);
    return position.y >= list->firstItemPosition.y && size[1] + position.y <= height;
}

// 0x82A37CE8. Brings the sizes of the items from top on, and of the last page, up to date.
int32_t XuiList_UpdateMeasuredSizes(XuiListData* list, int32_t top, int32_t current)
{
    const int32_t items = ItemsMade(list);
    top = std::max(top, 0);
    XuiListSizeRing& sizes = list->topSizes;
    if (sizes.Capacity() < items + 1)
        XuiRingBuffer_Reallocate(&sizes, items + 1);

    if (sizes.count > 0)
    {
        const int32_t first = sizes[0].itemIndex;
        if (first > top && first - top < sizes.Capacity())
        {
            while (sizes[0].itemIndex != top)
            {
                if (sizes.count == sizes.Capacity())
                    --sizes.count;
                XuiRingBuffer_PushFront(&sizes, OldSize(sizes[0].itemIndex - 1, false));
            }
        }
        else if (first < top && top - first < sizes.count)
        {
            while (sizes[0].itemIndex != top)
                XuiRingBuffer_PopFront(&sizes);
        }
        else if (first != top)
        {
            sizes.count = 0;
            sizes.first = 0;
        }
    }

    for (int32_t i = 0; i < sizes.Capacity() && top + i < list->itemCount; ++i)
    {
        const int32_t item = top + i;
        const bool isCurrent = item == current;
        if (i < sizes.count)
        {
            UpdateCurrent(&sizes[i], isCurrent);
            if (sizes[i].needsMeasure)
                MeasureItem(list, &sizes[i], item, isCurrent);
        }
        else
        {
            XuiListItemSize size;
            MeasureItem(list, &size, item, isCurrent);
            XuiRingBuffer_PushBack(&sizes, size);
        }
    }

    const int32_t lastPage = std::max(list->itemCount - items, 0);
    XuiListSizeRing& lastSizes = list->lastPageSizes;
    if (lastSizes.Capacity() != items)
        XuiRingBuffer_Reallocate(&lastSizes, items);
    if (lastSizes.count != lastSizes.Capacity() || (lastSizes.count > 0 && lastSizes[0].itemIndex != lastPage))
    {
        lastSizes.count = 0;
        lastSizes.first = 0;
        for (int32_t item = lastPage; item < list->itemCount; ++item)
            XuiRingBuffer_PushBack(&lastSizes, OldSize(item, item == current));
    }
    for (int32_t item = lastPage; item < list->itemCount && item - lastPage < lastSizes.count; ++item)
    {
        XuiListItemSize& size = lastSizes[item - lastPage];
        const bool isCurrent = item == current;
        UpdateCurrent(&size, isCurrent);
        if (!size.needsMeasure)
            continue;
        if (sizes.count > 0 && item >= sizes[0].itemIndex && item < sizes[0].itemIndex + sizes.count)
            size = sizes[item - sizes[0].itemIndex];
        else
            MeasureItem(list, &size, item, isCurrent);
    }
    return 0;
}

// 0x82A38860. Places items that each have their own size; with follow set the view moves to the current one.
int32_t XuiList_PlaceItemsWithOwnSizes(XuiListData* list, int32_t follow)
{
    const bool vertical = list->layout == kListVertical;
    if (follow && list->currentItem >= 0 && list->currentItem < list->topItem)
        list->topItem = list->currentItem;
    int32_t result = XuiList_UpdateMeasuredSizes(list, list->topItem, list->currentItem);
    if (result < 0)
        return result;

    float width = 0.0f;
    float height = 0.0f;
    XuiList_GetItemAreaSize(list, &width, &height);
    const float space = vertical ? height - list->firstItemPosition.y - list->marginBottom : width - list->firstItemPosition.x - list->marginRight;
    const float spacing = vertical ? list->spacingDown : list->spacingAcross;
    XuiListSizeRing& sizes = list->topSizes;
    const auto extentOf = [&](int32_t index) { return vertical ? sizes[index].height : sizes[index].width; };

    int32_t count = 0;
    float used = 0.0f;
    bool reachedCurrent = false;
    const auto dropFirst = [&]() {
        used -= extentOf(0);
        if (count > 0)
            used = std::max(used - spacing, 0.0f);
        --count;
        ++list->topItem;
        XuiRingBuffer_PopFront(&sizes);
    };
    for (int32_t item = std::max(list->topItem, 0); item < list->itemCount; ++item)
    {
        const float extent = extentOf(item - list->topItem);
        if (extent + used > space)
        {
            if (reachedCurrent || !follow)
                break;
            if (extent <= space)
            {
                do
                {
                    dropFirst();
                } while (extent + used > space && count > 0);
            }
            else
            {
                list->topItem = item;
                count = 0;
                used = 0.0f;
            }
        }
        else if (count == ItemsMade(list))
        {
            if (reachedCurrent || !follow)
                break;
            dropFirst();
        }
        ++count;
        used += spacing + extent;
        if (!sizes.count || sizes[0].itemIndex != list->topItem)
        {
            result = XuiList_UpdateMeasuredSizes(list, list->topItem, list->currentItem);
            if (result < 0)
                return result;
        }
        if (item == list->currentItem)
            reachedCurrent = true;
    }
    if (!count && list->itemCount > 0)
        count = 1;

    Vec4 position = list->firstItemPosition;
    for (int32_t i = 0; i < ItemsMade(list); ++i)
    {
        void* const item = list->items[i];
        if (i < count)
        {
            XuiElement_SetPositionFromHandle(item, &position);
            Along(position, vertical) += extentOf(i) + spacing;
            XuiElementSetBounds(item, sizes[i].width, sizes[i].height);
        }
        XuiElementSetShow(item, i < count);
    }
    list->currentControlIndex = list->currentItem >= list->topItem && list->currentItem < list->topItem + count ? list->currentItem - list->topItem : -1;
    return result;
}

// 0x82A3CE50. Places every item.
int32_t XuiList_PlaceItemsBySkinSize(XuiListData* list)
{
    for (int32_t i = 0; i < ItemsMade(list); ++i)
    {
        const int32_t result = XuiList_PlaceItemInView(list, i, list->items[i]);
        if (result < 0)
            return result;
    }
    return 0;
}

// Inlined at each use.
void XuiList_PlaceItems(XuiListData* list)
{
    if (list->hasItemSizes)
        XuiList_PlaceItemsWithOwnSizes(list, 0);
    else if (list->currentIsHigher || list->currentIsWider)
        XuiList_PlaceItemsBySkinSize(list);
}

// 0x82A3EB50. The last item the view can start at.
int32_t XuiList_GetLastTopItem(XuiListData* list)
{
    int32_t top = list->itemCount - ItemsMade(list);
    float width = 0.0f;
    float height = 0.0f;
    if (list->hasItemSizes)
    {
        top = XuiList_GetLastTopItemFromSizes(list);
    }
    else if (list->layout == kListVertical && list->currentIsHigher)
    {
        XuiList_GetItemAreaSize(list, &width, &height);
        const float others = (height - list->firstItemPosition.y - list->currentHeight) / (list->spacingDown + list->skinItemHeight);
        top = list->itemCount - (static_cast<int32_t>(std::floor(others)) + 1);
    }
    else if (list->layout == kListHorizontal && list->currentIsWider)
    {
        XuiList_GetItemAreaSize(list, &width, &height);
        const float others = (width - list->firstItemPosition.x - list->currentWidth) / (list->spacingAcross + list->skinItemWidth);
        top = list->itemCount - (static_cast<int32_t>(std::floor(others)) + 1);
    }
    const int32_t line = XuiList_LineLength(list);
    if (line && top % line)
        top += line - top % line;
    return std::max(top, 0);
}

// Inlined in 0x82A3FBB8 and 0x82A404E0: how many items there's room for, and the current item's size there.
int32_t XuiList_FitItems(XuiListData* list, float width, float height, int32_t* count)
{
    const bool margins = (list->flags & kListKeepsMargins) != 0;
    const float down = height - list->firstItemPosition.y - (margins ? list->marginBottom : 0.0f);
    const float across = width - list->firstItemPosition.x - (margins ? list->marginRight : 0.0f);
    switch (list->layout)
    {
    case kListVertical:
        *count = CountThatFit(down, list->skinItemHeight, list->spacingDown);
        list->itemsPerColumn = *count;
        list->itemsPerRow = 1;
        list->currentHeight = list->skinCurrentHeight;
        list->currentWidth = RoundedScale(list->itemWidth, list->skinItemWidth, list->skinCurrentWidth);
        break;
    case kListHorizontal:
        *count = CountThatFit(across, list->skinItemWidth, list->spacingAcross);
        list->itemsPerRow = *count;
        list->itemsPerColumn = 1;
        list->currentHeight = RoundedScale(list->itemHeight, list->skinItemHeight, list->skinCurrentHeight);
        list->currentWidth = list->skinCurrentWidth;
        break;
    case kListVerticalGrid:
    case kListHorizontalGrid:
        list->itemsPerColumn = CountThatFit(down, list->skinItemHeight, list->spacingDown);
        list->itemsPerRow = CountThatFit(across, list->skinItemWidth, list->spacingAcross);
        *count = list->itemsPerColumn * list->itemsPerRow;
        break;
    default:
        return kXuiErrorUnexpected;
    }
    list->itemsPerColumn = std::max(list->itemsPerColumn, 1);
    list->itemsPerRow = std::max(list->itemsPerRow, 1);
    if (*count < 1)
    {
        *count = 1;
        if (list->layout == kListVerticalGrid)
            *count = list->itemsPerRow;
        else if (list->layout == kListHorizontalGrid)
            *count = list->itemsPerColumn;
    }
    return 0;
}

// Inlined in 0x82A404E0: the item sizes to start with, from the skin's item and the visual's own size.
void XuiList_SetItemSizes(XuiListData* list, float skinWidth, float skinHeight)
{
    list->skinItemWidth = std::max(list->skinItemWidth, kSmallestItem);
    list->skinItemHeight = std::max(list->skinItemHeight, kSmallestItem);
    list->skinCurrentHeight = std::max(list->skinCurrentHeight, list->skinItemHeight);
    list->skinCurrentWidth = std::max(list->skinCurrentWidth, list->skinItemWidth);
    if (list->itemGroup)
    {
        list->marginBottom = 0.0f;
        list->marginRight = 0.0f;
    }
    else
    {
        list->marginRight = skinWidth - (list->firstItemPosition.x + list->skinItemWidth);
        list->marginBottom = skinHeight - (list->firstItemPosition.y + list->skinItemHeight);
    }
    const bool grows = list->layout <= kListHorizontal;
    list->currentIsHigher = grows && std::fabs(list->skinCurrentHeight - list->skinItemHeight) >= kSmallestDifference;
    list->currentIsWider = grows && std::fabs(list->skinCurrentWidth - list->skinItemWidth) >= kSmallestDifference;
    if (!list->currentIsHigher)
        list->skinCurrentHeight = list->skinItemHeight;
    if (!list->currentIsWider)
        list->skinCurrentWidth = list->skinItemWidth;
}

// 0x82A2E3A8. Starts scrolling to the item for a held key; the timer speeds it up.
void XuiList_StartSmoothScroll(XuiListData* list, int32_t state, int32_t target)
{
    list->scrollState = state;
    list->scrollSpeed = list->scrollBaseSpeed;
    list->scrollTarget = target;
    list->scrollTime = platform::TickCount();
    XuiSetTimer(list->object, kSmoothScrollTimer, kSmoothScrollRepeat);
}

// 0x82A399B0. Moves the items a frame further while the list scrolls smoothly.
void XuiList_StepSmoothScroll(XuiListData* list)
{
    if (!list->scrollState)
    {
        list->scrollSpeed = 0.0f;
        return;
    }
    const uint32_t now = platform::TickCount();
    const uint32_t elapsed = std::min(now - list->scrollTime, kLongestStep);
    list->scrollTime = now;
    list->elapsedTime = static_cast<float>(elapsed) * kSecondsPerMillisecond;
    if (list->items.empty())
        return;

    const bool vertical = list->layout == kListVertical || list->layout == kListVerticalGrid;
    if (!vertical && list->layout != kListHorizontal && list->layout != kListHorizontalGrid)
        return;
    const bool forward = list->scrollState == 3 || list->scrollState == 1;
    const float move = forward ? ScrollForward(list, vertical) : ScrollBackward(list, vertical);
    for (void* const item : list->items)
    {
        Vec4 position{};
        XuiElementGetPosition(item, &position);
        Along(position, vertical) += move;
        XuiElement_SetPositionFromHandle(item, &position);
    }
}

// 0x82A39B30. Lets a navigation past the edge of the view scroll smoothly; whether it did.
bool XuiList_TrySmoothScroll(XuiListData* list, const XuiNavigateData* navigate)
{
    if (!list->scrollsSmoothly || list->layout == kListVerticalFixed || list->layout == kListHorizontalFixed
        || list->layout > kListHorizontalGrid)
        return false;
    const bool vertical = list->layout == kListVertical || list->layout == kListVerticalGrid;
    const int32_t line = vertical ? list->itemsPerRow : list->itemsPerColumn;
    if (navigate->direction == (vertical ? kXuiNavigateDown : kXuiNavigateRight))
    {
        const int32_t topLine = list->topItem / line;
        const int32_t currentLine = list->currentItem / line;
        const int32_t lastLine = (list->itemCount - 1) / line;
        if (currentLine >= lastLine || currentLine + 1 < XuiList_CountItemsInView(list) / line + topLine)
            return false;
        if (list->scrollState != 3)
            XuiList_StartSmoothScroll(list, 3, list->currentItem % line + line * lastLine);
        return true;
    }
    if (navigate->direction == (vertical ? kXuiNavigateUp : kXuiNavigateLeft))
    {
        if (list->currentItem <= 0 || list->currentItem / line != list->topItem / line)
            return false;
        if (list->scrollState != 4)
            XuiList_StartSmoothScroll(list, 4, list->currentItem % line);
        return true;
    }
    return false;
}
