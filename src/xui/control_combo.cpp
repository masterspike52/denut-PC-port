#include <algorithm>
#include <cstddef>
#include <iterator>

#include "game/ui.h"
#include "xui/controls.h"
#include "xui/list.h"

// XuiComboBox, a value with a list that drops down from it, and XuiComboBoxList, that list.

void* g_xuiComboBoxClass = nullptr;     // 0x82DA8FB4
void* g_xuiComboBoxListClass = nullptr; // 0x82DA8FB8

namespace
{
constexpr int32_t kXnComboBoxDrop = 17; // the list is about to be shown, or was hidden
constexpr uint32_t kKeystrokeAlt = 8;
constexpr uint32_t kKeyEscape = 0x1B;
constexpr uint32_t kKeyPadB = 0x5801;
constexpr int32_t kRenderDeferred = 1; // XuiRenderData::renderFlags's, while the canvas draws what waited for the end

enum class DropAction
{
    Open,
    Close,
    Toggle,
};

struct XuiComboBoxData // 52 bytes on the Xbox
{
    void* object = nullptr;        // 0x00
    void* valueElement = nullptr;  // 0x04, its "ComboBoxValue"
    void* dropElement = nullptr;   // 0x08, its "ComboBoxDrop", or null
    void* listElement = nullptr;   // 0x0C, its "ComboBoxList"
    uint32_t style = 0;            // 0x10, "ComboBoxStyle"; 0 also drops the list for a press of the value
    float listOffsetX = 0.0f;      // 0x14, where the list is from the value
    float listOffsetY = 0.0f;      // 0x18
    uint32_t maxVisibleItems = 0;  // 0x1C, "MaxVisibleVertItems"
    uint32_t screenWidth = 0;      // 0x20, the screen's size
    uint32_t screenHeight = 0;     // 0x24
    uint32_t listLayout = 0;       // 0x28, the list's layout
    int32_t itemAtDrop = 0;        // 0x2C, the current item as the list was dropped
    int32_t focusLeftFromList = 0; // 0x30, set when the focus left from the list, so that it isn't taken back
};

struct XuiComboBoxListData // 8 bytes on the Xbox
{
    void* object = nullptr;   // 0x00
    void* comboBox = nullptr; // 0x04, its combo box
};

struct XuiComboBoxDropData // the notify's own data, 20 bytes
{
    float x;      // 0x00, the list's position
    float y;      // 0x04
    float width;  // 0x08, and its size
    float height; // 0x0C
    int32_t isShown; // 0x10, set when it's shown
};

bool IsListShown(const XuiComboBoxData* combo)
{
    return combo->listElement && XuiElementIsShown_82A25F30(combo->listElement) != 0;
}

// 0x82A247B0
void FocusForAll(void* element)
{
    XuiElementSetUserFocus(element, kXuiAnyUser);
}

bool IsListItem(void* element)
{
    return XuiGetClassObject(element, g_xuiListItemClass) != nullptr;
}

// 0x82A300E0
const char16_t* XuiComboBox_GetItemImage(void* list, int32_t index)
{
    XuiMessage message{};
    XuiGetImageData data;
    XuiMsgInit_XM_CONTROL_GET_IMAGE(&message, &data, index, 0, 1);
    XuiSendMessage(XuiGetOuter(list), &message);
    return data.path;
}

// 0x82A2FCF0
void XuiComboBox_SetOuterImage(void* control, const char16_t* path)
{
    XuiMessage message{};
    XuiSetImageData data{};
    XuiObject_XuiMessage_82A661E0(&message, kXmControlSetImage);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data.path = path;
    XuiSendMessage(XuiGetOuter(control), &message);
}

void ShowItemAsValue(const XuiComboBoxData* combo, int32_t item)
{
    XuiControlSetText(XuiGetOuter(combo->valueElement), XuiComboBox_GetItemText(combo->listElement, item));
    XuiComboBox_SetOuterImage(combo->valueElement, XuiComboBox_GetItemImage(combo->listElement, item));
}

// 0x82A36818. Takes the parts out of the visual, as the list has to outlive a change of it and lie above the others.
int32_t UsesStr_ComboBoxValue(XuiComboBoxData* combo)
{
    void* visual = nullptr;
    XuiControlGetVisual(combo->object, &visual);
    if (!visual)
        return kXuiErrorUnexpected;
    XuiElementGetChildById(visual, u"ComboBoxValue", &combo->valueElement);
    XuiElementGetChildById(visual, u"ComboBoxDrop", &combo->dropElement);
    XuiElementGetChildById(visual, u"ComboBoxList", &combo->listElement);
    if (combo->listElement && !XuiGetClassObject(combo->listElement, g_xuiComboBoxListClass))
        combo->listElement = nullptr;
    if (!combo->listElement || !combo->valueElement)
        return kXuiErrorUnexpected;

    Vec4 value{};
    Vec4 list{};
    XuiElementGetPosition(combo->valueElement, &value);
    XuiElementGetPosition(combo->listElement, &list);
    combo->listOffsetX = list.x - value.x;
    combo->listOffsetY = list.y - value.y;
    for (void* const part : {combo->valueElement, combo->dropElement, combo->listElement})
    {
        if (!part)
            continue;
        XuiElementUnlink(part);
        XuiElementAddChild(combo->object, part);
    }
    XuiElementSetShow(combo->listElement, 0);

    auto* const ownList = static_cast<XuiComboBoxListData*>(XuiObject_XuiGetInstance(combo->listElement, g_xuiComboBoxListClass));
    const auto* const listData = static_cast<const XuiListData*>(XuiObject_XuiGetInstance(combo->listElement, g_xuiListClass));
    if (!ownList || !listData)
        return kXuiErrorUnexpected;
    ownList->comboBox = XuiGetOuter(combo->object);
    combo->listLayout = listData->layout;

    void* control = nullptr;
    const int32_t item = Common_util_823B1600(combo->listElement, &control);
    if (control && item >= 0)
        ShowItemAsValue(combo, item);
    return 0;
}

// 0x82A2E268. The size the list needs for that many items.
void XuiComboBox_ObjectProc_helper_82A2E268(const XuiListData* list, uint32_t count, float* size)
{
    size[0] = 0.0f;
    size[1] = 0.0f;
    if (list->layout != kListVertical && list->layout != kListVerticalFixed)
        return;
    size[0] = list->firstItemPosition.x + list->marginRight + list->itemWidth;
    size[1] = list->firstItemPosition.y + list->currentHeight + list->marginBottom;
    if (list->layout == kListVertical && count)
        size[1] += (list->spacingDown + list->itemHeight) * static_cast<float>(count - 1);
}

// 0x82A36568 and 0x82A2E888. Whether the whole rectangle of the control is on the screen.
bool IsOnScreen(const XuiComboBoxData* combo, const float* position, const float* size)
{
    Matrix44 matrix = Matrix44_Scaling(1.0f, 1.0f, 1.0f);
    XuiComboBox_util_82A250C8(combo->object, &matrix);
    for (int32_t corner = 0; corner < 4; ++corner)
    {
        const float x = position[0] + ((corner & 1) ? size[0] : 0.0f);
        const float y = position[1] + ((corner & 2) ? size[1] : 0.0f);
        const float z = position[2];
        const Vec4* const r = matrix.r;
        const float w = x * r[0].w + y * r[1].w + z * r[2].w + r[3].w;
        const float scale = w != 0.0f ? 1.0f / w : 1.0f;
        const float screenX = (x * r[0].x + y * r[1].x + z * r[2].x + r[3].x) * scale;
        const float screenY = (x * r[0].y + y * r[1].y + z * r[2].y + r[3].y) * scale;
        if (!(screenX >= 0.0f && screenX < static_cast<float>(combo->screenWidth) && screenY >= 0.0f &&
              screenY < static_cast<float>(combo->screenHeight)))
            return false;
    }
    return true;
}

// 0x82A365E0. Finds the place for the list: below the value or else above it, with as many items as fit there.
int32_t XuiComboBox_ObjectProc_helper_82A365E0(const XuiComboBoxData* combo, Vec4* position, float* size)
{
    Vec4 value{};
    float valueWidth = 0.0f;
    float valueHeight = 0.0f;
    XuiElementGetPosition(combo->valueElement, &value);
    XuiElementGetBounds(combo->valueElement, &valueWidth, &valueHeight);
    uint32_t count = std::min(Common_util_823B1660(combo->listElement), combo->maxVisibleItems);
    const auto* const list = static_cast<const XuiListData*>(XuiObject_XuiGetInstance(combo->listElement, g_xuiListClass));
    if (!list)
        return kXuiErrorFail;

    const float below[3] = {value.x + combo->listOffsetX, value.y + combo->listOffsetY, value.z};
    *position = {below[0], below[1], below[2], 0.0f};
    for (;; --count)
    {
        XuiComboBox_ObjectProc_helper_82A2E268(list, count, size);
        if (IsOnScreen(combo, below, size))
            return 0;
        const float above[3] = {below[0], value.y - (combo->listOffsetY - valueHeight) - size[1], value.z};
        if (IsOnScreen(combo, above, size))
        {
            position->y = above[1];
            return 0;
        }
        if (!count)
            return 0;
    }
}

// 0x82A2F500, sent. Tells the parents where the list drops; true when one of them gave it another place.
bool BubbleDrop(const XuiComboBoxData* combo, Vec4* position, float* size, int32_t shown)
{
    XuiMessage message{};
    XuiNotifyData notify;
    XuiComboBoxDropData data;
    Common_util_82A0FD78(&message, &notify, kXnComboBoxDrop, combo->object);
    XuiNotify_AttachData(&notify, &data, sizeof(data));
    data = {position->x, position->y, size[0], size[1], shown};
    XuiBubbleMessage(XuiGetOuter(combo->object), &message);
    if (!message.isHandled)
        return false;
    position->x = data.x;
    position->y = data.y;
    size[0] = data.width;
    size[1] = data.height;
    return true;
}

// 0x82A3DDD0
int32_t XuiComboBox_ObjectProc_helper_82A3DDD0(XuiComboBoxData* combo, DropAction action)
{
    if (!combo->listElement)
        return 0;
    const bool shown = IsListShown(combo);
    if (action == (shown ? DropAction::Open : DropAction::Close))
        return 0;

    Vec4 position{};
    float size[2] = {};
    if (shown)
    {
        XuiComboBox_util_82A3C390(XuiGetOuter(combo->object), 0, nullptr);
        XuiElementSetShow(combo->listElement, 0);
        BubbleDrop(combo, &position, size, 0);
        return 0;
    }
    const int32_t result = XuiComboBox_ObjectProc_helper_82A365E0(combo, &position, size);
    if (result < 0)
        return result;
    BubbleDrop(combo, &position, size, 1);
    XuiElement_SetPositionFromHandle(combo->listElement, &position);
    XuiElementSetBounds(combo->listElement, size[0], size[1]);
    combo->itemAtDrop = Common_util_823B1600(combo->listElement, nullptr);
    XuiElementSetShow(combo->listElement, 1);
    return 0;
}

// 0x82A3DF80. Destroys the parts; the control takes the focus from them.
void XuiComboBox_ObjectProc_helper_82A3DF80(XuiComboBoxData* combo)
{
    void* const value = combo->valueElement;
    void* const drop = combo->dropElement;
    void* const list = combo->listElement;
    combo->valueElement = nullptr;
    combo->dropElement = nullptr;
    combo->listElement = nullptr;

    void* const focus = XuiComboBox_util();
    const auto hasFocus = [focus](void* part) {
        return part && (focus == part || XuiElementIsDescendant_thunk(part, focus));
    };
    if (focus && (hasFocus(value) || hasFocus(list) || hasFocus(drop)))
        FocusForAll(combo->object);
    if (list)
    {
        XuiComboBox_util_82A3C390(XuiGetOuter(list), 0, nullptr);
        XuiDestroyObject(list);
    }
    if (drop)
        XuiDestroyObject(drop);
    if (value)
        XuiDestroyObject(value);
}

// Message 9: the base makes the new visual, which the parts are then taken from.
int32_t OnSkinChanged(XuiComboBoxData* combo, XuiMessage* message)
{
    XuiComboBox_ObjectProc_helper_82A3DF80(combo);
    void* base = nullptr;
    XuiGetBaseObject(combo->object, &base);
    if (!base)
        return 0;
    int32_t result = XuiSendMessage(base, message);
    message->isHandled = 1;
    if (result < 0)
        return result;
    result = UsesStr_ComboBoxValue(combo);
    if (result < 0)
        return result;
    if (XuiComboBox_util() == combo->object && combo->valueElement)
        FocusForAll(combo->valueElement);
    return 0;
}

void ToggleAndFocusValue(XuiComboBoxData* combo)
{
    XuiComboBox_ObjectProc_helper_82A3DDD0(combo, DropAction::Toggle);
    FocusForAll(combo->valueElement);
}

void CloseAndFocusValue(XuiComboBoxData* combo)
{
    XuiComboBox_ObjectProc_helper_82A3DDD0(combo, DropAction::Close);
    FocusForAll(combo->valueElement);
}

void OnNotify(XuiComboBoxData* combo, XuiMessage* message)
{
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    void* const source = notify->source;
    if (notify->kind == kXnPress)
    {
        if (source == combo->dropElement)
            ToggleAndFocusValue(combo);
        else if (source == combo->valueElement && !combo->style)
            XuiComboBox_ObjectProc_helper_82A3DDD0(combo, DropAction::Toggle);
        else if (IsListItem(source))
            CloseAndFocusValue(combo);
        else
            return;
        message->isHandled = 1;
        return;
    }
    if (notify->kind == kXnSelChanged && source == combo->listElement)
    {
        ShowItemAsValue(combo, *static_cast<const int32_t*>(notify->payload));
        message->isHandled = 1;
        return;
    }
    if (notify->kind != kXnKillFocus)
        return;
    // The list closes once the focus goes to something else than the control and its list.
    void* const next = *static_cast<void* const*>(notify->payload);
    if (XuiElementIsDescendant_thunk(combo->object, next) || next == combo->listElement ||
        XuiElementIsDescendant_thunk(combo->listElement, next))
        return;
    void* const focus = XuiElementGetFocusInside(combo->object);
    if (focus && XuiGetOuter(focus) == XuiGetOuter(combo->listElement))
        combo->focusLeftFromList = 1;
    XuiComboBox_ObjectProc_helper_82A3DDD0(combo, DropAction::Close);
}

// Message 36: Alt with up or down drops the list or closes it, and Escape or B leaves it with the item it had.
void OnKey(XuiComboBoxData* combo, XuiMessage* message)
{
    const auto* const key = static_cast<const XuiKeyData*>(message->payload);
    XuiKeyData plain = *key;
    plain.flags = 0;
    const int32_t direction = XuiInput_GetNavDirection(&plain, 0);
    if ((key->flags & kKeystrokeAlt) && (direction == kXuiKeyDown || direction == kXuiKeyUp))
    {
        ToggleAndFocusValue(combo);
    }
    else
    {
        if (!IsListShown(combo) || (key->key != kKeyEscape && key->key != kKeyPadB))
            return;
        CloseAndFocusValue(combo);
        Common_util_82570CA0(combo->listElement, combo->itemAtDrop);
    }
    message->isHandled = 1;
}

// Message 2022: navigates between the value, the button that drops the list and the list, which closes when it's left.
void OnNavigate(XuiComboBoxData* combo, XuiMessage* message)
{
    auto* const data = static_cast<XuiNavigateData*>(message->payload);
    void* const from = data->source;
    if (!from)
        return;
    const bool fromValue = from == combo->valueElement;
    const bool fromDrop = from == combo->dropElement;
    const bool fromList = from == combo->listElement;
    void* const shownList = IsListShown(combo) ? combo->listElement : nullptr;
    void* to = nullptr;
    bool leavesList = false;
    switch (data->direction)
    {
    case kXuiNavigateUp:
    case kXuiNavigateDown:
        if ((fromValue || fromDrop) && shownList)
        {
            to = shownList;
        }
        else if (fromList)
        {
            XuiComboBox_ObjectProc_helper_82A3DDD0(combo, DropAction::Close);
            FocusForAll(combo->object);
        }
        break;
    case kXuiNavigateLeft:
        if (fromDrop)
            to = combo->valueElement;
        break;
    case kXuiNavigateRight:
    case kXuiNavigateTabForward:
        if (fromValue)
            to = combo->dropElement ? combo->dropElement : shownList;
        else if (fromDrop)
            to = shownList;
        else
            leavesList = fromList || (data->direction == kXuiNavigateTabForward && IsListItem(from));
        break;
    case kXuiNavigateTabBackward:
        if (fromList || IsListItem(from))
            to = combo->dropElement ? combo->dropElement : combo->valueElement;
        else if (fromDrop)
            to = combo->valueElement;
        else
            leavesList = fromValue;
        break;
    default:
        break;
    }
    if (leavesList)
        XuiComboBox_ObjectProc_helper_82A3DDD0(combo, DropAction::Close);
    if (!to)
        return;
    data->target = to;
    message->isHandled = 1;
}

// 0x82A2E908
void XuiComboBox_ObjectProc_helper_82A2E908(const XuiComboBoxData* combo, const XuiSizeData* size)
{
    for (void* const part : {combo->valueElement, combo->dropElement})
    {
        uint32_t anchor = 0;
        if (part && XuiElementGetAnchor(part, &anchor) >= 0)
            XuiElement_ApplyAnchor(part, anchor, size->newWidth, size->newHeight, 0);
    }
}

// Message 33: the parts are the skin's, so they aren't kept as the control's own children.
void OnChildSaving(const XuiComboBoxData* combo, XuiMessage* message)
{
    auto* const data = static_cast<XuiChildSavingData*>(message->payload);
    void* parent = nullptr;
    XuiElementGetParent(data->child, &parent);
    if (parent != XuiGetOuter(combo->object))
        return;
    void* const child = XuiGetOuter(data->child);
    if (child != combo->valueElement && child != combo->dropElement && child != combo->listElement)
        return;
    message->isHandled = 1;
    data->answer = 1;
}

// 0x82A3E080
int32_t XuiComboBox_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const combo = static_cast<XuiComboBoxData*>(instance);
    switch (message->id)
    {
    case kXmRender:
        if (!combo->screenWidth || !combo->screenHeight)
            XuiRenderGetBackBufferSize(static_cast<const XuiRenderData*>(message->payload)->deviceContext, &combo->screenWidth,
                                       &combo->screenHeight);
        break;
    case kXmSkinChanged:
        return OnSkinChanged(combo, message);
    case kXmDestroy:
        XuiComboBox_ObjectProc_helper_82A3DF80(combo);
        break;
    case kXmWantFocus:
        if (combo->focusLeftFromList)
        {
            *static_cast<int32_t*>(message->payload) = 0;
            message->isHandled = 1;
            combo->focusLeftFromList = 0;
        }
        break;
    case kXmSetFocus:
        if (combo->valueElement)
        {
            FocusForAll(combo->valueElement);
            message->isHandled = 1;
        }
        break;
    case kXmNotify:
        OnNotify(combo, message);
        break;
    case kXmSize:
        XuiComboBox_ObjectProc_helper_82A2E908(combo, static_cast<const XuiSizeData*>(message->payload));
        message->isHandled = 1;
        break;
    case kXm33:
        OnChildSaving(combo, message);
        break;
    case kXmKeyDown:
        OnKey(combo, message);
        break;
    case kXmDiscardResources:
        if (*static_cast<const uint32_t*>(message->payload))
            XuiComboBox_ObjectProc_helper_82A3DF80(combo);
        break;
    case kXm2022:
        OnNavigate(combo, message);
        break;
    default:
        break;
    }
    return 0;
}

