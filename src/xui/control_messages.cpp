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
    XuiObject_XuiMessage_82A661E0(message, id);
    XuiObject_XuiMessageSetData(message, data, sizeof(Data));
}

void InitPair(XuiMessage* message, uint32_t id, int32_t* data, int32_t first, int32_t second)
{
    data[0] = 0;
    data[1] = 0;
    XuiObject_XuiMessage_82A661E0(message, id);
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
    XuiMsgInit_XM_2012_82A2F3E0(&message, data, kind);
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
void XuiMsgInit_XM_2051(XuiMessage* message, XuiNavigationInfo* data, int32_t item)
{
    InitMessage(message, kXm2051, data);
    data->itemIndex = item;
}

// 0x82A2EFB0
void XuiMsgInit_XM_2052(XuiMessage* message, XuiNavigationInfo* data, int32_t item, const char16_t* path,
                        int32_t stayVisible, uint32_t source, uint32_t destination)
{
    InitMessage(message, kXm2052, data);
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
void Common_util_82A0FD78(XuiMessage* message, XuiNotifyData* notify, int32_t kind, void* source)
{
    InitMessage(message, kXmNotify, notify);
    notify->kind = kind;
    notify->source = source;
}

// 0x82A2F158
void XuiMsgInit_XM_NOTIFY_1(XuiMessage* message, XuiNotifyData* notify, uint8_t* data, void* source, uint8_t user)
{
    Common_util_82A0FD78(message, notify, kXnPress, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = user;
}

// 0x82A2F090
void XuiMsgInit_XM_NOTIFY_2(XuiMessage* message, XuiNotifyData* notify, void** data, void* source, void* previous)
{
    Common_util_82A0FD78(message, notify, kXnSetFocus, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = previous;
}

// 0x82A2F0D0
void XuiMsgInit_XM_NOTIFY_3(XuiMessage* message, XuiNotifyData* notify, void** data, void* source, void* next)
{
    Common_util_82A0FD78(message, notify, kXnKillFocus, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = next;
}

// 0x82A2F110
void XuiMsgInit_XM_NOTIFY_4(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t item,
                            int32_t previous)
{
    Common_util_82A0FD78(message, notify, kXnSelChanged, source);
    XuiNotify_AttachData(notify, data, 2 * sizeof(*data));
    data[0] = item;
    data[1] = previous;
}

// 0x82A2F1E0
void XuiMsgInit_XM_NOTIFY_6(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t item,
                            int32_t check)
{
    Common_util_82A0FD78(message, notify, kXnItemCheckChanged, source);
    XuiNotify_AttachData(notify, data, 2 * sizeof(*data));
    data[0] = item;
    data[1] = check;
}

// 0x82A2F198
void XuiMsgInit_XM_NOTIFY_7(XuiMessage* message, XuiNotifyData* notify, XuiNotify7Data* data, void* source,
                            uint8_t user, int32_t again)
{
    Common_util_82A0FD78(message, notify, kXnPressing, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    std::memcpy(data->repeatBytes, &again, sizeof(again));
    data->userIndex = user;
}

// 0x82A2F988
void XuiMsgInit_XM_NOTIFY_10(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t old,
                             int32_t value)
{
    Common_util_82A0FD78(message, notify, kXnValueChanging, source);
    XuiNotify_AttachData(notify, data, 2 * sizeof(*data));
    data[0] = old;
    data[1] = value;
}

// 0x82A2F9D0
void XuiMsgInit_XM_NOTIFY_11(XuiMessage* message, XuiNotifyData* notify, int32_t* data, void* source, int32_t value)
{
    Common_util_82A0FD78(message, notify, kXnValueChanged, source);
    XuiNotify_AttachData(notify, data, sizeof(*data));
    *data = value;
}

// 0x825D2F28
void XuiMsgInit_XM_NOTIFY(XuiMessage* message, XuiNotifyData* notify, void* source)
{
    Common_util_82A0FD78(message, notify, kXnItemCheckChanged, source);
}

// 0x825D2F80
void memset_wrapper_825D2F80(XuiNotifyData* notify, void* data)
{
    XuiNotify_AttachData(notify, data, 2 * sizeof(int32_t));
}

// 0x82A2F300
void XuiControl_XuiMessage_82A2F300(XuiMessage* message, XuiShowStateData* data)
{
    InitMessage(message, kXm2006, data);
}

// 0x82A2F338
void XuiMsgInit_XM_2006_Focus(XuiMessage* message, XuiShowStateData* data, int32_t focus)
{
    InitMessage(message, kXm2006, data);
    data->hasFocus = focus;
    data->focusChanged = 1;
}

// 0x825D0EF0
void XuiMsgInit_XM_2007_825D0EF0(XuiMessage* message, XuiCurrentItemData* data)
{
    InitMessage(message, kXm2007, data);
}

// 0x82A2F390
void XuiMsgInit_XM_2009(XuiMessage* message, XuiCurrentItemData* data, int32_t item)
{
    InitMessage(message, kXm2009, data);
    data->index = item;
}

// 0x82A2F3E0
void XuiMsgInit_XM_2012_82A2F3E0(XuiMessage* message, int32_t* data, int32_t kind)
{
    InitPair(message, kXm2012, data, kind, 0);
}

// 0x82A2F480
void XuiMsgInit_XM_2013(XuiMessage* message, int32_t* data, int32_t index, int32_t count)
{
    InitPair(message, kXm2013, data, index, count);
}

// 0x82A2F4C0
void XuiMsgInit_XM_2014(XuiMessage* message, uint32_t* data, int32_t index, int32_t count)
{
    data[0] = 0;
    data[1] = 0;
    XuiObject_XuiMessage_82A661E0(message, kXm2014);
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
void XuiMsgInit_XM_2059(XuiMessage* message, XuiItemSizeData* data, int32_t item, int32_t current, float width,
                        float height)
{
    InitMessage(message, kXm2059, data);
    data->itemIndex = item;
    data->isCurrent = current;
    data->width = width;
    data->height = height;
}

// 0x82A2F818
void XuiMsgInit_XM_2021(XuiMessage* message, XuiPressData* data, uint8_t user)
{
    InitMessage(message, kXm2021, data);
    data->user = user;
}

// 0x82A2F868
void XuiMsgInit_XM_2022(XuiMessage* message, XuiNavigateData* data, uint32_t direction, void* from)
{
    InitMessage(message, kXm2022, data);
    data->direction = direction;
    data->source = from;
}

// 0x82A2F8A8
void XuiMsgInit_XM_2048(XuiMessage* message, XuiNavigateData* data, uint32_t mode, void* from)
{
    InitMessage(message, kXm2048, data);
    data->direction = mode;
    data->source = from;
}

// 0x82A2FEB0
int32_t XuiSend_XM_2000(void* control)
{
    return AskNumber(control, kXmControlGetCheck);
}

// 0x825D1018
int32_t XuiSend_XM_2001(void* control)
{
    return SendNumber(control, kXmControlSetCheck, 1);
}

// 0x82A2FEF8
int32_t XuiSend_XM_2001_82A2FEF8(void* control, int32_t value)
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
int32_t XuiSend_XM_2006(void* control)
{
    XuiMessage message{};
    XuiShowStateData data;
    XuiControl_XuiMessage_82A2F300(&message, &data);
    return XuiSendMessage(control, &message);
}

// 0x82A2FE68
int32_t XuiSend_XM_2006_Focus(void* control, int32_t focus)
{
    XuiMessage message{};
    XuiShowStateData data;
    XuiMsgInit_XM_2006_Focus(&message, &data, focus);
    return XuiSendMessage(control, &message);
}

// 0x8255E5B0
int32_t XuiSend_XM_2007(void* list)
{
    XuiMessage message{};
    XuiCurrentItemData data;
    XuiMsgInit_XM_2007_825D0EF0(&message, &data);
    XuiSendMessage(list, &message);
    return data.index;
}

// 0x82A2FBA0
void* XuiSend_XM_2009(void* list, int32_t index)
{
    XuiMessage message{};
    XuiCurrentItemData data;
    XuiMsgInit_XM_2009(&message, &data, index);
    XuiSendMessage(list, &message);
    return data.control;
}

// 0x823B16C8
int32_t XuiList_util(void* list, int32_t index)
{
    return SendNumber(list, kXm2011, index);
}

// 0x82A2FBE8
uint32_t XuiSend_XM_2012_82A2FBE8(void* list)
{
    return CountItems(list, 1);
}

// 0x82563C68
uint32_t XuiSend_XM_2012(void* list)
{
    return CountItems(list, 3);
}

// 0x823B1710
int32_t XuiCommonList_util(void* list, int32_t index, int32_t count)
{
    return SendPair(list, kXm2013, index, count);
}

// 0x82A2FF40
int32_t XuiSend_XM_2019(void* list, int32_t index)
{
    return AskPair(list, kXm2019, index);
}

// 0x82A2FC50
int32_t XuiSend_XM_2020(void* list, int32_t index, int32_t check)
{
    return SendPair(list, kXm2020, index, check);
}

// 0x82A2FF88
int32_t XuiSend_XM_2024(void* list, int32_t index)
{
    return AskPair(list, kXm2024, index);
}

// 0x82A2FD98
int32_t XuiButton_IsPressed(void* control)
{
    return AskNumber(control, kXm2039);
}

// 0x82A2FDE0
int32_t XuiSend_XM_2040(void* control, int32_t pressed)
{
    return SendNumber(control, kXm2040, pressed);
}

// 0x82A0FF20
int32_t XuiHtmlControl_SetScrollEndState(void* scrollEnd, int32_t state)
{
    return SendNumber(scrollEnd, kXm2023, state);
}

// 0x82A0FF68
int32_t XuiHtmlControl_SetScrollBar(void* scrollBar, int32_t total, int32_t position, int32_t visible)
{
    XuiMessage message{};
    XuiScrollRangeData data;
    InitMessage(&message, kXm2056, &data);
    data = {total, position, visible};
    return XuiSendMessage(scrollBar, &message);
}

// 0x82A30148
int32_t XuiList_util_82A30148(void* list, int32_t index)
{
    const int32_t top = MatchSearch_util_82570D48(list);
    const auto count = static_cast<int32_t>(XuiSend_XM_2012_82A2FBE8(list));
    return index >= 0 && top >= 0 && count > 0 && index >= top && index < top + count;
}

// 0x82570D98
bool XuiList_IsItemVisible(void* list, int32_t index)
{
    return XuiList_util_82A30148(list, index) != 0;
}

// 0x82A301A8
int32_t XuiList_ObjectProc_helper_82A301A8(void* list, int32_t index)
{
    const int32_t result = Common_util_82570CA0(list, index);
    if (result < 0 || XuiList_util_82A30148(list, index))
        return result;
    return XuiList_util(list, index);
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
const char16_t* XuiSendOuter_XM_2015(void* control)
{
    return AskText(control, 0, 0);
}

// 0x82A30028
const char16_t* XuiComboBox_GetItemText(void* list, int32_t index)
{
    return AskText(list, index, 1);
}

// 0x82A301F8
int32_t XuiSend_XM_2051(void* control, int32_t item, XuiNavigationInfo* info)
{
    XuiMessage message{};
    XuiMsgInit_XM_2051(&message, info, item);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

// 0x82A30260
int32_t XuiSend_XM_2052(void* control, int32_t item, const char16_t* path, int32_t stayVisible, uint32_t source,
                        uint32_t destination)
{
    XuiMessage message{};
    XuiNavigationInfo data;
    XuiMsgInit_XM_2052(&message, &data, item, path, stayVisible, source, destination);
    return XuiSendMessage(XuiGetOuter(control), &message);
}

// 0x82A302B8
void* XuiSceneNavigate_GetUnknown20(void* scene)
{
    XuiMessage message{};
    void* back = nullptr;
    InitMessage(&message, kXmGetBackScene, &back);
    XuiSendMessage(scene, &message);
    return back;
}

// 0x82A2FB50
int32_t XuiBubble_XM_NOTIFY_4(void* list, int32_t item, int32_t previous)
{
    XuiMessage message{};
    XuiNotifyData notify;
    int32_t data[2];
    XuiMsgInit_XM_NOTIFY_4(&message, &notify, data, list, item, previous);
    return XuiBubbleMessage(list, &message);
}

// 0x82A31500
int32_t XuiList_util_82A31500(void* control, uint8_t user, int32_t again)
{
    void* parent = nullptr;
    XuiElementGetParent(control, &parent);
    if (!parent)
        return 0;
    XuiMessage message{};
    XuiNotifyData notify;
    XuiNotify7Data data;
    XuiMsgInit_XM_NOTIFY_7(&message, &notify, &data, XuiGetOuter(control), user, again);
    XuiBubbleMessage(parent, &message);
    return data.blocksPress;
}

// 0x82A31578
int32_t Common_util_82A31578(void* control, uint8_t user)
{
    void* parent = nullptr;
    XuiElementGetParent(control, &parent);
    if (!parent)
        return 0;
    XuiMessage message{};
    XuiNotifyData notify;
    uint8_t data = 0;
    XuiMsgInit_XM_NOTIFY_1(&message, &notify, &data, XuiGetOuter(control), user);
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
    Common_util_82A0FD78(&message, &notify, kind, XuiGetOuter(control));
    return XuiBubbleMessage(parent, &message);
}

// 0x82A2FAB0
int32_t XuiControl_FocusDisabledAbove(void* control, int32_t above)
{
    if (!above)
        return AskNumber(control, kXm2054);
    while (control)
    {
        if (AskNumber(control, kXm2054))
            return 1;
        void* parent = nullptr;
        XuiElementGetParent(control, &parent);
        control = parent;
    }
    return 0;
}
