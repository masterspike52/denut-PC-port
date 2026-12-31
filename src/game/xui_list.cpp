#include "game/xui_list.h"

#include <cstring>

#include "assets/d3d_texture.h"
#include "core/array.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/app.h"
#include "libraries/xui.h"

namespace
{
constexpr uint32_t kMessageRender = 0;
constexpr uint32_t kMessageDestroy = 10;
constexpr uint32_t kMessageIsFocusTarget = 11;
constexpr uint32_t kMessageSetFocus = 12;
constexpr uint32_t kMessageKillFocus = 13;
constexpr uint32_t kMessageNotify = 14;
constexpr uint32_t kMessageInit = 19;
constexpr uint32_t kMessageKey = 36;
constexpr uint32_t kSetCurrentItem = 2008;
constexpr uint32_t kTopItem = 2010;
constexpr uint32_t kSetTopItem = 2011;
constexpr uint32_t kItemCount = 2012;
constexpr uint32_t kInsertItems = 2013;
constexpr uint32_t kDeleteItems = 2014;
constexpr uint32_t kItemText = 2015;
constexpr uint32_t kItemImage = 2017;
constexpr uint32_t kItemCheck = 2019;
constexpr uint32_t kItemEnabled = 2024;
constexpr uint32_t kSetItemEnabled = 2025;
constexpr uint32_t kMessageUpdate = 0x08000001;
constexpr uint32_t kMessageKeyDown = 0x08000002;
constexpr uint32_t kMessageKeyUp = 0x08000003;
constexpr uint32_t kMessageWorld = 0x08000004;

constexpr int32_t kNotifySelectionChanged = 4;
constexpr int32_t kNotifyCheckChanged = 6;

constexpr int32_t kCountAll = 0;
constexpr int32_t kCountChecked = 2;

constexpr uint32_t kSwallowedKeyFirst = 0x5806;
constexpr uint32_t kSwallowedKeyLast = 0x5807;

constexpr int32_t kNoItem = -1;
constexpr int32_t kColumns = 10;
constexpr uint16_t kItemCapacity = 10;
constexpr uint32_t kReleaseResources = 5;
constexpr uint32_t kReleaseImage = 1;
constexpr int32_t kImageAsset = 0;
constexpr int32_t kImageCallback = 1;
constexpr size_t kImageNameSize = 32;

// Inlined at each use: the list's element above any XuiGroups, nullptr past the top.
void* OwnerElement(void* object)
{
    void* parent = nullptr;
    XuiElementGetParent(object, &parent);
    while (XuiGetObjectClass(parent) == XuiFindClass(u"XuiGroup"))
    {
        XuiElementGetParent(parent, &parent);
        if (!parent)
            return nullptr;
    }
    return parent;
}

// Inlined at each use: releases and frees each column's image.
void FreeImages(GameListItem* item)
{
    for (ListItemColumn& column : item->columns)
    {
        if (column.image)
        {
            ListItemImage_Release(column.image);
            Mem_Free(column.image);
            column.image = nullptr;
        }
    }
}

int32_t ItemCount(const XuiClassList* list)
{
    return static_cast<int32_t>(Array_Count(list->listItems));
}
} // namespace

void* XuiClassList::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void XuiClassList::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x823B1D68. The Xbox's items are 3024 bytes; the port's are its own size.
XuiClassList::XuiClassList()
{
    object = nullptr;
    isInserting = 0;
    isMovingCurrent = 0;
    passesTriggers = 1;
    blocksInput = 0;
    listItems = Array_Create(sizeof(GameListItem), kItemCapacity);
}

// 0x823B1E20
// 0x823B1DD0 is the deleting form: this, then operator delete's Mem_Free.
XuiClassList::~XuiClassList()
{
    Mem_Free(listItems);
    listItems = nullptr;
}

GameListItem* XuiClassList::Item(int32_t index) const
{
    return reinterpret_cast<GameListItem*>(listItems->begin + listItems->elementSize * index);
}

