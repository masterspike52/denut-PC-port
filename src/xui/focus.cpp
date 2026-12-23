#include <cstring>
#include <iterator>

#include "platform/platform.h"
#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

int32_t g_usersShareFocus = 1;

namespace
{
constexpr int32_t kXuiErrorNotFocusable = static_cast<int32_t>(0x80300014u);

void* g_sharedFocus = nullptr;  // 0x82DAA740
void* g_userFocus[4] = {};      // 0x82DAA744
int32_t g_initFocusDepth = 0;   // 0x82DAA70C

void** FocusOf(uint8_t user)
{
    if (user < std::size(g_userFocus))
        return &g_userFocus[user];
    return user == kXuiAnyUser ? &g_sharedFocus : nullptr;
}

XuiMessage MakeMessage(uint32_t id, void* data, uint32_t size)
{
    XuiMessage message;
    XuiObject_XuiMessage_82A661E0(&message, id);
    message.dataSize = size; // XuiObject_XuiMessageSetData would clear the data
    message.payload = data;
    return message;
}

// Whether a focus search may stop at the element, and what it finds there.
bool TakesSearchedFocus(void* element, uint32_t direction, int32_t enabledOnly, int32_t shownOnly, void** found)
{
    if (shownOnly && !XuiElementIsShown_82A25F30(element))
        return false;
    if (enabledOnly && !XuiControlIsEnabled(element))
        return false;
    if (XuiElement_IsFocusRecursionDisabled(element))
        return false;
    void* const outer = XuiGetOuter(element);
    XuiMessage message;
    XuiNavigateData data;
    XuiMsgInit_XM_2048(&message, &data, direction, outer);
    XuiSendMessage(outer, &message);
    if (message.isHandled && !data.isStopped)
    {
        *found = data.target;
        return true;
    }
    *found = outer;
    return XuiElement_IsFocusableControl(outer) != 0;
}

// 0x82A27F38 and, from the last child back, 0x82A28030.
void* SearchChildren(void* element, bool forward, int32_t enabledOnly, int32_t shownOnly)
{
    void* child = nullptr;
    if (forward)
        XuiElementGetFirstChild(element, &child);
    else
        XuiElementGetLastChild(element, &child);
    while (child)
    {
        void* found = nullptr;
        if (TakesSearchedFocus(child, forward ? 2 : 3, enabledOnly, shownOnly, &found))
            return found;
        void* const last = child;
        child = nullptr;
        if (forward)
            XuiElementGetNext(last, &child);
        else
            XuiElement_util_82A25000(last, &child);
    }
    return nullptr;
}

// 0x82A28128 and, backwards, 0x82A28248: its siblings, then its parents', and at the end around from the root.
void* SearchSiblings(void* element, bool forward, int32_t enabledOnly, int32_t shownOnly)
{
    while (true)
    {
        void* sibling = element;
        while (true)
        {
            void* const last = sibling;
            sibling = nullptr;
            if (forward)
                XuiElementGetNext(last, &sibling);
            else
                XuiElement_util_82A25000(last, &sibling);
            if (!sibling)
                break;
            void* found = nullptr;
            if (TakesSearchedFocus(sibling, forward ? 2 : 3, enabledOnly, shownOnly, &found))
                return found;
        }
        void* parent = nullptr;
        XuiElementGetParent(element, &parent);
        if (!parent)
            return SearchChildren(element, forward, enabledOnly, shownOnly);
        element = parent;
    }
}

// 0x82A24460
void XuiElement_EnableInput(XuiElementData* element, int32_t enable)
{
    constexpr uint32_t kElementInputDisabled = 4;
    if (enable)
        element->flags &= ~kElementInputDisabled;
    else
        element->flags |= kElementInputDisabled;
    for (XuiElementData* child = element->firstChild; child; child = child->next)
        XuiElement_EnableInput(child, enable);
}
} // namespace

void XuiFocus_Init()
{
    XuiFocus_Uninit();
}

void XuiFocus_Uninit()
{
    g_usersShareFocus = 1;
    g_sharedPressedControl = nullptr;
    g_sharedFocus = nullptr;
    for (size_t i = 0; i < std::size(g_userFocus); ++i)
    {
        g_userPressedControls[i] = nullptr;
        g_userFocus[i] = nullptr;
    }
    g_initFocusDepth = 0;
}

// 0x82259E08
void* XuiComboBox_util()
{
    return g_sharedFocus;
}

// 0x82263290
void* XuiElementGetUserFocus(uint8_t user)
{
    void** const focus = FocusOf(user);
    return focus ? *focus : nullptr;
}

