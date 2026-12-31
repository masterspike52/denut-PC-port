#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>

#include "game/ui.h"
#include "xui/controls.h"

// XuiControl: its visual from the skin and the frames of its states, presses, and navigation between controls.

void* g_xuiControlClass = nullptr;      // 0x82DA348C
void* g_sharedPressedControl = nullptr; // 0x82DAA6F8
void* g_userPressedControls[4] = {};    // 0x82DAA6FC

namespace
{
// A visual state's named frames and the state shown when a visual hasn't got them.
struct VisualState // 16 bytes on the Xbox
{
    int32_t unk00;
    const char16_t* startFrame; // 0x04
    const char16_t* endFrame;   // 0x08
    int32_t fallback;           // 0x0C, or -1
};

// 0x820664E0
const VisualState kVisualStates[] = {
    {0, u"Normal", u"EndNormal", -1},
    {1, u"Focus", u"EndFocus", 0},
    {2, u"KillFocus", u"EndNormal", 0},
    {3, u"NormalDisable", u"EndNormalDisable", 0},
    {4, u"FocusDisable", u"EndFocusDisable", 1},
    {5, u"Press", u"EndPress", 1},
    {6, u"NormalPress", u"EndNormalPress", 5},
    {7, u"NormalCheck", u"EndNormalCheck", 0},
    {8, u"FocusCheck", u"EndFocusCheck", 7},
    {9, u"NormalCheckDisable", u"EndNormalCheckDisable", 7},
    {10, u"FocusCheckDisable", u"EndFocusCheckDisable", 8},
    {11, u"NormalSel", u"EndNormalSel", 0},
    {12, u"NormalSelCheck", u"EndNormalSelCheck", 11},
    {13, u"NormalSelDisable", u"EndNormalSelDisable", 11},
    {14, u"NormalSelCheckDisable", u"EndNormalSelCheckDisable", 13},
    {15, u"ScrollMore", u"EndScrollMore", 0},
    {16, u"Scrolling", u"EndScrolling", 15},
    {17, u"ScrollMoreDisable", u"EndScrollMoreDisable", 15},
    {18, u"InitFocus", u"EndInitFocus", 1},
    {19, u"InitFocusDisable", u"EndInitFocusDisable", 4},
    {20, u"InitFocusCheck", u"EndInitFocusCheck", 8},
    {21, u"InitFocusCheckDisable", u"EndInitFocusCheckDisable", 10},
    {22, u"PressDisable", u"EndPressDisable", 6},
    {23, u"KillFocus", u"EndKillFocus", 2},
};

constexpr uint32_t kKeystrokeShift = 2; // set in a keystroke's flags while Shift is down
constexpr uint32_t kKeystrokeAlt = 8;
constexpr uint32_t kDiscardVisuals = 0x10;

bool SameText(const char16_t* a, const char16_t* b)
{
    return std::u16string_view(a) == std::u16string_view(b);
}

bool IsEmpty(const char16_t* text)
{
    return !text || !*text;
}

XuiControlData* ControlData(void* control)
{
    return static_cast<XuiControlData*>(XuiObject_XuiGetInstance(control, g_xuiControlClass));
}

// Inlined at each use: the outer object is told to show its state.
int32_t SendShowState(const XuiControlData* control)
{
    return XuiControl_SendShowState(XuiGetOuter(control->object));
}

int32_t SendSkinChanged(const XuiControlData* control)
{
    XuiMessage message{};
    XuiMessage_Init(&message, kXmSkinChanged);
    return XuiSendMessage(XuiGetOuter(control->object), &message);
}

// 0x82A26D88. Plays the visual's frames from the start's to the end's, beginning at the initial one.
int32_t XuiControlPlayVisualRange(void* control, const char16_t* start, const char16_t* initial, const char16_t* end,
                                  int32_t loop)
{
    void* visual = nullptr;
    const int32_t result = XuiControlGetVisual(control, &visual);
    if (result < 0)
        return result;

    int32_t startFrame = -1;
    int32_t endFrame = -1;
    XuiElementFindNamedFrame(visual, start, &startFrame);
    XuiElementFindNamedFrame(visual, end, &endFrame);
    if (startFrame < 0 || endFrame < 0)
        return kXuiErrorArgument;
    int32_t initialFrame = startFrame;
    if (initial)
    {
        initialFrame = -1;
        XuiElementFindNamedFrame(visual, initial, &initialFrame);
        if (initialFrame < 0 || initialFrame < startFrame || initialFrame > endFrame)
            return kXuiErrorArgument;
    }
    return XuiElementPlayTimeline(visual, startFrame, initialFrame, endFrame, loop, 1);
}

// 0x82A26E60. Plays the state's frames, or the first of its fallbacks' that the visual has.
int32_t XuiControlState_PlayFallback(void* control, int32_t state)
{
    while (state >= 0)
    {
        const VisualState& frames = kVisualStates[state];
        if (XuiControlPlayVisualRange(control, frames.startFrame, nullptr, frames.endFrame, 1) >= 0)
            return 0;
        state = frames.fallback;
    }
    return kXuiErrorNoFrames;
}

// 0x82A2DDE8
void XuiControl_ShowState(XuiControlData* control, const XuiShowStateData* data)
{
    void* visual = nullptr;
    XuiControlGetVisual(control->object, &visual);
    if (!visual)
        return;
    const bool enabled = (control->flags & kControlEnabled) != 0;
    const bool focus = data->focusChanged ? data->hasFocus != 0 : XuiElementContainsFocus(control->object);
    const char16_t* start = nullptr;
    const char16_t* end = nullptr;
    if (focus)
    {
        if (data->focusChanged && XuiElementInitFocusInProgress())
        {
            start = enabled ? u"InitFocus" : u"InitFocusDisable";
            end = enabled ? u"EndInitFocus" : u"EndInitFocusDisable";
        }
        else
        {
            start = enabled ? u"Focus" : u"FocusDisable";
            end = enabled ? u"EndFocus" : u"EndFocusDisable";
        }
    }
    else if (!enabled)
    {
        start = u"NormalDisable";
        end = u"EndNormalDisable";
    }
    else
    {
        start = data->focusChanged ? u"KillFocus" : u"Normal";
        end = data->focusChanged ? u"EndKillFocus" : u"EndNormal";
    }
    XuiControlPlayStateFrames(control->object, start, end, nullptr, nullptr);
}

// 0x821DA0D0
void XuiControl_RemoveVisual(XuiControlData* control)
{
    void* visual = nullptr;
    XuiControlGetVisual(control->object, &visual);
    if (visual)
        XuiDestroyObject(visual);
    control->flags &= ~kControlVisualApplied;
}

// 0x821EE2D0. Gives the control the skin's visual that "Visual" names, or the one named like its class or a base of it.
int32_t XuiControl_ApplyVisual(XuiControlData* control)
{
    XuiControl_RemoveVisual(control);
    const char16_t* const prefix = XuiElementGetVisualPrefix(control->object);
    const uint32_t flags = XuiElementIsNotRunning(control->object) != 0;

    void* visual = nullptr;
    if (!IsEmpty(control->visualName) && XuiVisual_Create(control->visualName, prefix, &visual, flags) == kXuiErrorNoVisual)
        return kXuiErrorNoVisual;
    void* object = XuiGetOuter(control->object);
    while (!visual && object)
    {
        const auto* const objectClass = static_cast<const XuiClassRecord*>(XuiGetObjectClass(object));
        if (!objectClass)
            return kXuiErrorNoObject;
        if (XuiVisual_Create(objectClass->name.c_str(), prefix, &visual, flags) == kXuiErrorNoVisual)
            return kXuiErrorNoVisual;
        void* base = nullptr;
        XuiGetBaseObject(object, &base);
        object = base;
    }
    if (!visual)
        return kXuiErrorNoFrames;

    void* first = nullptr;
    XuiElementGetFirstChild(control->object, &first);
    XuiSetLoading(1);
    const int32_t result = XuiElementInsertChild(control->object, visual, nullptr, first);
    XuiSetLoading(0);
    if (result < 0)
        return kXuiErrorNoVisual;
    control->flags |= kControlVisualApplied;
    return XuiElementInit(visual, nullptr);
}

// 0x82A31600. Message 2021: presses the control unless one of its parents won't have it.
void XuiControl_Press(XuiControlData* control, XuiMessage* message)
{
    auto* const press = static_cast<XuiPressData*>(message->payload);
    void* const outer = XuiGetOuter(control->object);
    message->isHandled = 1;
    void* visual = nullptr;
    if (XuiControlIsEnabled(outer))
    {
        if (XuiButton_IsPressed(outer))
        {
            XuiControl_NotifyPressing(outer, press->user, 1);
            return;
        }
        if (XuiControl_NotifyPressing(outer, press->user, 0))
            return;
        press->wasPressed = 1;
        if (press->isKeyPress)
            XuiFocus_SetPressedControl(outer, 1, press->user);
        XuiControl_SetPressed(outer, 1);
        XuiControl_SetChecked(outer, XuiControl_IsChecked(outer) == 0);
        XuiControlGetVisual(outer, &visual);
        if (!visual)
        {
            XuiControl_NotifyPressed(outer, press->user);
            XuiControl_SetPressed(outer, 0);
            XuiFocus_SetPressedControl(outer, 0, press->user);
            return;
        }
    }
    else
    {
        XuiControlGetVisual(outer, &visual);
        if (!visual)
            return;
        int32_t start = -1;
        int32_t end = -1;
        XuiElementFindNamedFrame(visual, u"PressDisable", &start);
        XuiElementFindNamedFrame(visual, u"EndPressDisable", &end);
        if (start < 0 || end < 0)
            return;
        press->wasPressed = 1;
        if (press->isKeyPress)
            XuiFocus_SetPressedControl(outer, 1, press->user);
        XuiControl_SetPressed(outer, 1);
    }
    control->pressUser = press->user;
    XuiControl_SendShowState(outer);
}

// 0x822299E8. Message 15: lets the control go once its pressed frames ended, which is when the press counts.
void XuiControl_FinishPress(XuiControlData* control)
{
    void* const outer = XuiGetOuter(control->object);
    if (!XuiButton_IsPressed(outer))
        return;
    XuiControl_SetPressed(outer, 0);
    XuiFocus_SetPressedControl(outer, 0, control->pressUser);
    if (XuiControlIsEnabled(outer))
        XuiControl_NotifyPressed(outer, control->pressUser);
    XuiControl_SendShowState(outer);

    void* visual = nullptr;
    XuiControlGetVisual(outer, &visual);
    if (!visual)
        return;
    XuiTimeline* timeline = nullptr;
    XuiElementGetTimeline(visual, &timeline);
    if (timeline)
        XuiTimeline_ShowEnd(timeline);
}

// Moves the focus that's in the control to the element, for the same user.
void MoveFocus(const XuiControlData* control, void* to)
{
    void* const focus = XuiElementGetFocusInside(control->object);
    XuiElement_FocusForUser(to, focus ? XuiElementGetFocusUser(focus) : kXuiAnyUser);
}

// Message 36: an arrow key or Tab navigates.
void NavigateWithKey(XuiControlData* control, XuiMessage* message)
{
    const auto* const key = static_cast<const XuiKeyData*>(message->payload);
    if (!XuiElementContainsFocus(control->object))
        return;
    uint32_t direction = 0;
    bool tab = false;
    const uint32_t back = (key->flags & kKeystrokeShift) != 0;
    switch (XuiInput_GetNavDirection(key, 0))
    {
    case kXuiKeyLeft:
        direction = kXuiNavigateLeft;
        break;
    case kXuiKeyRight:
        direction = kXuiNavigateRight;
        break;
    case kXuiKeyUp:
        direction = kXuiNavigateUp;
        break;
    case kXuiKeyDown:
        direction = kXuiNavigateDown;
        break;
    case kXuiKeyTab:
        tab = true;
        direction = kXuiNavigateTabForward + back;
        break;
    default:
        return;
    }

    XuiMessage navigate{};
    XuiNavigateData data;
    void* const outer = XuiGetOuter(control->object);
    XuiMessage_InitNavigate(&navigate, &data, direction, outer);
    XuiSendMessage(outer, &navigate);
    if (navigate.isHandled)
    {
        message->isHandled = 1;
        if (!data.isStopped)
            MoveFocus(control, data.target);
        return;
    }
    if (!tab)
        return;
    message->isHandled = 1;
    XuiMessage enter{};
    XuiMessage_InitGetTabStopControl(&enter, &data, back, outer);
    XuiSendMessage(outer, &enter);
    if (enter.isHandled && !data.isStopped)
        MoveFocus(control, data.target);
}

// Message 2022: a navigation from the control goes to its parents first, then along its own Nav properties.
int32_t Navigate(XuiControlData* control, XuiMessage* message)
{
    auto* const data = static_cast<XuiNavigateData*>(message->payload);
    if (XuiGetClassObject(data->source, g_xuiControlClass) != control->object)
        return 0;
    void* parent = nullptr;
    XuiElementGetParent(control->object, &parent);
    if (parent)
    {
        const int32_t result = XuiSendMessage(parent, message);
        if (result < 0)
            return result;
    }
    if (message->isHandled)
        return 0;
    data->target = XuiControl_FindNavigation(control->object, data->direction, 0, 1);
    if (!data->target)
        return 0;
    message->isHandled = 1;
    if (data->target == XuiGetOuter(data->source))
        data->isStopped = 1;
    return 0;
}

// Messages 12 and 13: shows the change and tells the parents.
void ChangeFocus(XuiControlData* control, XuiMessage* message, bool gained)
{
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    message->isHandled = 1;
    void* const outer = XuiGetOuter(control->object);
    XuiControl_SendShowFocusState(outer, gained);
    XuiMessage notify{};
    XuiNotifyData data;
    void* other = nullptr;
    if (gained)
        XuiMessage_InitSetFocusNotify(&notify, &data, &other, outer, focus->otherElement);
    else
        XuiMessage_InitKillFocusNotify(&notify, &data, &other, outer, focus->otherElement);
    void* parent = nullptr;
    XuiElementGetParent(outer, &parent);
    XuiBubbleMessage(parent, &notify);
}

// The error for a text or image of an item or association, which a plain control hasn't got.
int32_t CheckOwnValue(int32_t item, int32_t association)
{
    if (item)
        return kXuiErrorItem;
    return association ? kXuiErrorAssociation : 0;
}

// Messages 2015 to 2018 and 2043: the control's text and image.
int32_t TextOrImage(XuiControlData* control, XuiMessage* message)
{
    int32_t result = 0;
    switch (message->id)
    {
    case kXmControlGetText:
    {
        auto* const text = static_cast<XuiGetTextData*>(message->payload);
        result = CheckOwnValue(text->itemIndex, text->association);
        if (result < 0)
            return result;
        text->text = control->text;
        text->pointSize = control->pointSize;
        break;
    }
    case kXmControlSetText:
    {
        const auto* const text = static_cast<const XuiGetTextData*>(message->payload);
        result = CheckOwnValue(text->itemIndex, text->association);
        if (result < 0)
            return result;
        const bool same = control->text && text->text ? SameText(control->text, text->text)
                                                        : control->text == text->text;
        if (same)
            break;
        if (++control->textRevision == 0)
            control->textRevision = 1;
        result = XuiClass_XuiCopyString(&control->text, text->text);
        if (result < 0)
            return result;
        break;
    }
    case kXmControlGetImage:
    {
        auto* const image = static_cast<XuiGetImageData*>(message->payload);
        result = CheckOwnValue(image->itemIndex, image->association);
        if (result < 0)
            return result;
        image->path = control->imagePath;
        break;
    }
    case kXmControlSetImage:
    {
        const auto* const image = static_cast<const XuiSetImageData*>(message->payload);
        result = CheckOwnValue(static_cast<int32_t>(image->itemIndex), static_cast<int32_t>(image->association));
        if (result < 0)
            return result;
        result = XuiClass_XuiCopyString(&control->imagePath, image->path);
        if (result < 0)
            return result;
        break;
    }
    default:
    {
        auto* const source = static_cast<XuiHtmlSourceData*>(message->payload);
        result = CheckOwnValue(source->itemIndex, source->association);
        if (result < 0)
            return result;
        source->revision = control->textRevision;
        source->text = control->text;
        break;
    }
    }
    message->isHandled = 1;
    return 0;
}

// Sets or clears the flag as the message's number says.
void SetFlag(XuiControlData* control, XuiMessage* message, uint32_t flag)
{
    message->isHandled = 1;
    if (*static_cast<const int32_t*>(message->payload))
        control->flags |= flag;
    else
        control->flags &= ~flag;
}

// Message 2009: the child with the tab index asked for.
void FindChildByTabIndex(const XuiControlData* control, XuiMessage* message)
{
    auto* const data = static_cast<XuiCurrentItemData*>(message->payload);
    message->isHandled = 1;
    data->control = nullptr;
    void* child = nullptr;
    XuiElementGetFirstChild(control->object, &child);
    while (child)
    {
        if (XuiControl_GetTabIndex(child) == data->index)
        {
            data->control = child;
            return;
        }
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
}

// 0x82229188
int32_t XuiControl_ProcessMessage(void* object, XuiMessage* message, void* instance)
{
    auto* const control = static_cast<XuiControlData*>(instance);
    switch (message->id)
    {
    case kXmRender:
    case kXmPreRender:
        if (!(control->flags & kControlVisualApplied))
            SendSkinChanged(control);
        break;
    case kXmInitResources:
        if (!(control->flags & kControlVisualApplied))
            return SendSkinChanged(control);
        break;
    case kXmSkinChanged:
        message->isHandled = 1;
        if (!XuiIsLoading())
        {
            const int32_t result = XuiControl_ApplyVisual(control);
            if (result < 0)
                return result;
            SendShowState(control);
        }
        break;
    case kXmDestroy:
        XuiControl_RemoveVisual(control);
        break;
    case kXmWantFocus:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = XuiElementGetShowState(XuiGetOuter(object))
            && !XuiControl_FocusDisabledAbove(XuiGetOuter(object), 1);
        break;
    case kXmSetFocus:
    case kXmKillFocus:
        ChangeFocus(control, message, message->id == kXmSetFocus);
        break;
    case kXmTimelineEnd:
        XuiControl_FinishPress(control);
        break;
    case kXmSetShowState:
    {
        void* base = nullptr;
        XuiGetBaseObject(object, &base);
        XuiSendMessage(base, message);
        if (!XuiElementGetShowState(XuiGetOuter(object)) && XuiElementHasFocus(object))
        {
            void* parent = nullptr;
            XuiElementGetParent(object, &parent);
            XuiElement_FocusForUser(parent, XuiElementGetFocusUser(object));
        }
        break;
    }
    case kXmChildSaving:
    {
        auto* const child = static_cast<XuiChildSavingData*>(message->payload);
        void* parent = nullptr;
        XuiElementGetParent(child->child, &parent);
        if (parent == XuiGetOuter(object) && XuiGetClassObject(XuiGetOuter(child->child), g_xuiVisualClass))
        {
            message->isHandled = 1;
            child->answer = 1;
        }
        break;
    }
    case kXmKeyDown:
        NavigateWithKey(control, message);
        break;
    case kXmDiscardResources:
        if (*static_cast<const uint32_t*>(message->payload) & kDiscardVisuals)
        {
            void* const outer = XuiGetOuter(object);
            if (XuiButton_IsPressed(outer))
            {
                XuiFocus_Forget(outer);
                XuiControl_SetPressed(outer, 0);
            }
            XuiControl_RemoveVisual(control);
        }
        break;
    case kXmControlGetEnable:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = (control->flags & kControlEnabled) != 0;
        break;
    case kXmControlSetEnable:
        SetFlag(control, message, kControlEnabled);
        if (!XuiIsLoading())
            SendShowState(control);
        break;
    case kXmShowVisualState:
        message->isHandled = 1;
        XuiControl_ShowState(control, static_cast<const XuiShowStateData*>(message->payload));
        break;
    case kXmGetItemControl:
        FindChildByTabIndex(control, message);
        break;
    case kXmControlGetText:
    case kXmControlSetText:
    case kXmControlGetImage:
    case kXmControlSetImage:
    case kXmGetHtmlSource:
        return TextOrImage(control, message);
    case kXmPress:
        XuiControl_Press(control, message);
        break;
    case kXmNavigate:
        return Navigate(control, message);
    case kXmControlGetPressed:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = (control->flags & kControlPressed) != 0;
        break;
    case kXmControlSetPressed:
        SetFlag(control, message, kControlPressed);
        break;
    default:
        break;
    }
    return 0;
}

// 0x82A18E78
int32_t XuiControl_DestroyInstance(void* instance)
{
    auto* const control = static_cast<XuiControlData*>(instance);
    if (!control)
        return 0;
    for (char16_t* const text : {control->classOverride, control->visualName, control->navLeft, control->navRight, control->navUp,
                                 control->navDown, control->navTabForward, control->navTabBackward, control->text, control->imagePath})
        XuiFree(text);
    delete control;
    return 0;
}

// 0x82A31798
int32_t XuiControl_SetVisual(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiControlData* const control = ControlData(object);
    if (!control)
        return kXuiErrorNoObject;
    if (value->type != kXuiValueString)
        return kXuiErrorArgument;
    const char16_t* const name = XuiValue_String(value);
    if (control->visualName && name ? SameText(control->visualName, name) : control->visualName == name)
        return 0;
    const int32_t result = XuiClass_XuiCopyString(&control->visualName, name);
    if (result < 0)
        return result;
    SendSkinChanged(control);
    return 0;
}

// 0x82A31888
int32_t XuiControl_SetEnabled(uint32_t, void* object, const XUIElementPropVal* value)
{
    if (value->type != kXuiValueBool)
        return kXuiErrorArgument;
    XuiControl_XuiMessage(XuiGetOuter(object), static_cast<int32_t>(XuiValue_Number(value)));
    return 0;
}

// 0x82A1D260
int32_t XuiControl_GetText(uint32_t, void* object, XUIElementPropVal* value)
{
    XUIElementPropVal_SetString(value, XuiSend_XM_CONTROL_GET_TEXT(object));
    return 0;
}

// 0x82A1D238
int32_t XuiControl_SetText(uint32_t, void* object, const XUIElementPropVal* value)
{
    if (value->type != kXuiValueString)
        return kXuiErrorArgument;
    return XuiControlSetText(object, XuiValue_String(value));
}

// 0x82A26900. Follows the Nav properties in the direction, over controls that are hidden or can't be used.
void* XuiControl_FollowNavigation(void* from, void* control, uint32_t direction, int32_t onlyEnabled, int32_t onlyShown)
{
    XuiControlData* const data = ControlData(control);
    if (!data || (data->flags & kControlNavigating))
        return nullptr;
    data->flags |= kControlNavigating;

    const char16_t* const paths[] = {data->navUp, data->navDown, data->navLeft, data->navRight, data->navTabForward, data->navTabBackward};
    const char16_t* const path = direction < std::size(paths) ? paths[direction] : nullptr;
    void* next = nullptr;
    if (!IsEmpty(path))
    {
        void* parent = nullptr;
        XuiElementGetParent(control, &parent);
        if (parent)
            next = XuiElement_FindByPath(parent, path);
        if (next && next != XuiGetOuter(from)
            && ((onlyShown && !XuiElementGetShowState(next)) || (onlyEnabled && !XuiControlIsEnabled(next))
                || XuiElement_IsFocusRecursionDisabled(next)))
            next = XuiControl_FollowNavigation(from, next, direction, onlyEnabled, onlyShown);
    }
    data->flags &= ~kControlNavigating;
    return next;
}
} // namespace

// 0x821EF288. Its visual is its first child.
int32_t XuiControlGetVisual(void* control, void** visual)
{
    if (!visual)
        return kXuiErrorArgument;
    *visual = nullptr;
    void* const object = XuiGetClassObject(control, g_xuiControlClass);
    if (!object)
        return kXuiErrorNoObject;
    void* child = nullptr;
    XuiElementGetFirstChild(object, &child);
    if (!child || !XuiGetClassObject(child, g_xuiVisualClass))
        return kXuiErrorNoListItem;
    *visual = child;
    return 0;
}

// 0x82A24A60
int32_t XuiControl_HasUnfocusedInput(void* control)
{
    const XuiControlData* const data = ControlData(control);
    return data && (data->flags & kControlUnfocusedInput);
}

// 0x82240480
int32_t XuiControl_ApplyVisualFromHandle(void* control)
{
    XuiControlData* const data = ControlData(control);
    return data ? XuiControl_ApplyVisual(data) : kXuiErrorNoElement;
}

// 0x82A249D0
int32_t XuiControl_GetTabIndex(void* control)
{
    const XuiControlData* const data = ControlData(control);
    return data ? data->tabIndex : -1;
}

// 0x82A24A10
int32_t XuiControl_SetTabIndex(void* control, int32_t index)
{
    XuiControlData* const data = ControlData(control);
    if (!data)
        return kXuiErrorNoElement;
    data->tabIndex = index;
    return 0;
}

// 0x82A248F8. The data is always that of a state shown without a change of focus.
int32_t XuiControlShowState(void* control)
{
    XuiControlData* const data = ControlData(control);
    if (!data)
        return kXuiErrorNoElement;
    const XuiShowStateData state = {};
    XuiControl_ShowState(data, &state);
    return 0;
}

// 0x82A24958
int32_t XuiControlShowFocusState(void* control, int32_t focus)
{
    XuiControlData* const data = ControlData(control);
    if (!data)
        return kXuiErrorNoElement;
    const XuiShowStateData state = {1, focus, 0, 0};
    XuiControl_ShowState(data, &state);
    return 0;
}

// 0x82A26ED8
int32_t XuiControlPlayStateFrames(void* control, const char16_t* start, const char16_t* end, const char16_t* start2,
                                  const char16_t* end2)
{
    if (!control || !start || !end)
        return kXuiErrorArgument;
    if (XuiControlPlayVisualRange(control, start, nullptr, end, 1) >= 0)
        return 0;
    if (start2 && end2)
        return XuiControlPlayStateFrames(control, start2, end2, nullptr, nullptr);
    for (const VisualState& state : kVisualStates)
    {
        if (SameText(start, state.startFrame) && SameText(end, state.endFrame))
            return XuiControlState_PlayFallback(control, state.fallback);
    }
    return kXuiErrorNoFrames;
}

// 0x82A24670. A kXuiKey for the pad's and keyboard's navigation keys, or 0.
int32_t XuiInput_GetNavDirection(const void* key, int32_t keyboard)
{
    const auto* const data = static_cast<const XuiKeyData*>(key);
    if (data->flags & kKeystrokeAlt)
        return 0;
    const bool keys = keyboard || !(g_xuiInitFlags & 1);
    switch (data->key)
    {
    case 0x5823:
    case 0x5812:
        return kXuiKeyLeft;
    case 0x25: // VK_LEFT
        return keys ? kXuiKeyLeft : 0;
    case 0x5822:
    case 0x5813:
        return kXuiKeyRight;
    case 0x27: // VK_RIGHT
        return keys ? kXuiKeyRight : 0;
    case 0x5820:
    case 0x5810:
        return kXuiKeyUp;
    case 0x26: // VK_UP
        return keys ? kXuiKeyUp : 0;
    case 0x5821:
    case 0x5811:
        return kXuiKeyDown;
    case 0x28: // VK_DOWN
        return keys ? kXuiKeyDown : 0;
    case 0x09: // VK_TAB
        return keys ? kXuiKeyTab : 0;
    case 0x5806:
        return kXuiKeyPageUp;
    case 0x21: // VK_PRIOR
        return keys ? kXuiKeyPageUp : 0;
    case 0x5807:
        return kXuiKeyPageDown;
    case 0x22: // VK_NEXT
        return keys ? kXuiKeyPageDown : 0;
    default:
        return 0;
    }
}

// 0x82A24528. The Xbox has four users, so any other gets the shared one.
void** XuiFocus_GetPressedControlSlot(uint8_t user)
{
    return g_usersShareFocus || user >= std::size(g_userPressedControls) ? &g_sharedPressedControl : &g_userPressedControls[user];
}

// 0x82A24568
int32_t XuiFocus_SetPressedControl(void* control, int32_t pressed, uint8_t user)
{
    void* const outer = XuiGetOuter(control);
    void** const held = XuiFocus_GetPressedControlSlot(user);
    if (pressed)
        *held = outer;
    else if (*held == outer)
        *held = nullptr;
    return 0;
}

// 0x82A24600
void XuiFocus_Forget(void* control)
{
    void* const outer = XuiGetOuter(control);
    if (g_sharedPressedControl == outer)
        g_sharedPressedControl = nullptr;
    for (void*& held : g_userPressedControls)
    {
        if (held == outer)
            held = nullptr;
    }
}

// 0x82A2E098
void* XuiHtmlPresenter_ParentControl(void* element)
{
    while (element)
    {
        void* parent = nullptr;
        XuiElementGetParent(element, &parent);
        if (parent && XuiGetClassObject(parent, g_xuiControlClass))
            return XuiGetOuter(parent);
        element = parent;
    }
    return nullptr;
}

// 0x82A48638
void* XuiElement_FindByPath(void* element, const char16_t* path)
{
    std::u16string_view rest(path);
    while (true)
    {
        const size_t separator = rest.find(u'\\');
        const std::u16string id(rest.substr(0, separator));
        void* next = nullptr;
        if (id == u"..")
            XuiElementGetParent(element, &next);
        else
            XuiElementGetChildById(element, id.c_str(), &next);
        if (!next || separator == std::u16string_view::npos)
            return next;
        element = next;
        rest.remove_prefix(separator + 1);
    }
}

// 0x82A26FE0
void* XuiControl_FindNavigation(void* control, uint32_t direction, int32_t onlyEnabled, int32_t onlyShown)
{
    return control ? XuiControl_FollowNavigation(control, control, direction, onlyEnabled, onlyShown) : nullptr;
}

// 0x82A2DFC8
void XuiScene_NumberControl(void* parent, void* control, int32_t* next)
{
    const XuiElementData* const element = XuiElement_FromHandle(control);
    if (element && !element->next)
        XuiControl_SetTabIndex(control, (*next)++);
    else
        *next = XuiScene_NumberAllControls(parent);
}

// 0x82A2DF68
int32_t XuiScene_NumberAllControls(void* parent)
{
    int32_t count = 0;
    void* child = nullptr;
    XuiElementGetFirstChild(parent, &child);
    while (child)
    {
        XuiControl_SetTabIndex(child, count++);
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
    return count;
}

// 0x8254B0F0
void XuiElement_SetNavUpDown(void* element, const char16_t* up, const char16_t* down)
{
    const auto set = [element](const char16_t* name, const char16_t* path) {
        XUIElementPropVal value{};
        XUIElementPropVal_Init(&value);
        XUIElementPropVal_SetString(&value, path);
        uint32_t id = 0;
        XuiObjectGetPropertyId(element, name, &id);
        XuiObjectSetProperty(element, id, 0, &value);
        XUIElementPropVal_Clear(&value);
    };
    set(u"NavUp", up);
    set(u"NavDown", down);
}

// Each group of classes needs the ones before it as their bases.
int32_t XuiControls_Register()
{
    using Data = XuiControlData;
    const void* const none = XuiDefault_EmptyString();
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"ClassOverride", kXuiValueString, offsetof(Data, classOverride), none, 8),
        XuiMakeProp(u"Visual", kXuiValueString, offsetof(Data, visualName), none, 0, XuiControl_SetVisual),
        XuiMakeBoolProp(u"Enabled", offsetof(Data, flags), kControlEnabled, XuiDefault_True(), XuiControl_SetEnabled),
        XuiMakeBoolProp(u"UnfocusedInput", offsetof(Data, flags), kControlUnfocusedInput, XuiDefault_False()),
        XuiMakeProp(u"NavLeft", kXuiValueString, offsetof(Data, navLeft), none),
        XuiMakeProp(u"NavRight", kXuiValueString, offsetof(Data, navRight), none),
        XuiMakeProp(u"NavUp", kXuiValueString, offsetof(Data, navUp), none),
        XuiMakeProp(u"NavDown", kXuiValueString, offsetof(Data, navDown), none),
        XuiMakeProp(u"NavTabForward", kXuiValueString, offsetof(Data, navTabForward), none),
        XuiMakeProp(u"NavTabBackward", kXuiValueString, offsetof(Data, navTabBackward), none),
        XuiMakeProp(u"Text", kXuiValueString, offsetof(Data, text), none, 4, XuiControl_SetText, XuiControl_GetText),
        XuiMakeProp(u"PointSize", kXuiValueFloat, offsetof(Data, pointSize), XuiDefault_Float(-1.0f), 6),
        XuiMakeProp(u"ImagePath", kXuiValueString, offsetof(Data, imagePath), none, 0x10),
    };
    int32_t result = XuiClass_Register(u"XuiControl", u"XuiElement", XuiControl_ProcessMessage,
                                       XuiInstance_Create<Data>, XuiControl_DestroyInstance, kProperties,
                                       static_cast<uint32_t>(std::size(kProperties)), &g_xuiControlClass);
    for (const auto registerClasses : {XuiButtonControls_Register, XuiPresenters_Register, XuiListControls_Register,
                                       XuiRangeControls_Register, XuiEditControls_Register, XuiComboControls_Register})
    {
        if (result < 0)
            return result;
        result = registerClasses();
    }
    return result;
}

