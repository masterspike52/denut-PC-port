#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>

#include "xui/controls.h"

// The controls that are scenes: XuiMessageBox and XuiTabScene.

void* g_xuiMessageBoxClass = nullptr; // 0x82DA8FC4
void* g_xuiTabSceneClass = nullptr;

namespace
{
constexpr uint32_t kXmTabShown = 2032;  // to the tab
constexpr uint32_t kXmTabHidden = 2033; // to the tab
constexpr uint32_t kXm3000 = 3000;      // to the scene once it's loaded; handled, its tabs stay as they are
constexpr uint32_t kNoTab = 0xFFFFFFFF;

struct XuiMessageBoxData // 16 bytes on the Xbox
{
    void* object = nullptr;        // 0x00
    void* listener = nullptr;      // 0x04, who's told the button
    void* previousFocus = nullptr; // 0x08, what gets the focus back
    uint8_t focusUser = 0;         // 0x0C, for which user
};

constexpr uint32_t kTabsWrap = 1;
constexpr uint32_t kTabsUserInterrupt = 2; // a tab can be left while its frames play
constexpr uint32_t kTabsLocked = 4;        // keys don't change the tab
constexpr uint32_t kTabsPlaying = 8;
constexpr uint32_t kTabsVertical = 0x10;
constexpr uint32_t kTabsNoAutoHide = 0x20;

constexpr uint32_t kKeyRightShoulder = 0x5804;
constexpr uint32_t kKeyLeftShoulder = 0x5805;
constexpr uint32_t kKeyLeftTrigger = 0x5806;
constexpr uint32_t kKeyRightTrigger = 0x5807;

struct XuiTabSceneData // 24 bytes on the Xbox
{
    void* object = nullptr;       // 0x00
    uint32_t flags = 0;           // 0x04, the flags above
    uint32_t tabCount = 1;        // 0x08, "TabCount"
    uint32_t currentTab = kNoTab; // 0x0C, the current tab
    void* tabElement = nullptr;   // 0x10, its element
    uint32_t defaultTab = 1;      // 0x14, "DefaultTab", counted from 1
};

std::u16string NumberText(uint32_t number)
{
    std::u16string text;
    for (const char digit : std::to_string(number))
        text.push_back(static_cast<char16_t>(digit));
    return text;
}

// 0x82A2F938, sent.
void SendMessageBoxResult(void* owner, int32_t button)
{
    XuiMessage message{};
    int32_t data = 0;
    XuiObject_XuiMessage_82A661E0(&message, kXm2028);
    XuiObject_XuiMessageSetData(&message, &data, sizeof(data));
    data = button;
    XuiSendMessage(owner, &message);
}

// 0x82A35668. A press of "Button0" to "Button9" closes the box and tells its owner which it was.
int32_t XuiMessageBox_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    constexpr std::u16string_view kButton = u"Button";
    if (message->id != kXmNotify)
        return 0;
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    const char16_t* id = nullptr;
    if (notify->kind != kXnPress || XuiObject_XuiGetInstance_wrapper_82242A68(notify->source, &id) < 0 || !id)
        return 0;
    const std::u16string_view name(id);
    if (name.size() != kButton.size() + 1 || name.substr(0, kButton.size()) != kButton || name.back() < u'0' ||
        name.back() > u'9')
        return 0;
    message->isHandled = 1;
    const int32_t button = name.back() - u'0';
    const XuiMessageBoxData box = *static_cast<const XuiMessageBoxData*>(instance);
    XuiDestroyObject(box.object);
    j_XuiElementSetUserFocus(box.previousFocus, box.focusUser);
    SendMessageBoxResult(box.listener, button);
    return 0;
}

void SendTab(void* tab, uint32_t id)
{
    XuiMessage message{};
    XuiObject_XuiMessage_82A661E0(&message, id);
    XuiSendMessage(tab, &message);
}

void* FindTab(const XuiTabSceneData* scene, uint32_t index)
{
    void* tab = nullptr;
    XuiElementGetChildById(scene->object, (u"Tab" + NumberText(index + 1)).c_str(), &tab);
    return tab;
}

int32_t FindFrame(const XuiTabSceneData* scene, const std::u16string& name)
{
    int32_t frame = -1;
    XuiElementFindNamedFrame(scene->object, name.c_str(), &frame);
    return frame;
}

