#include <iterator>

#include "xui/controls.h"

// The controls that are pressed: buttons, check boxes, radio buttons and their group, and the label that never is.

void* g_xuiLabelClass = nullptr;       // 0x82DA8F68
void* g_xuiButtonClass = nullptr;      // 0x82DA8F78
void* g_xuiNavButtonClass = nullptr;   // 0x82DA8F7C
void* g_xuiBackButtonClass = nullptr;  // 0x82DA8F80
void* g_xuiCheckboxClass = nullptr;    // 0x82DA8F84
void* g_xuiRadioButtonClass = nullptr; // 0x82DA8F88
void* g_xuiRadioGroupClass = nullptr;  // 0x82DA8F8C

namespace
{
constexpr uint32_t kKeyA = 0x5840;
constexpr uint32_t kKeyB = 0x5841;
constexpr uint32_t kKeystrokeRepeat = 1;
constexpr uint32_t kChecked = 2;
constexpr uint32_t kStaysVisible = 1;

struct XuiButtonData // 8 bytes on the Xbox
{
    void* object = nullptr;    // 0x00
    uint32_t pressKey = kKeyA; // 0x04, "PressKey"
};

struct XuiNavButtonData // 20 bytes on the Xbox
{
    void* object = nullptr;             // 0x00
    char16_t* pressPath = nullptr;      // 0x04, "PressPath"
    uint32_t flags = 0;                 // 0x08, kStaysVisible
    uint32_t sourceTransition = 0;      // 0x0C, "SrcTransIndex"
    uint32_t destinationTransition = 0; // 0x10, "DestTransIndex"
};

struct XuiCheckboxData // 12 bytes on the Xbox, a radio button's too
{
    void* object = nullptr;    // 0x00
    uint32_t flags = 0;        // 0x04, kChecked
    uint32_t pressKey = kKeyA; // 0x08, "PressKey"
};

struct XuiRadioGroupData // 12 bytes on the Xbox
{
    void* object = nullptr;        // 0x00
    void* checkedButton = nullptr; // 0x04, its checked button
    int32_t nextTabIndex = 0;      // 0x08, the next button's tab index
};

bool KeyPresses(uint32_t key, uint32_t pressKey)
{
    const bool keyboard = !(g_xuiInitFlags & 1);
    if (pressKey == kKeyA)
        return key == 0x5800 || key == 0x5814 || (keyboard && (key == 0x0D || key == 0x20)); // VK_RETURN, VK_SPACE
    if (pressKey == kKeyB)
        return key == 0x5801 || key == 0x5815 || (keyboard && key == 0x1B); // VK_ESCAPE
    return key == pressKey;
}

// The key does nothing more while its user holds a control down.
void PressForKey(void* object, XuiMessage* message, uint32_t key)
{
    if (*XuiFocus_GetPressedControlSlot(static_cast<const XuiKeyData*>(message->payload)->user))
        message->isHandled = 1;
    else
        XuiButton_PressWithKey(XuiGetOuter(object), message, key);
}

bool ShowsFocus(void* control, const XuiShowStateData* data)
{
    return data->focusChanged ? data->hasFocus != 0 : XuiElementContainsFocus(control);
}

void ShowControlState(void* control, const XuiShowStateData* data)
{
    if (data->focusChanged)
        XuiControlShowFocusState(control, data->hasFocus);
    else
        XuiControlShowState(control);
}

// 0x82A31B48
void XuiButton_ShowState(void* control, const XuiShowStateData* data, int32_t pressed)
{
    void* visual = nullptr;
    XuiControlGetVisual(control, &visual);
    if (!visual)
        return;
    if (!pressed)
        ShowControlState(control, data);
    else if (!XuiControlIsEnabled(control))
        XuiControlPlayStateFrames(control, u"PressDisable", u"EndPressDisable", nullptr, nullptr);
    else if (ShowsFocus(control, data))
        XuiControlPlayStateFrames(control, u"Press", u"EndPress", nullptr, nullptr);
    else
        XuiControlPlayStateFrames(control, u"NormalPress", u"EndNormalPress", nullptr, nullptr);
}

// 0x82A31C30
int32_t XuiButton_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    if (message->id == kXmKeyDown)
    {
        PressForKey(object, message, static_cast<const XuiButtonData*>(instance)->pressKey);
    }
    else if (message->id == kXmShowVisualState)
    {
        message->isHandled = 1;
        XuiButton_ShowState(object, static_cast<const XuiShowStateData*>(message->payload),
                            XuiButton_IsPressed(XuiGetOuter(object)));
    }
    return 0;
}