// Whether the combo box hears of the list's message too.
bool ListTellsComboBox(const XuiMessage* message)
{
    switch (message->id)
    {
    case kXmNotify:
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        return notify->kind == kXnPress ? IsListItem(notify->source)
                                         : notify->kind == kXnSelChanged || notify->kind == kXnKillFocus;
    }
    case kXm2012:
    case kXmControlGetText:
    case kXmControlGetImage:
        return true;
    case kXm2022:
    {
        const uint32_t direction = static_cast<const XuiNavigateData*>(message->payload)->direction;
        return direction == kXuiNavigateTabForward || direction == kXuiNavigateTabBackward;
    }
    default:
        return false;
    }
}

// 0x82A3E620. The list waits with its drawing until the rest of the canvas is drawn, to lie on top of it.
int32_t XuiComboBoxList_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    const auto* const list = static_cast<const XuiComboBoxListData*>(instance);
    if (message->id == kXmRender)
    {
        const auto* const data = static_cast<const XuiRenderData*>(message->payload);
        if (!(data->renderFlags & kRenderDeferred))
        {
            XuiComboBox_util_82A3C390(XuiGetOuter(list->object), 1, data);
            message->isHandled = 1;
        }
    }
    else if (message->id == kXmDestroy)
    {
        XuiComboBox_util_82A3C390(XuiGetOuter(list->object), 0, nullptr);
    }
    else if (list->comboBox && ListTellsComboBox(message))
    {
        XuiSendMessage(XuiGetOuter(list->comboBox), message);
    }
    return 0;
}