// 0x82A247B8
bool XuiElementHasFocus(void* element)
{
    void* const outer = XuiGetOuter(element);
    if (!outer)
        return false;
    if (g_sharedFocus == outer)
        return true;
    for (void* const focus : g_userFocus)
    {
        if (focus == outer)
            return true;
    }
    return false;
}

// 0x82A24830. 254 when nobody has it there.
uint8_t XuiElementGetFocusUser(void* element)
{
    void* const outer = XuiGetOuter(element);
    if (outer && g_sharedFocus == outer)
        return kXuiAnyUser;
    for (uint8_t user = 0; user < std::size(g_userFocus); ++user)
    {
        if (outer && g_userFocus[user] == outer)
            return user;
    }
    return 254;
}

// 0x82A27CA8
int32_t XuiElementSetUserFocus(void* element, uint8_t user)
{
    void** const slot = FocusOf(user);
    if (!slot)
        return kXuiErrorArgument;
    void* const outer = XuiGetOuter(element);
    if (outer && user != kXuiAnyUser)
    {
        for (uint8_t other = 0; other < std::size(g_userFocus); ++other)
        {
            if (other != user && g_userFocus[other] == outer)
                return kXuiErrorArgument;
        }
    }
    if (outer)
    {
        if (user == kXuiAnyUser)
        {
            g_usersShareFocus = 1;
            for (uint8_t other = 0; other < std::size(g_userFocus); ++other)
            {
                g_userPressedControls[other] = nullptr;
                if (g_userFocus[other])
                    XuiElementSetUserFocus(nullptr, other);
            }
        }
        else
        {
            g_usersShareFocus = 0;
            g_sharedPressedControl = nullptr;
            if (g_sharedFocus)
                XuiElementSetUserFocus(nullptr, kXuiAnyUser);
        }
        int32_t focusable = 0;
        const int32_t result = XuiElementIsFocusable(outer, &focusable);
        if (result < 0)
            return result;
        if (!focusable)
            return kXuiErrorNotFocusable;
    }

    void* const old = *slot;
    if (old)
    {
        XuiFocusData data{outer, user};
        XuiMessage message = MakeMessage(kXmKillFocus, &data, sizeof(data));
        XuiSendMessage(old, &message);
    }
    *slot = outer;
    if (!outer)
        return kXuiOk;
    XuiFocusData data{old, user};
    XuiMessage message = MakeMessage(kXmSetFocus, &data, sizeof(data));
    XuiSendMessage(outer, &message);
    if (message.isHandled)
        return kXuiOk;
    *slot = nullptr;
    return kXuiErrorFail;
}

// 0x82A28368
int32_t j_XuiElementSetUserFocus(void* object, uint8_t user)
{
    return XuiElementSetUserFocus(object, user);
}

// 0x82A24798
int32_t XuiElementInitFocusInProgress()
{
    return g_initFocusDepth > 0;
}

// 0x82A293C0
int32_t XuiElementInitFocus(void* element, uint8_t user, int32_t force)
{
    if (force)
        ++g_initFocusDepth;
    void* const outer = XuiGetOuter(element);
    int32_t wants = 0;
    XuiMessage message = MakeMessage(kXmWantFocus, &wants, sizeof(wants));
    int32_t result = XuiSendMessage(outer, &message);
    if (result >= 0)
    {
        if (wants)
        {
            result = XuiElementSetUserFocus(outer, user);
        }
        else
        {
            void* child = nullptr;
            if (!message.isHandled)
                XuiElementGetFirstChild(outer, &child);
            while (child && XuiElementInitFocus(child, user, 0) != kXuiOk)
            {
                void* const last = child;
                child = nullptr;
                XuiElementGetNext(last, &child);
            }
            if (!child)
                result = kXuiErrorFail;
        }
    }
    if (force)
        --g_initFocusDepth;
    return result;
}

// 0x82A26BC0
void* XuiElementGetFocusInside(void* element)
{
    void* const outer = XuiGetOuter(element);
    if (!outer)
        return nullptr;
    const auto inside = [outer](void* focus)
    { return focus && (focus == outer || XuiElementIsDescendant_thunk(outer, focus)); };
    if (inside(g_sharedFocus))
        return g_sharedFocus;
    for (void* const focus : g_userFocus)
    {
        if (inside(focus))
            return focus;
    }
    return nullptr;
}

// 0x82A26B18
bool XuiElementContainsFocus(void* element)
{
    return XuiElementGetFocusInside(element) != nullptr;
}