// 0x82A16428
int32_t XuiNavButton_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const button = static_cast<XuiNavButtonData*>(instance);
    auto* const info = static_cast<XuiNavigationInfo*>(message->payload);
    if (message->id == kXmGetNavigationInfo)
    {
        message->isHandled = 1;
        info->path = button->pressPath;
        info->staysVisible = (button->flags & kStaysVisible) != 0;
        info->sourceTransition = button->sourceTransition;
        info->destinationTransition = button->destinationTransition;
    }
    else if (message->id == kXmSetNavigationInfo)
    {
        message->isHandled = 1;
        const int32_t result = XuiClass_XuiCopyString(&button->pressPath, info->path);
        if (result < 0)
            return result;
        button->flags = info->staysVisible ? button->flags | kStaysVisible : button->flags & ~kStaysVisible;
        button->sourceTransition = info->sourceTransition;
        button->destinationTransition = info->destinationTransition;
    }
    return 0;
}

int32_t XuiNavButton_DestroyInstance(void* instance)
{
    if (instance)
        XuiFree(static_cast<XuiNavButtonData*>(instance)->pressPath);
    return XuiInstance_Delete<XuiNavButtonData>(instance);
}

int32_t ReturnZero(void*, XuiMessage*, void*)
{
    return 0;
}

// 0x82A156B0. A label can't have the focus.
int32_t XuiLabel_ObjectProc(void*, XuiMessage* message, void*)
{
    if (message->id == kXmWantFocus)
    {
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = 0;
    }
    return 0;
}

// 0x82A31CD0
void XuiCheckbox_ShowState(const XuiCheckboxData* box, void* control, const XuiShowStateData* data)
{
    void* visual = nullptr;
    XuiControlGetVisual(control, &visual);
    if (!visual)
        return;
    if (!(box->flags & kChecked))
    {
        ShowControlState(control, data);
        return;
    }
    const bool enabled = XuiControlIsEnabled(XuiGetOuter(control)) != 0;
    const char16_t* start = enabled ? u"NormalCheck" : u"NormalCheckDisable";
    const char16_t* end = enabled ? u"EndNormalCheck" : u"EndNormalCheckDisable";
    if (ShowsFocus(control, data))
    {
        if (data->focusChanged && XuiElementInitFocusInProgress())
        {
            start = enabled ? u"InitFocusCheck" : u"InitFocusCheckDisable";
            end = enabled ? u"EndInitFocusCheck" : u"EndInitFocusCheckDisable";
        }
        else
        {
            start = enabled ? u"FocusCheck" : u"FocusCheckDisable";
            end = enabled ? u"EndFocusCheck" : u"EndFocusCheckDisable";
        }
    }
    XuiControlPlayStateFrames(control, start, end, nullptr, nullptr);
}

// 0x82A37090
int32_t XuiCheckbox_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const box = static_cast<XuiCheckboxData*>(instance);
    switch (message->id)
    {
    case kXmKeyDown:
        PressForKey(object, message, box->pressKey);
        break;
    case kXmControlGetCheck:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = (box->flags & kChecked) != 0;
        break;
    case kXmControlSetCheck:
    {
        message->isHandled = 1;
        const bool pressed = XuiButton_IsPressed(XuiGetOuter(object)) != 0;
        const uint32_t before = box->flags;
        if (*static_cast<const int32_t*>(message->payload))
            box->flags |= kChecked;
        else
            box->flags &= ~kChecked;
        // A press shows the new state itself once it ends.
        if (!pressed && box->flags != before)
            XuiControl_SendShowState(XuiGetOuter(object));
        break;
    }
    case kXmShowVisualState:
        message->isHandled = 1;
        XuiCheckbox_ShowState(box, object, static_cast<const XuiShowStateData*>(message->payload));
        break;
    default:
        break;
    }
    return 0;
}

bool IsGroupButton(void* element)
{
    return XuiGetClassObject(element, g_xuiCheckboxClass) || XuiGetClassObject(element, g_xuiRadioButtonClass);
}

