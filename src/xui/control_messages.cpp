#include "game/ui.h"
#include "xui/controls.h"

// The messages the controls answer: making them, and sending them for one value.

namespace
{
// Points the message at its data, which starts out zeroed.
template <typename Data>
void InitMessage(XuiMessage* message, uint32_t id, Data* data)
{
    *data = {};
    XuiMessage_Init(message, id);
    XuiObject_XuiMessageSetData(message, data, sizeof(Data));
}

void InitPair(XuiMessage* message, uint32_t id, int32_t* data, int32_t first, int32_t second)
{
    data[0] = 0;
    data[1] = 0;
    XuiMessage_Init(message, id);
    XuiObject_XuiMessageSetData(message, data, 2 * sizeof(int32_t));
    data[0] = first;
    data[1] = second;
}

// Sends a message whose data is the one number, and gives the number back.
int32_t AskNumber(void* control, uint32_t id)
{
    XuiMessage message{};
    int32_t data = 0;
    InitMessage(&message, id, &data);
    XuiSendMessage(control, &message);
    return data;
}

int32_t SendNumber(void* control, uint32_t id, int32_t value)
{
    XuiMessage message{};
    int32_t data = 0;
    InitMessage(&message, id, &data);
    data = value;
    return XuiSendMessage(control, &message);
}

// The second number of a message about an item.
int32_t AskPair(void* list, uint32_t id, int32_t first)
{
    XuiMessage message{};
    int32_t data[2];
    InitPair(&message, id, data, first, 0);
    XuiSendMessage(list, &message);
    return data[1];
}

int32_t SendPair(void* list, uint32_t id, int32_t first, int32_t second)
{
    XuiMessage message{};
    int32_t data[2];
    InitPair(&message, id, data, first, second);
    return XuiSendMessage(list, &message);
}

uint32_t CountItems(void* list, int32_t kind)
{
    XuiMessage message{};
    int32_t data[2] = {};
    XuiMessage_InitCountItems(&message, data, kind);
    if (XuiSendMessage(list, &message) < 0 || data[1] < 0)
        return 0;
    return static_cast<uint32_t>(data[1]);
}

int32_t SendText(void* control, int32_t item, int32_t isItem, const char16_t* text)
{
    XuiMessage message{};
    XuiSetTextData data{};
    XuiMessage_InitSetText(&message, &data, text);
    data.itemIndex = static_cast<uint32_t>(item);
    data.isItem = static_cast<uint32_t>(isItem);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

const char16_t* AskText(void* control, int32_t item, int32_t isItem)
{
    XuiMessage message{};
    XuiGetTextData data{};
    XuiMsgInit_XM_CONTROL_GET_TEXT(&message, &data, item, 0, isItem);
    XuiSendMessage(XuiGetOuter(control), &message);
    return data.text;
}
} // namespace

// 0x82A2EF60
void XuiMessage_InitGetNavigationInfo(XuiMessage* message, XuiNavigationInfo* data, int32_t item)
{
    InitMessage(message, kXmGetNavigationInfo, data);
    data->itemIndex = item;
}

// 0x82A2EFB0
void XuiMessage_InitSetNavigationInfo(XuiMessage* message, XuiNavigationInfo* data, int32_t item, const char16_t* path,
                        int32_t stayVisible, uint32_t source, uint32_t destination)
{
    InitMessage(message, kXmSetNavigationInfo, data);
    data->itemIndex = item;
    data->path = path;
    data->staysVisible = stayVisible;
    data->sourceTransition = source;
    data->destinationTransition = destination;
}

// 0x82A2F040
void XuiNotify_AttachData(XuiNotifyData* notify, void* data, uint32_t size)
{
    notify->payload = data;
    std::memset(data, 0, size);
    notify->dataSize = reinterpret_cast<void*>(static_cast<uintptr_t>(size));
}

// 0x82A0FD78
void XuiMessage_InitNotify(XuiMessage* message, XuiNotifyData* notify, int32_t kind, void* source)
{
    InitMessage(message, kXmNotify, notify);
    notify->kind = kind;
    notify->source = source;
}

// 0x82A2F158
void XuiMessage_InitPressNotify(XuiMessage* message, XuiNotifyData* notify, uint8_t* data, void* source, uint8_t user)
{
    XuiMessage_InitNotify(message, notify, kXnPress, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = user;
}

// 0x82A2F090
void XuiMessage_InitSetFocusNotify(XuiMessage* message, XuiNotifyData* notify, void** data, void* source, void* previous)
{
    XuiMessage_InitNotify(message, notify, kXnSetFocus, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = previous;
}

// 0x82A2F0D0
void XuiMessage_InitKillFocusNotify(XuiMessage* message, XuiNotifyData* notify, void** data, void* source, void* next)
{
    XuiMessage_InitNotify(message, notify, kXnKillFocus, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = next;
}

// 0x82A2F110
void XuiMessage_InitSelChangedNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t item,
                            int32_t previous)
{
    XuiMessage_InitNotify(message, notify, kXnSelChanged, source);
    XuiNotify_AttachData(notify, data, 2 * sizeof(*data));
    data[0] = item;
    data[1] = previous;
}

// 0x82A2F1E0
void XuiMessage_InitItemCheckChangedNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t item,
                            int32_t check)
{
    XuiMessage_InitNotify(message, notify, kXnItemCheckChanged, source);
    XuiNotify_AttachData(notify, data, 2 * sizeof(*data));
    data[0] = item;
    data[1] = check;
}

// 0x82A2F198
void XuiMessage_InitPressingNotify(XuiMessage* message, XuiNotifyData* notify, XuiPressingData* data, void* source,
                            uint8_t user, int32_t again)
{
    XuiMessage_InitNotify(message, notify, kXnPressing, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    std::memcpy(data->repeatBytes, &again, sizeof(again));
    data->userIndex = user;
}

// 0x82A2F988
void XuiMessage_InitValueChangingNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t old,
                             int32_t value)
{
    XuiMessage_InitNotify(message, notify, kXnValueChanging, source);
    XuiNotify_AttachData(notify, data, 2 * sizeof(*data));
    data[0] = old;
    data[1] = value;
}

// 0x82A2F9D0
void XuiMessage_InitValueChangedNotify(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t value)
{
    XuiMessage_InitNotify(message, notify, kXnValueChanged, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = value;
}

// 0x825D2F28
void XuiMsgInit_XM_NOTIFY(XuiMessage* message, XuiNotifyData* notify, void* source)
{
    XuiMessage_InitNotify(message, notify, kXnItemCheckChanged, source);
}

// 0x825D2F80
void XuiNotify_AttachItemCheckData(XuiNotifyData* notify, void* data)
{
    XuiNotify_AttachData(notify, data, 2 * sizeof(int32_t));
}

// 0x82A2F300
void XuiMessage_InitShowState(XuiMessage* message, XuiShowStateData* data)
{
    InitMessage(message, kXmShowVisualState, data);
}

// 0x82A2F338
void XuiMessage_InitShowFocusState(XuiMessage* message, XuiShowStateData* data, int32_t focus)
{
    InitMessage(message, kXmShowVisualState, data);
    data->hasFocus = focus;
    data->focusChanged = 1;
}

// 0x825D0EF0
void XuiMessage_InitGetCurrentItem(XuiMessage* message, XuiCurrentItemData* data)
{
    InitMessage(message, kXmGetCurrentItem, data);
}

// 0x82A2F390
void XuiMessage_InitGetItemControl(XuiMessage* message, XuiCurrentItemData* data, int32_t item)
{
    InitMessage(message, kXmGetItemControl, data);
    data->index = item;
}

// 0x82A2F3E0
void XuiMessage_InitCountItems(XuiMessage* message, int32_t* data, int32_t kind)
{
    InitPair(message, kXmCountItems, data, kind, 0);
}

// 0x82A2F480
void XuiMessage_InitInsertItems(XuiMessage* message, int32_t* data, int32_t index, int32_t count)
{
    InitPair(message, kXmInsertItems, data, index, count);
}

// 0x82A2F4C0
void XuiMessage_InitDeleteItems(XuiMessage* message, uint32_t* data, int32_t index, int32_t count)
{
    data[0] = 0;
    data[1] = 0;
    XuiMessage_Init(message, kXmDeleteItems);
    XuiObject_XuiMessageSetData(message, data, 2 * sizeof(uint32_t));
    data[0] = static_cast<uint32_t>(index);
    data[1] = static_cast<uint32_t>(count);
}

// 0x82A2F588
void XuiMsgInit_XM_CONTROL_GET_TEXT(XuiMessage* message, XuiGetTextData* data, int32_t item, int32_t association,
                                    int32_t isItem)
{
    InitMessage(message, kXmControlGetText, data);
    data->itemIndex = item;
    data->association = association;
    data->isItem = isItem;
    data->pointSize = -1.0f;
}

// 0x82A2F5E0
void XuiMsgInit_XM_CONTROL_GET_IMAGE(XuiMessage* message, XuiGetImageData* data, int32_t item, int32_t association,
                                     int32_t isItem)
{
    InitMessage(message, kXmControlGetImage, data);
    data->itemIndex = item;
    data->association = association;
    data->isItem = isItem;
}

// 0x8254B1A8
void XuiMessage_InitSetText(XuiMessage* message, XuiSetTextData* data, const char16_t* text)
{
    InitMessage(message, kXmControlSetText, data);
    data->text = text;
}

// 0x82A2F7B8
void XuiMessage_InitGetItemSize(XuiMessage* message, XuiItemSizeData* data, int32_t item, int32_t current, float width,
                        float height)
{
    InitMessage(message, kXmGetItemSize, data);
    data->itemIndex = item;
    data->isCurrent = current;
    data->width = width;
    data->height = height;
}

// 0x82A2F818
void XuiMessage_InitPress(XuiMessage* message, XuiPressData* data, uint8_t user)
{
    InitMessage(message, kXmPress, data);
    data->user = user;
}

// 0x82A2F868
void XuiMessage_InitNavigate(XuiMessage* message, XuiNavigateData* data, uint32_t direction, void* from)
{
    InitMessage(message, kXmNavigate, data);
    data->direction = direction;
    data->source = from;
}

// 0x82A2F8A8
void XuiMessage_InitGetTabStopControl(XuiMessage* message, XuiNavigateData* data, uint32_t mode, void* from)
{
    InitMessage(message, kXmGetTabStopControl, data);
    data->direction = mode;
    data->source = from;
}

// 0x82A2FEB0
int32_t XuiControl_IsChecked(void* control)
{
    return AskNumber(control, kXmControlGetCheck);
}

// 0x825D1018
int32_t XuiControl_Check(void* control)
{
    return SendNumber(control, kXmControlSetCheck, 1);
}

// 0x82A2FEF8
int32_t XuiControl_SetChecked(void* control, int32_t value)
{
    return SendNumber(control, kXmControlSetCheck, value);
}

// 0x825D0FD0
int32_t XuiControlIsEnabled(void* control)
{
    return AskNumber(control, kXmControlGetEnable);
}

// 0x82A2FD50
int32_t XuiControl_XuiMessage(void* control, int32_t value)
{
    return SendNumber(control, kXmControlSetEnable, value);
}

// 0x823B26F0
void XuiSend_XM_CONTROL_SET_ENABLE(void* control, int32_t enable)
{
    SendNumber(control, kXmControlSetEnable, enable);
}

// 0x82A2FE28
int32_t XuiControl_SendShowState(void* control)
{
    XuiMessage message{};
    XuiShowStateData data;
    XuiMessage_InitShowState(&message, &data);
    return XuiSendMessage(control, &message);
}

// 0x82A2FE68
int32_t XuiControl_SendShowFocusState(void* control, int32_t focus)
{
    XuiMessage message{};
    XuiShowStateData data;
    XuiMessage_InitShowFocusState(&message, &data, focus);
    return XuiSendMessage(control, &message);
}

// 0x8255E5B0
int32_t XuiList_GetCurrentItem(void* list)
{
    XuiMessage message{};
    XuiCurrentItemData data;
    XuiMessage_InitGetCurrentItem(&message, &data);
    XuiSendMessage(list, &message);
    return data.index;
}

// 0x82A2FBA0
void* XuiList_GetItemControl(void* list, int32_t index)
{
    XuiMessage message{};
    XuiCurrentItemData data;
    XuiMessage_InitGetItemControl(&message, &data, index);
    XuiSendMessage(list, &message);
    return data.control;
}

// 0x823B16C8
int32_t XuiList_SetTopItem(void* list, int32_t index)
{
    return SendNumber(list, kXmSetTopItem, index);
}

// 0x82A2FBE8
uint32_t XuiList_GetInViewCount(void* list)
{
    return CountItems(list, 1);
}

// 0x82563C68
uint32_t XuiList_CountItemControls(void* list)
{
    return CountItems(list, 3);
}

// 0x823B1710
int32_t XuiList_InsertItems(void* list, int32_t index, int32_t count)
{
    return SendPair(list, kXmInsertItems, index, count);
}

// 0x82A2FF40
int32_t XuiList_GetItemCheck(void* list, int32_t index)
{
    return AskPair(list, kXmGetItemCheck, index);
}

// 0x82A2FC50
int32_t XuiList_SetItemCheck(void* list, int32_t index, int32_t check)
{
    return SendPair(list, kXmSetItemCheck, index, check);
}

// 0x82A2FF88
int32_t XuiList_IsItemEnabled(void* list, int32_t index)
{
    return AskPair(list, kXmGetItemEnable, index);
}

// 0x82A2FD98
int32_t XuiButton_IsPressed(void* control)
{
    return AskNumber(control, kXmControlGetPressed);
}

// 0x82A2FDE0
int32_t XuiControl_SetPressed(void* control, int32_t pressed)
{
    return SendNumber(control, kXmControlSetPressed, pressed);
}

// 0x82A0FF20
int32_t XuiHtmlControl_SetScrollEndState(void* scrollEnd, int32_t state)
{
    return SendNumber(scrollEnd, kXmSetScrollEndState, state);
}

// 0x82A0FF68
int32_t XuiHtmlControl_SetScrollBar(void* scrollBar, int32_t total, int32_t position, int32_t visible)
{
    XuiMessage message{};
    XuiScrollRangeData data;
    InitMessage(&message, kXmSetScrollRange, &data);
    data = {total, position, visible};
    return XuiSendMessage(scrollBar, &message);
}

// 0x82A30148
int32_t XuiList_IsItemInView(void* list, int32_t index)
{
    const int32_t top = XuiList_GetTopItem(list);
    const auto count = static_cast<int32_t>(XuiList_GetInViewCount(list));
    return index >= 0 && top >= 0 && count > 0 && index >= top && index < top + count;
}

// 0x82570D98
bool XuiList_IsItemVisible(void* list, int32_t index)
{
    return XuiList_IsItemInView(list, index) != 0;
}

// 0x82A301A8
int32_t XuiList_SelectAndScrollTo(void* list, int32_t index)
{
    const int32_t result = XuiList_SetCurrentItem(list, index);
    if (result < 0 || XuiList_IsItemInView(list, index))
        return result;
    return XuiList_SetTopItem(list, index);
}

// 0x823B3F10
int32_t XuiControlSetText(void* control, const char16_t* text)
{
    return SendText(control, 0, 0, text);
}

// 0x825B0058
int32_t XuiControlSetText_Inline(void* control, const char16_t* text)
{
    return SendText(control, 0, 0, text);
}

// 0x82A2FFD0
int32_t XuiCommonList_SetItemText(void* list, int32_t index, const char16_t* text)
{
    return SendText(list, index, 1, text);
}

// 0x82A30080
int32_t XuiCommonList_SetItemImage(void* list, int32_t index, const char16_t* path)
{
    XuiMessage message{};
    XuiSetImageData data{};
    InitMessage(&message, kXmControlSetImage, &data);
    data.itemIndex = static_cast<uint32_t>(index);
    data.isItem = 1;
    data.path = path;
    return XuiSendMessage(XuiGetOuter(list), &message);
}

// 0x82566030
const char16_t* XuiSend_XM_CONTROL_GET_TEXT(void* control)
{
    return AskText(control, 0, 0);
}

// 0x825D0F88
const char16_t* XuiControl_GetOuterText(void* control)
{
    return AskText(control, 0, 0);
}

// 0x82A30028
const char16_t* XuiComboBox_GetItemText(void* list, int32_t index)
{
    return AskText(list, index, 1);
}

// 0x82A301F8
int32_t XuiControl_GetNavigationInfo(void* control, int32_t item, XuiNavigationInfo* info)
{
    XuiMessage message{};
    XuiMessage_InitGetNavigationInfo(&message, info, item);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

// 0x82A30260
int32_t XuiControl_SetNavigationInfo(void* control, int32_t item, const char16_t* path, int32_t stayVisible, uint32_t source,
                        uint32_t destination)
{
    XuiMessage message{};
    XuiNavigationInfo data;
    XuiMessage_InitSetNavigationInfo(&message, &data, item, path, stayVisible, source, destination);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

// 0x82A302B8
void* XuiScene_GetBackScene(void* scene)
{
    XuiMessage message{};
    void* back = nullptr;
    InitMessage(&message, kXmGetBackScene, &back);
    XuiSendMessage(scene, &message);
    return back;
}

// 0x82A2FB50
int32_t XuiControl_NotifySelChanged(void* list, int32_t item, int32_t previous)
{
    XuiMessage message{};
    XuiNotifyData notify;
    int32_t data[2];
    XuiMessage_InitSelChangedNotify(&message, &notify, data, list, item, previous);
    return XuiBubbleMessage(list, &message);
}

// 0x82A31500
int32_t XuiControl_NotifyPressing(void* control, uint8_t user, int32_t again)
{
    void* parent = nullptr;
    XuiElementGetParent(control, &parent);
    if (!parent)
        return 0;
    XuiMessage message{};
    XuiNotifyData notify;
    XuiPressingData data;
    XuiMessage_InitPressingNotify(&message, &notify, &data, XuiGetOuter(control), user, again);
    XuiBubbleMessage(parent, &message);
    return data.blocksPress;
}

// 0x82A31578
int32_t XuiControl_NotifyPressed(void* control, uint8_t user)
{
    void* parent = nullptr;
    XuiElementGetParent(control, &parent);
    if (!parent)
        return 0;
    XuiMessage message{};
    XuiNotifyData notify;
    uint8_t data = 0;
    XuiMessage_InitPressNotify(&message, &notify, &data, XuiGetOuter(control), user);
    return XuiBubbleMessage(parent, &message);
}

// 0x82A0FFB8
int32_t XuiHtmlPresenter_NotifyParents(void* control, int32_t kind)
{
    void* parent = nullptr;
    XuiElementGetParent(control, &parent);
    if (!parent)
        return 0;
    XuiMessage message{};
    XuiNotifyData notify;
    XuiMessage_InitNotify(&message, &notify, kind, XuiGetOuter(control));
    return XuiBubbleMessage(parent, &message);
}

// 0x82A2FAB0
int32_t XuiControl_FocusDisabledAbove(void* control, int32_t above)
{
    if (!above)
        return AskNumber(control, kXmGetFocusRecursionDisabled);
    while (control)
    {
        if (AskNumber(control, kXmGetFocusRecursionDisabled))
            return 1;
        void* parent = nullptr;
        XuiElementGetParent(control, &parent);
        control = parent;
    }
    return 0;
}