// 0x82A169C8
int32_t XuiComboBox_SetComboBoxStyle(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    if (!instance || value->type != kXuiValueUnsigned)
        return kXuiErrorArgument;
    static_cast<XuiComboBoxData*>(instance)->style = XuiValue_Number(value);
    return 0;
}
} // namespace

int32_t XuiComboControls_Register()
{
    int32_t result = XuiCommonList_Register();
    if (result < 0)
        return result;

    using Data = XuiComboBoxData;
    const void* const zero = XuiDefault_Unsigned(0);
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"ComboBoxStyle", kXuiValueUnsigned, offsetof(Data, style), zero, 8, XuiComboBox_SetComboBoxStyle),
        XuiMakeProp(u"MaxVisibleVertItems", kXuiValueUnsigned, offsetof(Data, maxVisibleItems), zero),
    };
    result = XuiClass_Register(u"XuiComboBox", u"XuiControl", XuiComboBox_ProcessMessage, XuiInstance_Create<Data>,
                               XuiInstance_Delete<Data>, kProperties, static_cast<uint32_t>(std::size(kProperties)),
                               &g_xuiComboBoxClass);
    if (result < 0)
        return result;
    return XuiClass_Register(u"XuiComboBoxList", u"XuiList", XuiComboBoxList_ProcessMessage,
                             XuiInstance_Create<XuiComboBoxListData>, XuiInstance_Delete<XuiComboBoxListData>, nullptr,
                             0, &g_xuiComboBoxListClass);
}