// 0x82A31E48. Checks the button instead of the one checked before; null checks none.
int32_t XuiRadioGroup_SelectButton(XuiRadioGroupData* group, void* button)
{
    if (button && !XuiElement_HasDescendant(group->object, XuiGetOuter(button)))
        return kXuiErrorNoListItem;
    void* const previous = group->checkedButton;
    if (button == previous)
        return 0;
    if (previous)
        XuiControl_SetChecked(previous, 0);
    if (button)
        XuiControl_SetChecked(button, 1);
    group->checkedButton = button;
    const int32_t previousIndex = XuiControl_GetTabIndex(previous);
    XuiControl_NotifySelChanged(XuiGetOuter(group->object), XuiControl_GetTabIndex(button), previousIndex);
    return 0;
}

// The group's own notifies, and those its buttons bubble to it.
int32_t OnGroupNotify(XuiRadioGroupData* group, XuiMessage* message)
{
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    switch (notify->kind)
    {
    case kXnPress:
    {
        message->isHandled = 1;
        // A press of the checked button unchecked it, so it's selected again.
        if (notify->source == group->checkedButton)
            group->checkedButton = nullptr;
        const int32_t result = XuiRadioGroup_SelectButton(group, notify->source);
        if (result < 0)
            return result;
        XuiControl_NotifyPressed(group->object, *static_cast<const uint8_t*>(notify->payload));
        break;
    }
    case kXnSetFocus:
    {
        void* const previous = *static_cast<void* const*>(notify->payload);
        if (XuiElement_HasDescendant(group->object, notify->source)
            && !(previous && XuiElement_HasDescendant(group->object, previous)))
            XuiControlShowFocusState(group->object, 1);
        break;
    }
    case kXnKillFocus:
        if (!XuiElement_HasDescendant(group->object, *static_cast<void* const*>(notify->payload)))
            XuiControlShowFocusState(group->object, 0);
        break;
    default:
        break;
    }
    return 0;
}

// The focus goes to the checked button, or else to the first child that wants it.
void GiveGroupFocus(XuiRadioGroupData* group, XuiMessage* message)
{
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    void* const outer = XuiGetOuter(group->object);
    XuiMessage notify{};
    XuiNotifyData data;
    void* previous = nullptr;
    XuiMessage_InitSetFocusNotify(&notify, &data, &previous, outer, focus->otherElement);
    void* parent = nullptr;
    XuiElementGetParent(outer, &parent);
    XuiBubbleMessage(parent, &notify);

    if (group->checkedButton)
    {
        if (XuiElement_FocusForUser(group->checkedButton, focus->user) >= 0)
            message->isHandled = 1;
        return;
    }
    void* child = nullptr;
    XuiElementGetFirstChild(group->object, &child);
    while (child)
    {
        if (XuiElementInitFocus(child, focus->user, XuiElementInitFocusInProgress()) == 0)
        {
            message->isHandled = 1;
            return;
        }
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
}

// 0x82A31EF8
int32_t XuiRadioGroup_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const group = static_cast<XuiRadioGroupData*>(instance);
    switch (message->id)
    {
    case kXmChildAdded:
    {
        void* const child = *static_cast<void* const*>(message->payload);
        if (IsGroupButton(child))
            XuiScene_NumberControl(object, XuiGetClassObject(child, g_xuiControlClass), &group->nextTabIndex);
        break;
    }
    case kXmChildRemoved:
    {
        void* const child = *static_cast<void* const*>(message->payload);
        if (IsGroupButton(child))
        {
            group->nextTabIndex = XuiScene_NumberAllControls(object);
            XuiControl_SetTabIndex(child, -1);
        }
        break;
    }
    case kXmSetFocus:
        GiveGroupFocus(group, message);
        break;
    case kXmNotify:
        return OnGroupNotify(group, message);
    case kXmGetCheckedButton:
        message->isHandled = 1;
        *static_cast<void**>(message->payload) = group->checkedButton;
        break;
    case kXmSetCheckedButton:
        message->isHandled = 1;
        return XuiRadioGroup_SelectButton(group, *static_cast<void* const*>(message->payload));
    case kXmGetCurrentItem:
    {
        auto* const data = static_cast<XuiCurrentItemData*>(message->payload);
        message->isHandled = 1;
        data->index = XuiControl_GetTabIndex(group->checkedButton);
        data->control = group->checkedButton;
        break;
    }
    case kXmSetCurrentItem:
    {
        message->isHandled = 1;
        void* const button = XuiList_GetItemControl(object, *static_cast<const int32_t*>(message->payload));
        return button ? XuiRadioGroup_SelectButton(group, button) : kXuiErrorNoObject;
    }
    default:
        break;
    }
    return 0;
}
} // namespace