// The vtable holds UIScene's ObjectProc, which hands the message to HandleMessage.
int32_t XuiClassList::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823B17E8. Answers XUI's questions about the items from listItems and hands the rest to the slots.
int32_t XuiClassList::HandleMessage(XuiMessage* message)
{
    const uint32_t id = message->id;
    switch (id)
    {
    case kMessageInit:
    {
        OnInit();
        const int32_t count = GetItemCount();
        if (count > 0)
        {
            XuiClassList_InsertItemsAtTop(this, count);
            XuiList_SetCurrentItem(object, 0);
        }
        return 0;
    }
    case kMessageDestroy:
    {
        OnDestroy();
        const int32_t count = ItemCount(this);
        if (count > 0)
            XuiList_DeleteItems(object, 0, count);
        return 0;
    }
    case kItemText:
    {
        auto* const data = static_cast<XuiListTextData*>(message->payload);
        ListItemColumn& column = Item(data->itemIndex)->columns[data->column];
        data->text = column.text;
        if (column.hasColour)
        {
            data->runs = &column.colourStart;
            data->runCount = 1;
        }
        message->isHandled = 1;
        return 0;
    }
    case kItemImage:
        return GetItemImage(static_cast<XuiListImageData*>(message->payload), &message->isHandled);
    case kInsertItems:
        return XuiClassList_InsertItems(this, static_cast<const int32_t*>(message->payload));
    case kDeleteItems:
        return XuiClassList_DeleteItems(this, static_cast<const int32_t*>(message->payload));
    case kItemCount:
    {
        // The kind, then the count.
        auto* const data = static_cast<int32_t*>(message->payload);
        if (data[0] == kCountAll)
        {
            data[1] = ItemCount(this);
            message->isHandled = 1;
            return 0;
        }
        if (data[0] == kCountChecked)
        {
            int32_t checked = 0;
            for (int32_t i = 0; i < ItemCount(this); ++i)
            {
                if (Item(i)->isChecked)
                    ++checked;
            }
            data[1] = checked;
            message->isHandled = 1;
            return 0;
        }
        return 0;
    }
    case kItemEnabled:
    case kItemCheck:
    {
        // The item, then its state.
        auto* const data = static_cast<int32_t*>(message->payload);
        const GameListItem* const item = Item(data[0]);
        data[1] = id == kItemEnabled ? item->isEnabled : item->isChecked;
        message->isHandled = 1;
        return 0;
    }
    default:
        break;
    }

    if (id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyCheckChanged)
        {
            // The item, then its check.
            const auto* const data = static_cast<const int32_t*>(notify->payload);
            Item(data[0])->isChecked = data[1];
            OnItemCheckChanged(data[0]);
            message->isHandled = 1;
            return 0;
        }
        if (notify->kind == kNotifySelectionChanged)
        {
            if (notify->source == object)
                return XuiClassList_OnSelectionChanged(this, static_cast<const int32_t*>(notify->payload), &message->isHandled);
            message->isHandled = 1;
            return 0;
        }
    }

    switch (id)
    {
    case kSetCurrentItem:
        return XuiClassList_OnSetCurrentItem(this, static_cast<const int32_t*>(message->payload),
                                                 &message->isHandled);
    case kSetTopItem:
        OnSetTopItem(*static_cast<const int32_t*>(message->payload));
        if (blocksInput)
            message->isHandled = 1;
        return 0;
    case kMessageIsFocusTarget:
        *static_cast<int32_t*>(message->payload) = IsFocusTarget();
        message->isHandled = 1;
        return 0;
    case kMessageSetFocus:
        OnSetFocus(*static_cast<void* const*>(message->payload));
        return 0;
    case kMessageKillFocus:
    {
        void* const newFocus = *static_cast<void* const*>(message->payload);
        OnKillFocus(newFocus);
        UIScene* const scene = UIScene_FromObject(OwnerElement(object));
        message->isHandled = scene->OnKillFocus(newFocus);
        return 0;
    }
    case kMessageRender:
        OnRender();
        return 0;
    case kMessageKey:
    {
        if (passesTriggers)
            return 0;
        const uint32_t key = *static_cast<const uint32_t*>(message->payload);
        if (key < kSwallowedKeyFirst || key > kSwallowedKeyLast)
            return 0;
        message->isHandled = 1;
        return 0;
    }
    case kMessageUpdate:
        return XuiClassList_UpdateItemImages(this, message);
    case kMessageKeyUp:
    case kMessageKeyDown:
    {
        if (message->isWorldStopped || message->isKeyConsumed)
            return 0;
        // The keystroke's key, then its user at byte 12.
        const auto* const keystroke = reinterpret_cast<const XuiKeystrokeMessage*>(message);
        uint32_t key = 0;
        std::memcpy(&key, keystroke->keyData, sizeof(key));
        const uint8_t user = keystroke->keyData[12];
        message->isKeyConsumed = id == kMessageKeyUp ? OnKeyUp(key, user) : OnKeyDown(key, user);
        return 0;
    }
    case kMessageWorld:
        OnWorldMessage(reinterpret_cast<XuiWorldMessage*>(message)->worldMessage);
        return 0;
    default:
        return 0;
    }
}