// Derived classes go before their bases.
void XuiControls_Unregister()
{
    XuiClass_Unregister(u"XuiNineGrid", &g_xuiNineGridClass);
    XuiClass_Unregister(u"XuiImage", &g_xuiImageClass);
    XuiClass_Unregister(u"XuiImagePresenter", &g_xuiImagePresenterClass);
    XuiClass_Unregister(u"XuiTextPresenter", &g_xuiTextPresenterClass);
    XuiClass_Unregister(u"XuiCaret", &g_xuiCaretClass);
    XuiClass_Unregister(u"XuiEdit", &g_xuiEditClass);
    XuiClass_Unregister(u"XuiSlider", &g_xuiSliderClass);
    XuiClass_Unregister(u"XuiProgressBar", &g_xuiProgressBarClass);
    XuiClass_Unregister(u"XuiComboBoxList", &g_xuiComboBoxListClass);
    XuiClass_Unregister(u"XuiComboBox", &g_xuiComboBoxClass);
    XuiClass_Unregister(u"XuiCommonList", &g_xuiCommonListClass);
    XuiClass_Unregister(u"XuiList", &g_xuiListClass);
    XuiClass_Unregister(u"XuiScrollBar", &g_xuiScrollBarClass);
    XuiClass_Unregister(u"XuiScrollEnd", &g_xuiScrollEndClass);
    XuiClass_Unregister(u"XuiListItem", &g_xuiListItemClass);
    XuiClass_Unregister(u"XuiRadioGroup", &g_xuiRadioGroupClass);
    XuiClass_Unregister(u"XuiRadioButton", &g_xuiRadioButtonClass);
    XuiClass_Unregister(u"XuiCheckbox", &g_xuiCheckboxClass);
    XuiClass_Unregister(u"XuiBackButton", &g_xuiBackButtonClass);
    XuiClass_Unregister(u"XuiNavButton", &g_xuiNavButtonClass);
    XuiClass_Unregister(u"XuiButton", &g_xuiButtonClass);
    XuiClass_Unregister(u"XuiLabel", &g_xuiLabelClass);
    XuiClass_Unregister(u"XuiControl", &g_xuiControlClass);
}