// 0x82A26A98
int32_t XuiElementIsFocusable(void* element, int32_t* focusable)
{
    if (!focusable)
        return kXuiErrorArgument;
    *focusable = 0;
    int32_t wants = 0;
    XuiMessage message = MakeMessage(kXmWantFocus, &wants, sizeof(wants));
    const int32_t result = XuiSendMessage(XuiGetOuter(element), &message);
    if (result < 0)
        return result;
    *focusable = wants;
    return kXuiOk;
}

// 0x82A27ED0
int32_t XuiElement_IsFocusableControl(void* element)
{
    int32_t focusable = 0;
    return XuiElementIsFocusable(element, &focusable) >= 0 && focusable && XuiGetClassObject(element, g_xuiControlClass);
}

// 0x82A25F78
int32_t XuiElement_IsFocusRecursionDisabled(void* element)
{
    int32_t disabled = 0;
    XuiMessage message = MakeMessage(kXm2054, &disabled, sizeof(disabled));
    XuiSendMessage(element, &message);
    return message.isHandled ? disabled : 0;
}

// 0x82A28370
void* XuiElement_OnSetFocusRecursion_helper(void* element, uint32_t mode, int32_t enabledOnly, int32_t shownOnly)
{
    if (!element)
        return nullptr;
    switch (mode)
    {
    case 0:
        return SearchSiblings(element, true, enabledOnly, shownOnly);
    case 1:
        return SearchSiblings(element, false, enabledOnly, shownOnly);
    case 2:
        return SearchChildren(element, true, enabledOnly, shownOnly);
    case 3:
        return SearchChildren(element, false, enabledOnly, shownOnly);
    default:
        return nullptr;
    }
}

// 0x82A24EC8
int32_t XuiElementEnableInput(void* element, int32_t enable)
{
    XuiElementData* const data = XuiElement_FromHandle(element);
    if (!data)
        return kXuiErrorNoElement;
    XuiElement_EnableInput(data, enable);
    return kXuiOk;
}

// 0x82A24F20
int32_t XuiObject_XuiGetInstance_wrapper_82A24F20(void* element)
{
    constexpr uint32_t kElementInputDisabled = 4;
    const XuiElementData* const data = XuiElement_FromHandle(element);
    return data && (data->flags & kElementInputDisabled) == 0;
}

// Input.

// 0x82A26C68
int32_t Common_util_82A26C68(const platform::Keystroke* keystroke)
{
    if (!keystroke)
        return kXuiErrorArgument;
    void* focus = XuiElementGetUserFocus(keystroke->userIndex);
    if (!focus)
        focus = g_sharedFocus;
    if (!focus || !XuiObject_XuiGetInstance_wrapper_82A24F20(focus))
        return kXuiOk;
    const uint32_t flags = keystroke->flags;
    const bool down = (flags & 1) != 0;
    if (!down && (flags & 2) == 0)
        return kXuiErrorUnexpected;
    const uint32_t keyFlags = ((((flags >> 9) & 0x40) | (flags & ~0x40u)) >> 2) & 0x1F;
    uint32_t handled = 0;
    if (keystroke->virtualKey)
    {
        XuiKeyData data{keystroke->virtualKey, static_cast<uint16_t>(keystroke->unicode), keyFlags,
                        keystroke->userIndex};
        XuiMessage message = MakeMessage(down ? kXmKeyDown : kXmKeyUp, &data, sizeof(data));
        XuiBubbleMessage(focus, &message);
        handled = message.isHandled != 0;
    }
    if (down && keystroke->unicode)
    {
        XuiCharData data{static_cast<uint16_t>(keystroke->unicode), keyFlags, keystroke->userIndex};
        XuiMessage message = MakeMessage(kXmChar, &data, sizeof(data));
        XuiBubbleMessage(focus, &message);
        handled |= message.isHandled != 0;
    }
    return handled == 0;
}

// 0x823B5CD8
void XuiMsgInit_FromKeystroke(XuiKeystrokeMessage* message, const platform::Keystroke* keystroke, void* focus,
                              uint32_t isWorldStopped)
{
    constexpr uint32_t kKeyUp = 0x08000002;
    constexpr uint32_t kKeyDown = 0x08000003;
    std::memset(message, 0, sizeof(*message));
    const uint32_t id = (keystroke->flags & 1) != 0 ? kKeyDown : kKeyUp;
    XuiObject_XuiMessage_82A661E0(&message->message, id);
    const XuiKeyData data{keystroke->virtualKey, static_cast<uint16_t>(keystroke->unicode), id, keystroke->userIndex};
    static_assert(sizeof(data) == sizeof(message->keyData));
    XuiObject_XuiMessageSetData(&message->message, message->keyData, sizeof(message->keyData));
    std::memcpy(message->keyData, &data, sizeof(data));
    message->message.isWorldStopped = isWorldStopped;
    message->focus = focus;
}