// 0x824E3AD0
void XuiClassList::OnInit() {}

// 0x824E3AD0
void XuiClassList::OnDestroy() {}

// 0x824E3AD0
void XuiClassList::OnUpdate() {}

// 0x824E3AD0
void XuiClassList::OnWorldMessage(void*) {}

// 0x824E3AD0
void XuiClassList::vf6() {}

// 0x824E3AD0
void XuiClassList::vf7() {}

// 0x823B2340. Hands XUI the column image's name, or nullptr without one.
int32_t XuiClassList::GetItemImage(XuiListImageData* data, int32_t* handled)
{
    const ListItemImage* const image = Item(data->itemIndex)->columns[data->column].image;
    data->path = image ? image->textureName : nullptr;
    *handled = 1;
    return 0;
}

// 0x826B9BC8
int32_t XuiClassList::FillItem(int32_t, GameListItem*)
{
    return 0;
}

// 0x824E3AD0
void XuiClassList::OnDeleteItem(int32_t, GameListItem*) {}

// 0x826B9BC8
int32_t XuiClassList::GetItemCount()
{
    return 0;
}

// 0x824E3AD0
void XuiClassList::OnItemCheckChanged(int32_t) {}

// 0x824E3AD0
void XuiClassList::OnSelectionChanged(GameListItem*, int32_t, GameListItem*, int32_t) {}

// 0x824E3AD0
void XuiClassList::OnSetCurrentItem(int32_t) {}

// 0x824E3AD0
void XuiClassList::OnRender() {}

// 0x824E3AD0
void XuiClassList::OnSetTopItem(int32_t) {}

// 0x826B9BC8
int32_t XuiClassList::OnKeyUp(uint32_t, uint8_t)
{
    return 0;
}

// 0x826B9BC8
int32_t XuiClassList::OnKeyDown(uint32_t, uint8_t)
{
    return 0;
}

// 0x823B1E68. Whether it's shown with any items.
int32_t XuiClassList::IsFocusTarget()
{
    if (!XuiElementIsShown(object))
        return 0;
    return ItemCount(this) > 0 ? 1 : 0;
}

// 0x824E3AD0
void XuiClassList::OnSetFocus(void*) {}

// 0x824E3AD0
void XuiClassList::OnKillFocus(void*) {}

// 0x821EED78. The new current item, then the old; the list hears of the items and their indices.
int32_t XuiClassList_OnSelectionChanged(XuiClassList* list, const int32_t* data, int32_t* handled)
{
    if (list->isInserting || list->blocksInput || data[0] == kNoItem || data[1] == kNoItem || ItemCount(list) <= 0)
    {
        *handled = 1;
        return 0;
    }
    list->OnSelectionChanged(list->Item(data[0]), data[0], list->Item(data[1]), data[1]);
    return 0;
}

// 0x823B1EC8. While the list and its scene are shown, fills and loads the shown items and frees the hidden ones'
// images. The Xbox indexes the items by GetItemCount's count unchecked.
int32_t XuiClassList_UpdateItemImages(XuiClassList* list, XuiMessage* message)
{
    UIScene* const scene = UIScene_FromObject(OwnerElement(list->object));
    if (XuiElementIsShown(list->object) && XuiElementIsShown(scene->object))
    {
        const int32_t count = list->GetItemCount();
        for (int32_t i = 0; i < count; ++i)
        {
            GameListItem* const item = list->Item(i);
            if (XuiList_GetItemControl(list->object, i))
            {
                if (!item->isFilled)
                    item->isFilled = list->FillItem(i, item);
                ListItem_LoadImages(item);
            }
            else
            {
                FreeImages(item);
            }
        }
    }
    // isWorldStopped is set while the active world isn't in state 1, see App_Update.
    if (!message->isWorldStopped)
        list->OnUpdate();
    return 0;
}