// 0x82A35758. Shows the current tab instead of the one before, while the scene plays the frames.
int32_t XuiTabScene_ShowTab(XuiTabSceneData* scene, int32_t start, int32_t end, bool focus)
{
    if (start != -1)
    {
        scene->flags |= kTabsPlaying;
        const int32_t result = XuiElementPlayTimeline(scene->object, start, start, end, 1, 0);
        if (result < 0)
            return result;
    }
    if (scene->tabElement)
    {
        if (!(scene->flags & kTabsNoAutoHide))
            XuiElementSetShow(scene->tabElement, 0);
        SendTab(scene->tabElement, kXmTabHidden);
    }
    scene->tabElement = FindTab(scene, scene->currentTab);
    if (!scene->tabElement)
        return 0;
    XuiElementSetShow(scene->tabElement, 1);
    if (focus)
    {
        void* const focused = XuiElementGetFocusInside(scene->object);
        XuiElementInitFocus(scene->tabElement, focused ? XuiElementGetFocusUser(focused) : kXuiAnyUser, 1);
    }
    SendTab(scene->tabElement, kXmTabShown);
    return 0;
}

int32_t PlayTo(XuiTabSceneData* scene, const std::u16string& name, uint32_t tab)
{
    const int32_t start = FindFrame(scene, name);
    const int32_t end = FindFrame(scene, name + u"End");
    scene->currentTab = tab;
    return XuiTabScene_ShowTab(scene, start, end, true);
}

// 0x82A358A0
int32_t XuiTabScene_NextTab(XuiTabSceneData* scene)
{
    const uint32_t count = scene->tabCount;
    const uint32_t next = scene->currentTab + 1;
    if (count < 2 || (next >= count && !(scene->flags & kTabsWrap)))
        return 0;
    if (next == count)
        return PlayTo(scene, NumberText(count) + u"To1", 0);
    return PlayTo(scene, NumberText(next) + u"To" + NumberText(next + 1), next);
}

// 0x82A359B8
int32_t XuiTabScene_PrevTab(XuiTabSceneData* scene)
{
    const uint32_t count = scene->tabCount;
    const uint32_t current = scene->currentTab;
    if (count < 2 || (!current && !(scene->flags & kTabsWrap)))
        return 0;
    if (!current)
        return PlayTo(scene, u"1To" + NumberText(count), count - 1);
    return PlayTo(scene, NumberText(current + 1) + u"To" + NumberText(current), current - 1);
}

// 0x82A35AC0. Goes to the tab at once, which shows the last frame of the way there.
int32_t XuiTabScene_GoToTab(XuiTabSceneData* scene, uint32_t index, bool focus)
{
    if (index >= scene->tabCount)
        return kXuiErrorArgument;
    if (index == scene->currentTab)
        return 0;
    int32_t frame = -1;
    if (scene->tabCount > 1)
        frame = FindFrame(scene, index ? NumberText(index) + u"To" + NumberText(index + 1) + u"End" : u"2To1End");
    scene->currentTab = index;
    void* const old = scene->tabElement;
    XuiTabScene_ShowTab(scene, frame, frame, focus);
    if (old && !(scene->flags & kTabsNoAutoHide))
        XuiElementSetShow(old, 0);
    return 0;
}

// 0x82A35BB0
void XuiTabScene_HideOtherTabs(const XuiTabSceneData* scene)
{
    if (scene->flags & kTabsNoAutoHide)
        return;
    for (uint32_t i = 0; i < scene->tabCount; ++i)
    {
        void* const tab = FindTab(scene, i);
        if (tab && i != scene->currentTab)
            XuiElementSetShow(tab, 0);
    }
}

// 0x82A35C60. A key's step; it's the scene's own while there's a tab to go to, even when that has to wait.
int32_t XuiTabScene_StepTab(XuiTabSceneData* scene, bool forward, XuiMessage* message)
{
    const bool more = forward ? scene->currentTab + 1 < scene->tabCount : scene->currentTab != 0;
    if (!more && !(scene->flags & kTabsWrap))
        return 0;
    message->isHandled = 1;
    if ((scene->flags & kTabsLocked) || ((scene->flags & kTabsPlaying) && !(scene->flags & kTabsUserInterrupt)))
        return 0;
    return forward ? XuiTabScene_NextTab(scene) : XuiTabScene_PrevTab(scene);
}

int32_t OnKey(XuiTabSceneData* scene, XuiMessage* message)
{
    const auto* const key = static_cast<const XuiKeyData*>(message->payload);
    const int32_t direction = XuiInput_GetNavDirection(key, 0);
    const bool vertical = (scene->flags & kTabsVertical) != 0;
    if (direction == (vertical ? kXuiKeyDown : kXuiKeyRight) ||
        key->key == (vertical ? kKeyRightTrigger : kKeyRightShoulder))
        return XuiTabScene_StepTab(scene, true, message);
    if (direction == (vertical ? kXuiKeyUp : kXuiKeyLeft) ||
        key->key == (vertical ? kKeyLeftTrigger : kKeyLeftShoulder))
        return XuiTabScene_StepTab(scene, false, message);
    return 0;
}