// 0x82A31A48
void XuiButton_PressWithKey(void* control, XuiMessage* message, uint32_t key)
{
    const auto* const data = static_cast<const XuiKeyData*>(message->payload);
    const bool presses = KeyPresses(data->key, key);
    if (XuiButton_IsPressed(control))
    {
        message->isHandled = 1;
        if (presses)
            XuiControl_NotifyPressing(control, data->user, 1);
        return;
    }
    if (!presses)
        return;
    message->isHandled = 1;
    if (data->flags & kKeystrokeRepeat)
        return;
    XuiMessage press{};
    XuiPressData pressData;
    XuiMessage_InitPress(&press, &pressData, data->user);
    pressData.isKeyPress = 1;
    XuiSendMessage(control, &press);
}

int32_t XuiButtonControls_Register()
{
    const void* const zero = XuiDefault_Unsigned(0);
    static const XuiPropDef kButton[] = {
        XuiMakeProp(u"PressKey", kXuiValueUnsigned, offsetof(XuiButtonData, pressKey), XuiDefault_Unsigned(kKeyA))};
    static const XuiPropDef kNavButton[] = {
        XuiMakeProp(u"PressPath", kXuiValueString, offsetof(XuiNavButtonData, pressPath), XuiDefault_EmptyString(), 0x10),
        XuiMakeBoolProp(u"StayVisible", offsetof(XuiNavButtonData, flags), kStaysVisible, XuiDefault_False()),
        XuiMakeProp(u"SrcTransIndex", kXuiValueUnsigned, offsetof(XuiNavButtonData, sourceTransition), zero),
        XuiMakeProp(u"DestTransIndex", kXuiValueUnsigned, offsetof(XuiNavButtonData, destinationTransition), zero),
    };
    static const XuiPropDef kCheckbox[] = {
        XuiMakeProp(u"PressKey", kXuiValueUnsigned, offsetof(XuiCheckboxData, pressKey), XuiDefault_Unsigned(kKeyA))};

    int32_t result = XuiClass_Register(u"XuiLabel", u"XuiControl", XuiLabel_ObjectProc,
                                       XuiInstance_Create<XuiEmptyData>, XuiInstance_Delete<XuiEmptyData>, nullptr, 0,
                                       &g_xuiLabelClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiButton", u"XuiControl", XuiButton_ProcessMessage,
                                   XuiInstance_Create<XuiButtonData>, XuiInstance_Delete<XuiButtonData>, kButton,
                                   static_cast<uint32_t>(std::size(kButton)), &g_xuiButtonClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiNavButton", u"XuiButton", XuiNavButton_ProcessMessage,
                                   XuiInstance_Create<XuiNavButtonData>, XuiNavButton_DestroyInstance, kNavButton,
                                   static_cast<uint32_t>(std::size(kNavButton)), &g_xuiNavButtonClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiBackButton", u"XuiButton", ReturnZero, XuiInstance_Create<XuiEmptyData>,
                                   XuiInstance_Delete<XuiEmptyData>, nullptr, 0, &g_xuiBackButtonClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiCheckbox", u"XuiControl", XuiCheckbox_ProcessMessage,
                                   XuiInstance_Create<XuiCheckboxData>, XuiInstance_Delete<XuiCheckboxData>, kCheckbox,
                                   static_cast<uint32_t>(std::size(kCheckbox)), &g_xuiCheckboxClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiRadioButton", u"XuiControl", XuiCheckbox_ProcessMessage,
                                   XuiInstance_Create<XuiCheckboxData>, XuiInstance_Delete<XuiCheckboxData>, kCheckbox,
                                   static_cast<uint32_t>(std::size(kCheckbox)), &g_xuiRadioButtonClass);
    if (result >= 0)
        result = XuiClass_Register(u"XuiRadioGroup", u"XuiControl", XuiRadioGroup_ProcessMessage,
                                   XuiInstance_Create<XuiRadioGroupData>, XuiInstance_Delete<XuiRadioGroupData>,
                                   nullptr, 0, &g_xuiRadioGroupClass);
    return result;
}