// 0x823B2390. The index, then the count; each new item is enabled and blank.
int32_t XuiClassList_InsertItems(XuiClassList* list, const int32_t* data)
{
    int32_t index = data[0];
    for (int32_t i = 0; i < data[1]; ++i, ++index)
    {
        GameListItem item{};
        item.list = list;
        item.index = index;
        item.isEnabled = 1;
        std::memcpy(Array_InsertAt(&list->listItems, static_cast<uint32_t>(index)), &item, sizeof(item));
    }
    XuiList_SetCurrentItem(list->object, ItemCount(list) > 0 ? 0 : kNoItem);
    return 0;
}

// 0x823B2450. The index, then the count: calls OnDeleteItem for each, clears it and frees its images. The Xbox then
// frees the cleared image slots again, which does nothing.
int32_t XuiClassList_DeleteItems(XuiClassList* list, const int32_t* data)
{
    XuiFreeResources(list->object, kReleaseResources);
    const int32_t end = data[0] + data[1];
    for (int32_t index = data[0]; index < end; ++index)
    {
        // Each removal moves the next item to data[0].
        GameListItem* const item = list->Item(data[0]);
        list->OnDeleteItem(index, item);
        item->list = nullptr;
        item->index = kNoItem;
        item->isChecked = 0;
        item->isEnabled = 0;
        item->userData = nullptr;
        item->isFilled = 0;
        FreeImages(item);
        Array_RemoveElement(list->listItems, item);
    }
    if (ItemCount(list) == 0)
        XuiList_SetCurrentItem(list->object, kNoItem);
    return 0;
}

// 0x823B2580. Blocks the change while blocksInput is set, the list's disabled or its scene isn't set up; otherwise
// calls OnSetCurrentItem. Past the top of the parents it leaves the message untaken.
int32_t XuiClassList_OnSetCurrentItem(XuiClassList* list, const int32_t* data, int32_t* handled)
{
    void* const owner = OwnerElement(list->object);
    if (!owner)
    {
        *handled = 0;
        return 0;
    }
    const UIScene* const scene = UIScene_FromObject(owner);
    if (list->blocksInput || !XuiControlIsEnabled(list->object) || !scene->isReady)
    {
        *handled = 1;
        return 0;
    }
    if (!list->isInserting && data[0] != kNoItem)
        list->OnSetCurrentItem(data[0]);
    return 0;
}

// 0x823B2038
GameListItem* XuiClassList_GetShownCurrentItem(XuiClassList* list)
{
    void* control = nullptr;
    const int32_t index = XuiList_GetCurrentItemAndControl(list->object, &control);
    if (index == kNoItem || !XuiHandleIsValid(control) || !XuiElementGetShowState(control))
        return nullptr;
    return list->Item(index);
}

// 0x823B2178. The new current item, then the old: from the new one on, away from the old, makes the first enabled
// item current and scrolls it into view. Without one it scrolls a line that way and keeps the old one if enabled.
// The Xbox spins forever when the two are the same and that item's disabled; the port looks at it once.
int32_t XuiClassList_MoveToEnabledItem(XuiClassList* list, const int32_t* data)
{
    if (!data || list->isMovingCurrent)
        return 1;
    int32_t found = 0;
    list->isMovingCurrent = 1;
    int32_t step = data[0] - data[1];
    if (step != 0)
        step = step > 0 ? 1 : -1;

    for (int32_t index = data[0]; index >= 0 && index < list->GetItemCount(); index += step)
    {
        GameListItem* const item = list->Item(index);
        if (!item->isFilled)
            item->isFilled = list->FillItem(index, item);
        if (XuiList_IsItemEnabled(list->object, index))
        {
            found = 1;
            if (!XuiList_IsItemInView(list->object, index))
            {
                const int32_t top = XuiList_GetTopItem(list->object);
                const int32_t shown = static_cast<int32_t>(XuiList_GetInViewCount(list->object));
                const int32_t offset = step <= 0 ? index - top : index - (shown + top - 1);
                XuiList_SetTopItem(list->object, offset + top);
            }
            XuiList_SetCurrentItem(list->object, index);
            list->isMovingCurrent = 0;
            return found;
        }
        if (step == 0)
            break;
    }

    const int32_t top = XuiList_GetTopItem(list->object);
    int32_t last = static_cast<int32_t>(XuiList_GetItemCount(list->object)) -
                   static_cast<int32_t>(XuiList_GetInViewCount(list->object));
    int32_t scroll = 0;
    if (step <= 0)
    {
        scroll = top > 0 ? top - 1 : 0;
    }
    else
    {
        if (top < last - 1)
            last = top + 1;
        scroll = last;
    }
    XuiList_SetTopItem(list->object, scroll);
    if (XuiList_IsItemEnabled(list->object, data[1]))
        XuiList_SetCurrentItem(list->object, data[1]);
    list->isMovingCurrent = 0;
    return found;
}