// Message 19: shows the default tab, unless the scene's own code went to one before.
void OnInit(XuiTabSceneData* scene)
{
    XuiMessage message{};
    XuiObject_XuiMessage_82A661E0(&message, kXm3000);
    XuiSendMessage(scene->object, &message);
    if (!message.isHandled)
        XuiTabScene_HideOtherTabs(scene);
    if (scene->currentTab >= scene->tabCount)
        XuiTabScene_GoToTab(scene, scene->defaultTab && scene->defaultTab <= scene->tabCount ? scene->defaultTab - 1 : 0, false);
}

// Message 12: tells the parents that it got the focus and hands that to the current tab.
int32_t OnSetFocus(const XuiTabSceneData* scene, XuiMessage* message)
{
    if (!scene->tabElement)
        return 0;
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    message->isHandled = 1;
    void* const outer = XuiGetOuter(scene->object);
    XuiMessage notify{};
    XuiNotifyData data;
    void* previous = nullptr;
    XuiMsgInit_XM_NOTIFY_2(&notify, &data, &previous, outer, focus->otherElement);
    void* parent = nullptr;
    XuiElementGetParent(outer, &parent);
    XuiBubbleMessage(parent, &notify);
    return j_XuiElementSetUserFocus(scene->tabElement, focus->user);
}

// 0x82A35CD0
int32_t XuiTabScene_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const scene = static_cast<XuiTabSceneData*>(instance);
    switch (message->id)
    {
    case kXmSetFocus:
        return OnSetFocus(scene, message);
    case kXmTimelineEnd:
        if (XuiGetOuter(*static_cast<void* const*>(message->payload)) == XuiGetOuter(scene->object))
            scene->flags &= ~kTabsPlaying;
        return 0;
    case kXmInit:
        OnInit(scene);
        return 0;
    case kXmTransitionStart:
        message->isHandled = 1;
        return 0;
    case kXmKeyDown:
        return OnKey(scene, message);
    default:
        return 0;
    }
}

XuiTabSceneData* TabSceneOf(void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return value->type == kXuiValueUnsigned ? static_cast<XuiTabSceneData*>(instance) : nullptr;
}

// 0x82A17490
int32_t XuiTabScene_SetTabCount(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiTabSceneData* const scene = TabSceneOf(object, value);
    if (!scene || XuiValue_Number(value) < scene->defaultTab)
        return kXuiErrorArgument;
    scene->tabCount = XuiValue_Number(value);
    return 0;
}

// 0x82A17418
int32_t XuiTabScene_SetDefaultTab(uint32_t, void* object, const XUIElementPropVal* value)
{
    XuiTabSceneData* const scene = TabSceneOf(object, value);
    if (!scene || XuiValue_Number(value) < 1 || XuiValue_Number(value) > scene->tabCount)
        return kXuiErrorArgument;
    scene->defaultTab = XuiValue_Number(value);
    return 0;
}
} // namespace

uint32_t XuiTabScene_TabCount(void* instance)
{
    return static_cast<const XuiTabSceneData*>(instance)->tabCount;
}

int32_t XuiSceneControls_Register()
{
    const int32_t result =
        XuiClass_Register(u"XuiMessageBox", u"XuiScene", XuiMessageBox_ProcessMessage,
                          XuiInstance_Create<XuiMessageBoxData>, XuiInstance_Delete<XuiMessageBoxData>, nullptr, 0,
                          &g_xuiMessageBoxClass);
    if (result < 0)
        return result;

    using Data = XuiTabSceneData;
    const void* const no = XuiDefault_False();
    const void* const one = XuiDefault_Unsigned(1);
    static const XuiPropDef kProperties[] = {
        XuiMakeProp(u"TabCount", kXuiValueUnsigned, offsetof(Data, tabCount), one, 0, XuiTabScene_SetTabCount),
        XuiMakeBoolProp(u"Wrap", offsetof(Data, flags), kTabsWrap, no),
        XuiMakeBoolProp(u"UserInterrupt", offsetof(Data, flags), kTabsUserInterrupt, no),
        XuiMakeBoolProp(u"VerticalTabs", offsetof(Data, flags), kTabsVertical, no),
        XuiMakeBoolProp(u"NoAutoHide", offsetof(Data, flags), kTabsNoAutoHide, no),
        XuiMakeProp(u"DefaultTab", kXuiValueUnsigned, offsetof(Data, defaultTab), one, 0, XuiTabScene_SetDefaultTab),
    };
    return XuiClass_Register(u"XuiTabScene", u"XuiScene", XuiTabScene_ProcessMessage, XuiInstance_Create<Data>,
                             XuiInstance_Delete<Data>, kProperties, static_cast<uint32_t>(std::size(kProperties)),
                             &g_xuiTabSceneClass);
}

void XuiSceneControls_Unregister()
{
    XuiClass_Unregister(u"XuiTabScene", &g_xuiTabSceneClass);
    XuiClass_Unregister(u"XuiMessageBox", &g_xuiMessageBoxClass);
}