// 0x823B1538
void XuiMessage_InitSetCurrentItem(XuiMessage* message, int32_t* data, int32_t index)
{
    XuiMessage_Init(message, kSetCurrentItem);
    XuiObject_XuiMessageSetData(message, data, sizeof(*data));
    *data = index;
}

// 0x823B1588
void XuiMessage_InitGetTopItem(XuiMessage* message, int32_t* data)
{
    XuiMessage_Init(message, kTopItem);
    XuiObject_XuiMessageSetData(message, data, sizeof(*data));
}

// 0x823B15C0
void XuiMessage_InitSetItemEnabled(XuiMessage* message, int32_t* data, int32_t index, int32_t enabled)
{
    XuiMessage_Init(message, kSetItemEnabled);
    XuiObject_XuiMessageSetData(message, data, 2 * sizeof(*data));
    data[0] = index;
    data[1] = enabled;
}

// 0x823B17A0
int32_t XuiList_SetItemEnabled(void* list, int32_t index, int32_t enabled)
{
    XuiMessage message{};
    int32_t data[4] = {};
    XuiMessage_InitSetItemEnabled(&message, data, index, enabled);
    return XuiSendMessage(list, &message);
}

// 0x825CD220. Gives the same count as HandleMessage does.
int32_t XuiClassList_HandleMessageAndCount(XuiClassList* list, XuiMessage* message)
{
    if (message->id == kItemCount)
    {
        auto* const data = static_cast<int32_t*>(message->payload);
        if (data[0] == kCountAll)
        {
            data[1] = ItemCount(list);
            message->isHandled = 1;
            return 0;
        }
    }
    return list->XuiClassList::HandleMessage(message);
}

// 0x823B2730
void ListItem_SetEnabled(GameListItem* item, int32_t enabled)
{
    item->isEnabled = enabled;
    void* const list = item->list->object;
    if (XuiList_IsItemInView(list, item->index))
        XuiSend_XM_CONTROL_SET_ENABLE(XuiList_GetItemControl(list, item->index), enabled);
}

// 0x823B1600
int32_t XuiList_GetCurrentItemAndControl(void* list, void** control)
{
    XuiMessage message{};
    XuiCurrentItemData data{};
    XuiMessage_InitGetCurrentItem(&message, &data);
    XuiSendMessage(list, &message);
    if (control)
        *control = data.control;
    return data.index;
}

// 0x82570D48
int32_t XuiList_GetTopItem(void* list)
{
    XuiMessage message{};
    int32_t data = 0;
    XuiMessage_InitGetTopItem(&message, &data);
    return XuiSendMessage(list, &message) < 0 ? kNoItem : data;
}

// 0x82570CA0
int32_t XuiList_SetCurrentItem(void* list, int32_t index)
{
    XuiMessage message{};
    int32_t data = 0;
    XuiMessage_InitSetCurrentItem(&message, &data, index);
    return XuiSendMessage(list, &message);
}

// 0x82570DF8
int32_t XuiList_SetCurrentItemInView(void* list, int32_t index)
{
    const int32_t result = XuiList_SetCurrentItem(list, index);
    if (result < 0 || XuiList_IsItemVisible(list, index))
        return result;
    return XuiList_SetTopItem(list, index);
}

// 0x823B1758
int32_t XuiList_DeleteItems(void* list, int32_t index, int32_t count)
{
    XuiMessage message{};
    uint32_t data[4] = {};
    XuiMessage_InitDeleteItems(&message, data, index, count);
    return XuiSendMessage(list, &message);
}

// 0x823B1660
uint32_t XuiList_GetItemCount(void* list)
{
    XuiMessage message{};
    int32_t data[2] = {};
    XuiMessage_InitCountItems(&message, data, 0);
    if (XuiSendMessage(list, &message) < 0)
        return 0;
    return data[1] < 0 ? 0 : static_cast<uint32_t>(data[1]);
}

// 0x823B2130
int32_t XuiClassList_InsertItemsAtTop(XuiClassList* list, int32_t count)
{
    list->isInserting = 1;
    const int32_t result = XuiList_InsertItems(list->object, 0, count);
    list->isInserting = 0;
    return result;
}

// 0x823B20A8
void XuiClassList_ResetItems(XuiClassList* list)
{
    const int32_t count = ItemCount(list);
    for (int32_t i = 0; i < count; ++i)
    {
        GameListItem* const item = list->Item(i);
        item->index = i;
        item->isChecked = 0;
        item->isEnabled = 1;
        item->userData = nullptr;
        item->isFilled = 0;
        std::memset(item->columns, 0, sizeof(item->columns));
    }
}

// 0x823B2798
void ListItem_SetText(GameListItem* item, int32_t column, const char16_t* text)
{
    ListItemColumn& target = item->columns[column];
    WString_CopyS(target.text, 128, text);
    target.colourStart = 0;
    target.textLength = static_cast<uint32_t>(WString_Length(text));
}

// 0x823B27F0. Nothing without an asset.
void ListItem_SetImageAsset(GameListItem* item, int32_t column, const uint32_t* asset)
{
    if (!asset)
        return;
    auto* const image = static_cast<ListItemImage*>(Mem_AllocZeroed(sizeof(ListItemImage)));
    image->assetId = *asset;
    ListItemColumn& target = item->columns[column];
    target.image = image;
    target.imageKind = kImageAsset;
    image->kind = kImageAsset;
    target.imageAssetId = *asset;
}

// 0x823B2848. Nothing without a callback.
void ListItem_SetImageCallback(GameListItem* item, int32_t column, D3DTexture* (*load)(void* context),
                               void* context, void (*release)(void* context))
{
    if (!load)
        return;
    auto* const image = static_cast<ListItemImage*>(Mem_AllocZeroed(sizeof(ListItemImage)));
    ListItemColumn& target = item->columns[column];
    target.image = image;
    target.imageKind = kImageCallback;
    target.loadImage = load;
    target.imageContext = context;
    target.releaseImage = release;
    image->load = load;
    image->context = context;
    image->release = release;
    image->kind = kImageCallback;
}

// 0x823B28B0. An asset's image is named "dbtexture://" with the asset's address in hex.
void ListItem_LoadImages(GameListItem* item)
{
    for (int32_t i = 0; i < kColumns; ++i)
    {
        ListItemColumn& column = item->columns[i];
        if (!column.image)
        {
            if (column.imageKind == kImageAsset)
            {
                if (column.imageAssetId)
                    ListItem_SetImageAsset(item, i, &column.imageAssetId);
            }
            else if (column.imageKind == kImageCallback)
            {
                ListItem_SetImageCallback(item, i, column.loadImage, column.imageContext, column.releaseImage);
            }
        }

        ListItemImage* const image = column.image;
        if (!image)
            continue;
        if (image->kind == kImageCallback)
        {
            ListItemImage_LoadFromCallback(image);
        }
        else if (image->kind == kImageAsset)
        {
            if (!image->asset && !image->isLoaded)
            {
                image->isLoaded = 1;
                if (void* const data = Asset_Get(&image->assetId, 0))
                {
                    image->asset = data;
                    ++image->loadCount;
                    WString_Printf(image->textureName, kImageNameSize, u"%s%X#", u"dbtexture://", Caff_Address(data));
                }
            }
            if (image->releaseCountdown > 0)
                image->releaseCountdown = 0;
        }
    }
}

// 0x823B29D8. Frees the column's image and forgets its asset; the list's resources go first.
void ListItem_ClearImage(void* list, GameListItem* item, int32_t column)
{
    ListItemColumn& target = item->columns[column];
    if (target.image)
    {
        XuiFreeResources(list, kReleaseImage);
        ListItemImage_Release(target.image);
        Mem_Free(target.image);
        target.image = nullptr;
    }
    target.imageAssetId = 0;
}

// 0x823B2A28. Asks the callback for its texture once, naming it "d3dtexture://" with its address in hex.
void ListItemImage_LoadFromCallback(ListItemImage* image)
{
    if (!image->texture && !image->isLoaded)
    {
        image->isLoaded = 1;
        ++image->loadCount;
        image->texture = image->load(image->context);
        if (image->texture)
            WString_Printf(image->textureName, kImageNameSize, u"%s%X#", u"d3dtexture://", Caff_Address(image->texture));
        else
            image->textureName[0] = 0;
    }
    if (image->releaseCountdown > 0)
        image->releaseCountdown = 0;
}

// 0x823B2AD8. A callback's texture goes back to it but stays in texture. The Xbox counts releaseCountdown down, or
// sets it to 30, before clearing it.
void ListItemImage_Release(ListItemImage* image)
{
    if (image->kind == kImageAsset)
    {
        if (!image->asset)
            return;
        Asset_Release(image->asset);
        image->asset = nullptr;
    }
    else if (image->kind == kImageCallback && image->texture)
    {
        image->release(image->context);
    }
    else
    {
        return;
    }
    image->releaseCountdown = 0;
    image->isLoaded = 0;
    image->textureName[0] = 0;
    image->loadCount = 0;
}

// 0x8256F908
void ListItem_ShowTickIcon(void* const* control, bool show)
{
    void* visual = nullptr;
    XuiControlGetVisual(*control, &visual);
    void* icon = nullptr;
    XuiElementGetChildById(visual, u"tickIcon", &icon);
    XuiElementSetShow(icon, show);
}

// 0x8256F968
void ListItem_ShowDlcIcon(void* const* control, bool show)
{
    void* visual = nullptr;
    XuiControlGetVisual(*control, &visual);
    void* icon = nullptr;
    XuiElementGetChildById(visual, u"dlcIcon", &icon);
    XuiElementSetShow(icon, show);
}

// 0x8256F9C8. Both shapes fade from the RGBA colour to it at half brightness, at the alpha's share of their opacity.
void ListItem_SetBackgroundColour(void* const* control, uint32_t colour, float alpha)
{
    constexpr int32_t kLinear = 2;
    const float scale[2] = {0.2f, 1.0f};
    const float offset[2] = {0.0f, 0.0f};
    const uint32_t bright = colour >> 8;
    const uint32_t dim = (colour >> 9) & 0x7F7F7F;
    void* visual = nullptr;
    XuiControlGetVisual(*control, &visual);
    void* shape = nullptr;
    XuiElementGetChildById(visual, u"new_bg", &shape);
    uint32_t a = static_cast<uint32_t>(static_cast<int64_t>(alpha * 128.0f)) << 24;
    XuiGradientStop stops[2] = {{bright | a, 0.0f}, {dim | a, 1.0f}};
    XuiFigure_SetFill(shape, kLinear, 0, stops, 2, 0.0f, scale, offset);
    XuiElementGetChildById(visual, u"new_bg_hl", &shape);
    stops[0].colour = bright | static_cast<uint32_t>(static_cast<int64_t>(alpha * 255.0f)) << 24;
    stops[1].colour = dim | static_cast<uint32_t>(static_cast<int64_t>(alpha * 196.0f)) << 24;
    XuiFigure_SetFill(shape, kLinear, 0, stops, 2, 0.0f, scale, offset);
}

void* g_xuiClassListClass;     // 0x82E0BC34
void* g_xuiClassListBaseClass; // 0x82E0BC30

// 0x8256A110
XuiClassList* XuiClassList_c_FromHandle(void* object)
{
    if (!g_xuiClassListClass)
    {
        g_xuiClassListClass = XuiFindClass(u"XuiClassList_c");
        g_xuiClassListBaseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiClassList*>(instance);
}
