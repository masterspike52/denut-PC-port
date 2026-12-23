#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

// Scenes, going from one to the next, and the transitions that play meanwhile.

void* g_xuiSceneClass = nullptr;
void* g_xuiTransitionClass = nullptr;

namespace
{
constexpr int32_t kErrorNoParent = static_cast<int32_t>(0x8030000Bu);
constexpr int32_t kErrorNoBasePath = static_cast<int32_t>(0x80300012u);
constexpr uint32_t kInterruptTimer = 0xAABBCCDD;
constexpr uint8_t kFocusUser = 253; // the user whose focus is in the scene left, or any
constexpr uint8_t kNoFocus = 254;   // the focus stays where it is

// A transition's kinds.
constexpr int32_t kTransTo = 1;
constexpr int32_t kTransFrom = 2;
constexpr int32_t kTransBackTo = 3;
constexpr int32_t kTransBackFrom = 4;

constexpr uint32_t kSceneInTransition = 1;     // it plays frames of its own timeline
constexpr uint32_t kScenePlaysTransition = 2;  // it's in a XuiTransition
constexpr uint32_t kSceneInterrupts = 8;       // it takes input again soon after a transition starts
constexpr uint32_t kSceneIgnoresPresses = 0x10;
constexpr uint32_t kSceneDestroyed = 0x20;

struct XuiSceneData // 84 bytes on the Xbox
{
    void* object = nullptr; // 0x00
    char16_t* defaultFocus = nullptr;  // 0x04, "DefaultFocus"
    void* currentControl = nullptr;      // 0x08, its current control
    std::vector<void*> unfocusedInputControls;   // 0x0C, the controls that take keys without the focus
    char16_t* basePath = nullptr;  // 0x18, its base path
    char16_t* visualPrefix = nullptr;  // 0x1C, its visual prefix
    void* backScene = nullptr;      // 0x20, the scene to go back to
    void* otherScene = nullptr;      // 0x24, the other scene of the navigation that runs
    char16_t* transFrom = nullptr;  // 0x28, "TransFrom"
    char16_t* transTo = nullptr;  // 0x2C, "TransTo"
    char16_t* transBackFrom = nullptr;  // 0x30, "TransBackFrom"
    char16_t* transBackTo = nullptr;  // 0x34, "TransBackTo"
    uint32_t flags = 0;         // 0x38, the flags above
    uint32_t interruptTransitions = 0;         // 0x3C, "InterruptTransitions"
    int32_t transitionKind = 0;          // 0x40, the running transition's kind
    int32_t transitionMode = 0;          // 0x44, and its mode
    uint32_t sourceTransition = 0;         // 0x48, the numbers its frames' names end with, on the way to a scene and back
    uint32_t destinationTransition = 0;         // 0x4C, and as it's gone to and back from
    int32_t nextTabIndex = 0;          // 0x50, the next tab index

    XuiSceneData() = default;
    XuiSceneData(const XuiSceneData&) = delete;
    XuiSceneData& operator=(const XuiSceneData&) = delete;
    ~XuiSceneData()
    {
        for (char16_t* const string : {defaultFocus, basePath, visualPrefix, transFrom, transTo, transBackFrom, transBackTo})
            XuiFree(string);
    }
};

struct XuiTransitionInstance // 40 bytes on the Xbox
{
    void* object = nullptr;                // 0x00
    int32_t mode = 0;                      // 0x04, its mode
    int32_t kind = 0;                      // 0x08, its kind
    XuiChildTimeline animated;             // 0x10, what it changes of the scene
    std::shared_ptr<XuiXurTimelines> file; // which that's part of
    std::vector<XUIElementPropVal> values; // 0x18, how that was before
    float savedPivot[3] = {};              // 0x1C, the scene's pivot before
    bool saved = false;

    XuiTransitionInstance() = default;
    XuiTransitionInstance(const XuiTransitionInstance&) = delete;
    XuiTransitionInstance& operator=(const XuiTransitionInstance&) = delete;
    ~XuiTransitionInstance()
    {
        for (XUIElementPropVal& value : values)
            XUIElementPropVal_Clear(&value);
    }
};

// 0x82A244E0
XuiSceneData* XuiSceneNavigate_XuiGetInstance(void* scene)
{
    return static_cast<XuiSceneData*>(XuiObject_XuiGetInstance(scene, g_xuiSceneClass));
}

bool InTransition(void* scene)
{
    const XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    return data && (data->flags & (kSceneInTransition | kScenePlaysTransition)) != 0;
}

void SendPlain(void* object, uint32_t id)
{
    XuiMessage message{};
    XuiObject_XuiMessage_82A661E0(&message, id);
    XuiSendMessage(object, &message);
}

void BroadcastInitResources(void* scene)
{
    XuiMessage message{};
    XuiObject_XuiMessage_82A661E0(&message, kXmInitResources);
    XuiBroadcastMessage(scene, &message);
}

// 0x82A25DA8 and 0x82A25DE8
int32_t SendTransition(void* scene, uint32_t id, XuiTransitionData* data, int32_t kind, int32_t mode, bool* handled)
{
    XuiMessage message{};
    XuiObject_XuiMessage_82A661E0(&message, id);
    XuiObject_XuiMessageSetData(&message, data, sizeof(*data));
    data->kind = kind;
    data->mode = mode;
    const int32_t result = XuiSendMessage(XuiGetOuter(scene), &message);
    *handled = message.isHandled != 0;
    return result;
}

// 0x82A27B48
void XuiScene_EndTransition(void* scene, int32_t kind, int32_t mode)
{
    if (mode == 1 || mode == 2)
    {
        XuiMessage message{};
        uint32_t resources = 0;
        XuiObject_XuiMessage_82A661E0(&message, kXm47);
        XuiObject_XuiMessageSetData(&message, &resources, sizeof(resources));
        resources = 0xFFFFFFFF;
        XuiSendMessage(scene, &message);
        if (resources)
            XuiFreeResources(scene, resources);
        XuiElementUnlink(scene);
    }
    XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    if (!data)
        return;
    void* const back = data->otherScene ? nullptr : XuiSceneNavigate_GetUnknown20(scene);
    // Both scenes take input again once the last of their transitions is over.
    if (!InTransition(data->otherScene ? data->otherScene : back))
    {
        XuiElementEnableInput(scene, 1);
        if (data->otherScene)
        {
            XuiElementEnableInput(data->otherScene, 1);
            data->otherScene = nullptr;
        }
        else if (back)
        {
            XuiElementEnableInput(back, 1);
            if (XuiSceneData* const backData = XuiSceneNavigate_XuiGetInstance(back))
                backData->otherScene = nullptr;
        }
    }
    XuiTransitionData transition{};
    bool handled = false;
    SendTransition(scene, kXmTransitionEnd, &transition, kind, mode, &handled);
    if (kind == kTransBackFrom)
        XuiSceneNavigate_ExchangeUnknown20(scene, nullptr);
    if (transition.mode == 2)
        XuiDestroyObject(scene);
}

// Gets or sets what the timeline animates; objects holds the ones its properties are in, or null for the target.
int32_t GetAnimated(const XuiChildTimeline& child, size_t index, XUIElementPropVal* value)
{
    const XuiXurAnimatedProperty& property = child.file->properties[index];
    if (child.objects[index])
        return XuiPropObject_GetProperty(child.objects[index], property.path.back(), property.index, value);
    return XuiObjectGetProperty(child.target, property.id, property.index, value);
}

int32_t SetAnimated(const XuiChildTimeline& child, size_t index, const XUIElementPropVal* value)
{
    const XuiXurAnimatedProperty& property = child.file->properties[index];
    if (child.objects[index])
        return XuiPropObject_SetProperty(child.objects[index], property.path.back(), property.index, value);
    return XuiObjectSetProperty(child.target, property.id, property.index, value);
}

// 0x82A372C0. Keeps what the visual's first timeline is going to change of the scene.
int32_t XuiScene_PlayTransition_helper_82A372C0(XuiTransitionInstance* transition, void* scene,
                                                const std::shared_ptr<XuiXurTimelines>& file)
{
    const XuiElementData* const element = XuiElement_FromHandle(scene);
    if (!element)
        return kXuiErrorNoElement;
    std::copy_n(element->pivot, 3, transition->savedPivot);
    transition->file = file;
    int32_t result = XuiTimeline_LoadChild(scene, &file->timelines[0], &transition->animated);
    if (result < 0)
        return result;
    const size_t count = transition->animated.file->properties.size();
    transition->values.resize(count);
    for (XUIElementPropVal& value : transition->values)
        XUIElementPropVal_Init(&value);
    for (size_t i = 0; i < count; ++i)
    {
        result = GetAnimated(transition->animated, i, &transition->values[i]);
        if (result < 0)
            return result;
    }
    transition->saved = true;
    return kXuiOk;
}

// 0x82A374D0. Puts it back.
void XuiTransition_ObjectProc_helper_82A374D0(const XuiTransitionInstance* transition, void* scene)
{
    if (!transition->saved)
        return;
    for (size_t i = 0; i < transition->values.size(); ++i)
        SetAnimated(transition->animated, i, &transition->values[i]);
    XuiElementSetPivot(scene, transition->savedPivot);
}

// The pivot the visual's first child has, at its place in the scene's size.
void SetTransitionPivot(void* scene, const XuiXurObject* visual)
{
    if (visual->children.empty())
        return;
    const XuiXurObject* const child = &visual->children[0];
    const XUIElementPropVal* const pivotValue = XuiXurObject_Property(child, u"Pivot");
    if (!pivotValue)
        return;
    const XUIElementPropVal* const widthValue = XuiXurObject_Property(child, u"Width");
    const XUIElementPropVal* const heightValue = XuiXurObject_Property(child, u"Height");
    const float width = widthValue ? XuiValue_Float(widthValue) : 60.0f;
    const float height = heightValue ? XuiValue_Float(heightValue) : 40.0f;
    float sceneWidth = 0.0f;
    float sceneHeight = 0.0f;
    XuiElementGetBounds(scene, &sceneWidth, &sceneHeight);
    float pivot[3];
    std::copy_n(XuiValue_Floats(pivotValue), 3, pivot);
    if (width > 0.01f)
        pivot[0] = pivot[0] / width * sceneWidth;
    if (height > 0.01f)
        pivot[1] = pivot[1] / height * sceneHeight;
    XuiElementSetPivot(scene, pivot);
}

// Puts the scene in the transition, in its place in the parent, and plays the visual's first timeline on it.
int32_t StartTransition(void* scene, void* parent, void* transition, const XuiXurObject* visual, int32_t kind,
                        int32_t mode)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(transition, &instance);
    auto* const data = static_cast<XuiTransitionInstance*>(instance);
    if (!data)
        return kXuiErrorUnexpected;
    data->kind = kind;
    data->mode = mode;
    if (mode != 2)
    {
        const int32_t saved = XuiScene_PlayTransition_helper_82A372C0(data, scene, visual->timelines);
        if (saved < 0)
            return saved;
    }
    SetTransitionPivot(scene, visual);

    XuiElementData* const holder = XuiElement_FromHandle(transition);
    if (!holder)
        return kXuiErrorNoElement;
    XuiSetLoading(1);
    void* next = nullptr;
    XuiElementGetNext(scene, &next);
    int32_t result = XuiElementInsertChild(parent, transition, scene, next);
    if (result >= 0)
    {
        XuiElementUnlink(scene);
        result = XuiElementData_InsertChild(holder, scene);
    }
    XuiSetLoading(0);
    if (result < 0)
        return result;

    auto timeline = std::make_unique<XuiTimelineData>();
    timeline->reachedFrame = -1;
    timeline->file = visual->timelines;
    timeline->children.resize(1);
    result = XuiTimeline_LoadChild(scene, &visual->timelines->timelines[0], &timeline->children[0]);
    if (result < 0)
        return result;
    XuiTimeline_UpdateLength(timeline.get());
    XuiTimelineData* const playing = timeline.release();
    XuiElementSetTimeline(transition, playing);
    XuiElementPlayTimeline(transition, 0, 0, playing->length, 1, 0);
    XuiTimeline_ApplyFrame(playing, 0);
    return kXuiOk;
}

// 0x82A28E38. The scene's own frames play it, or the visual of that name, or it's over at once: then it gives 1.
int32_t XuiScene_PlayTransition(void* scene, const char16_t* name, int32_t kind, int32_t mode)
{
    if (!scene)
        return kXuiErrorNoObject;
    void* parent = nullptr;
    XuiElementGetParent(scene, &parent);
    if (!parent)
        return kXuiErrorArgument;
    if (XuiGetObjectClass(parent) == g_xuiTransitionClass)
        return kXuiErrorUnexpected;
    XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    if (!data)
        return kXuiErrorNoObject;
    XuiTransitionData started{};
    bool handled = false;
    if (SendTransition(scene, kXmTransitionStart, &started, kind, mode, &handled) >= 0 && handled && started.isPlaying)
    {
        data->transitionKind = kind;
        data->flags |= kSceneInTransition;
        data->transitionMode = started.mode;
    }

    XuiXurObject* visual = nullptr;
    if (name && *name)
    {
        const char16_t* path = nullptr;
        int32_t prefixed = 0;
        XuiVisual_Find(name, XuiElementGetVisualPrefix(scene), &visual, &path, &prefixed);
    }
    if (!visual || !visual->timelines || visual->timelines->timelines.empty())
    {
        if ((data->flags & kSceneInTransition) != 0)
            return kXuiOk;
        XuiScene_EndTransition(scene, kind, started.mode);
        return 1;
    }

    void* transition = nullptr;
    int32_t result = XuiCreateObject(u"XuiTransition", &transition);
    if (result >= 0)
        result = StartTransition(scene, parent, transition, visual, kind, started.mode);
    if (result < 0)
    {
        XuiDestroyObject(transition);
        return result;
    }
    data->flags |= kScenePlaysTransition;
    return kXuiOk;
}

// 0x82A297E8
int32_t XuiScene_PlayTransBackTo(void* scene)
{
    const XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    return data ? XuiScene_PlayTransition(scene, data->transBackTo, kTransBackTo, 0) : kXuiErrorNoObject;
}

// 0x82A29840
int32_t XuiScene_PlayTransTo(void* scene)
{
    const XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    return data ? XuiScene_PlayTransition(scene, data->transTo, kTransTo, 0) : kXuiErrorNoObject;
}

// 0x82A29898. Modes: 0 leaves the scene in the tree, 1 takes it out, and 2 destroys it too.
int32_t XuiScene_PlayTransFrom(void* scene, int32_t mode)
{
    if (mode < 0 || mode >= 3)
        return kXuiErrorArgument;
    const XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    return data ? XuiScene_PlayTransition(scene, data->transFrom, kTransFrom, mode) : kXuiErrorNoObject;
}

// 0x82A3E920
int32_t XuiScene_OnTransitionStart(const XuiSceneData* scene, XuiTransitionData* transition, int32_t* handled)
{
    const char16_t* first;
    const char16_t* last;
    uint32_t number;
    switch (transition->kind)
    {
    case kTransTo:
        first = u"TransTo";
        last = u"EndTransTo";
        number = scene->destinationTransition;
        break;
    case kTransFrom:
        first = u"TransFrom";
        last = u"EndTransFrom";
        number = scene->sourceTransition;
        break;
    case kTransBackTo:
        first = u"TransBackTo";
        last = u"EndTransBackTo";
        number = scene->sourceTransition;
        break;
    case kTransBackFrom:
        first = u"TransBackFrom";
        last = u"EndTransBackFrom";
        number = scene->destinationTransition;
        break;
    default:
        return kXuiOk;
    }
    int32_t start = -1;
    int32_t end = -1;
    if (number)
    {
        const std::string digits = std::to_string(number);
        const std::u16string suffix(digits.begin(), digits.end());
        XuiElementFindNamedFrame(scene->object, (first + suffix).c_str(), &start);
        XuiElementFindNamedFrame(scene->object, (last + suffix).c_str(), &end);
    }
    if (start < 0 || end < 0)
    {
        XuiElementFindNamedFrame(scene->object, first, &start);
        XuiElementFindNamedFrame(scene->object, last, &end);
    }
    if (start < 0 || end < 0)
        return XuiElementPlayTimeline(scene->object, 0, 0, -1, 1, 0);
    *handled = 1;
    const int32_t result = XuiElementPlayTimeline(scene->object, start, start, end, 1, 0);
    if (result < 0)
        return result;
    transition->isPlaying = 1;
    return kXuiOk;
}

// 0x82A31998. Shows the running transition's end.
void XuiScene_ProcessMessage_helper_82A31998(XuiSceneData* scene)
{
    XuiTimeline* timeline = nullptr;
    if ((scene->flags & kSceneInTransition) != 0)
    {
        Common_util_821CC990(scene->object, &timeline);
        XuiScene_ProcessMessage_helper_82A31940(static_cast<XuiTimelineData*>(timeline));
    }
    if ((scene->flags & kScenePlaysTransition) == 0)
        return;
    void* parent = nullptr;
    XuiElementGetParent(scene->object, &parent);
    if (!parent || !XuiGetClassObject(parent, g_xuiTransitionClass))
        return;
    Common_util_821CC990(parent, &timeline);
    XuiScene_ProcessMessage_helper_82A31940(static_cast<XuiTimelineData*>(timeline));
    XuiElementStopTimeline(scene->object, 1);
}

// 0x82A2E038
bool XuiScene_ProcessMessage_helper_82A2E038(const XuiSceneData* scene)
{
    return XuiHandleIsValid(scene->currentControl) && XuiElementIsDescendant_thunk(scene->object, scene->currentControl);
}

// Tells the parents, then gives the focus to the current control, the default one or the first that takes it.
void OnSetFocus(XuiSceneData* scene, XuiMessage* message)
{
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    const uint8_t user = focus->user;
    message->isHandled = 1;
    void* const outer = XuiGetOuter(scene->object);
    XuiMessage notify{};
    XuiNotifyData notifyData{};
    void* previous = nullptr;
    XuiMsgInit_XM_NOTIFY_2(&notify, &notifyData, &previous, outer, focus->otherElement);
    void* parent = nullptr;
    XuiElementGetParent(outer, &parent);
    XuiBubbleMessage(parent, &notify);
    if (!XuiScene_ProcessMessage_helper_82A2E038(scene))
        scene->currentControl = nullptr;
    else if (j_XuiElementSetUserFocus(scene->currentControl, user) >= 0)
        return;
    if (scene->defaultFocus)
    {
        void* const control = XuiControl_util_82A48638(scene->object, scene->defaultFocus);
        if (control && j_XuiElementSetUserFocus(control, user) >= 0)
            return;
    }
    else
    {
        void* child = nullptr;
        XuiElementGetFirstChild(scene->object, &child);
        while (child)
        {
            if (XuiElementInitFocus(child, user, XuiElementInitFocusInProgress()) >= 0)
                return;
            void* next = nullptr;
            XuiElementGetNext(child, &next);
            child = next;
        }
    }
    XuiSend_XM_2006_Focus(outer, 1);
}

// Goes on to the scene of a path relative to this one's.
int32_t GoForward(void* scene, const char16_t* path, int32_t stayVisible, uint32_t source, uint32_t destination)
{
    void* forward = nullptr;
    int32_t result = XuiSceneCreate(XuiElementGetBasePath(scene), path, nullptr, &forward);
    if (result < 0)
        return result;
    XuiSceneSetBackScene(scene, 0, source);
    XuiSceneSetBackScene(forward, 1, destination);
    result = XuiScene_NavigateForward(scene, stayVisible, forward, kFocusUser);
    return result < 0 ? result : kXuiOk;
}

uint32_t GetNumber(void* object, const char16_t* name)
{
    uint32_t id = 0;
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    if (XuiObjectGetPropertyId(object, name, &id) < 0 || XuiObjectGetProperty(object, id, 0, &value) < 0)
        return 0;
    const uint32_t number = XuiValue_Number(&value);
    XUIElementPropVal_Clear(&value);
    return number;
}

int32_t OnPress(const XuiSceneData* scene, void* source, XuiMessage* message)
{
    if (XuiGetClassObject(source, g_xuiBackButtonClass))
    {
        message->isHandled = 1;
        void* const back = XuiSceneNavigate_GetUnknown20(XuiGetOuter(scene->object));
        XuiScene_NavigateBackTo(scene->object, back, kFocusUser);
        return kXuiOk;
    }
    if (XuiGetClassObject(source, g_xuiNavButtonClass))
    {
        message->isHandled = 1;
        uint32_t id = 0;
        XUIElementPropVal path;
        XUIElementPropVal_Init(&path);
        int32_t result = XuiObjectGetPropertyId(source, u"PressPath", &id);
        if (result >= 0)
            result = XuiObjectGetProperty(source, id, 0, &path);
        if (result >= 0)
            result = GoForward(scene->object, XuiValue_String(&path),
                               static_cast<int32_t>(GetNumber(source, u"StayVisible")),
                               GetNumber(source, u"SrcTransIndex"), GetNumber(source, u"DestTransIndex"));
        XUIElementPropVal_Clear(&path);
        return result;
    }
    if (!XuiGetClassObject(source, g_xuiListClass))
        return kXuiOk;
    const int32_t item = Common_util_823B1600(source, nullptr);
    if (item < 0)
        return kXuiErrorFail;
    XuiNavigationInfo info{};
    const int32_t result = XuiSend_XM_2051(source, item, &info);
    if (result < 0 || !info.path)
        return result < 0 ? result : kXuiOk;
    message->isHandled = 1;
    return GoForward(scene->object, info.path, info.staysVisible, info.sourceTransition, info.destinationTransition);
}

int32_t OnNotify(XuiSceneData* scene, XuiMessage* message)
{
    const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
    switch (notify->kind)
    {
    case kXnPress:
        return (scene->flags & kSceneIgnoresPresses) != 0 ? kXuiOk : OnPress(scene, notify->source, message);
    case kXnSetFocus:
    {
        void* const previous = *static_cast<void* const*>(notify->payload);
        void* child = nullptr;
        if (!XuiElementIsDescendant(scene->object, notify->source, &child))
            return kXuiOk;
        if (!previous || !XuiElementIsDescendant_thunk(scene->object, previous))
            XuiControlShowFocusState(scene->object, 1);
        void* const old = scene->currentControl;
        if (old == child)
            return kXuiOk;
        scene->currentControl = child;
        const int32_t oldIndex = XuiControl_GetTabIndex(old);
        XuiBubble_XM_NOTIFY_4(XuiGetOuter(scene->object), XuiControl_GetTabIndex(child), oldIndex);
        return kXuiOk;
    }
    case kXnKillFocus:
        if (!XuiElementIsDescendant_thunk(scene->object, *static_cast<void* const*>(notify->payload)))
            XuiControlShowFocusState(scene->object, 0);
        return kXuiOk;
    default:
        return kXuiOk;
    }
}

int32_t SelectControl(XuiSceneData* scene, XuiMessage* message)
{
    message->isHandled = 1;
    void* const control = XuiSend_XM_2009(scene->object, *static_cast<const int32_t*>(message->payload));
    if (!control)
        return kXuiErrorNoObject;
    void* const old = scene->currentControl;
    if (old == control)
        return kXuiOk;
    scene->currentControl = control;
    if (void* const inside = XuiElementGetFocusInside(scene->object))
        j_XuiElementSetUserFocus(control, XuiElementGetFocusUser(inside));
    const int32_t oldIndex = XuiControl_GetTabIndex(old);
    XuiBubble_XM_NOTIFY_4(XuiGetOuter(scene->object), XuiControl_GetTabIndex(control), oldIndex);
    return kXuiOk;
}

int32_t GiveString(const char16_t* string, XuiMessage* message)
{
    if (string)
    {
        *static_cast<const char16_t**>(message->payload) = string;
        message->isHandled = 1;
    }
    return kXuiOk;
}

int32_t SetString(char16_t** string, XuiMessage* message)
{
    const int32_t result = XuiClass_XuiCopyString(string, *static_cast<const char16_t* const*>(message->payload));
    if (result < 0)
        return result;
    message->isHandled = 1;
    return kXuiOk;
}

void OnTimer(const XuiSceneData* scene, XuiMessage* message)
{
    if (*static_cast<const uint32_t*>(message->payload) != kInterruptTimer)
        return;
    message->isHandled = 1;
    XuiKillTimer(scene->object, kInterruptTimer);
    if (!XuiObject_XuiGetInstance_wrapper_82A24F20(scene->object))
        XuiElementEnableInput(scene->object, 1);
}

// 0x82A3EED8
int32_t XuiScene_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const scene = static_cast<XuiSceneData*>(instance);
    switch (message->id)
    {
    case kXmChildAdded:
        if (void* const control = XuiGetClassObject(*static_cast<void* const*>(message->payload), g_xuiControlClass))
        {
            XuiScene_NumberControl(scene->object, control, &scene->nextTabIndex);
            if (XuiControl_HasUnfocusedInput(control))
                scene->unfocusedInputControls.push_back(XuiGetOuter(control));
        }
        return kXuiOk;
    case kXmChildRemoved:
        if ((scene->flags & kSceneDestroyed) != 0)
            return kXuiOk;
        if (void* const control = XuiGetClassObject(*static_cast<void* const*>(message->payload), g_xuiControlClass))
        {
            scene->nextTabIndex = XuiScene_NumberControl_82A2DF68(scene->object);
            XuiControl_SetTabIndex(control, -1);
            std::erase(scene->unfocusedInputControls, XuiGetOuter(control));
        }
        return kXuiOk;
    case kXmDestroy:
        scene->flags |= kSceneDestroyed;
        return kXuiOk;
    case kXmSetFocus:
        OnSetFocus(scene, message);
        return kXuiOk;
    case kXmNotify:
        return OnNotify(scene, message);
    case kXmTimelineEnd:
        if ((scene->flags & kSceneInTransition) != 0 &&
            *static_cast<void* const*>(message->payload) == XuiGetOuter(scene->object))
        {
            scene->flags &= ~kSceneInTransition;
            if ((scene->flags & kScenePlaysTransition) == 0)
                XuiScene_EndTransition(scene->object, scene->transitionKind, scene->transitionMode);
        }
        return kXuiOk;
    case kXmSize:
        if (XuiElementData* const element = XuiElement_FromHandle(scene->object))
        {
            const auto* const size = static_cast<const XuiSizeData*>(message->payload);
            XuiElement_LayOutChildren(element, size->newWidth, size->newHeight);
            XuiElement_CacheLayout(element, size->newWidth, size->newHeight);
        }
        return kXuiOk;
    case kXmGetBasePath:
        return GiveString(scene->basePath, message);
    case kXmSetBasePath:
        return SetString(&scene->basePath, message);
    case kXmGetVisualPrefix:
        return GiveString(scene->visualPrefix, message);
    case kXmSetVisualPrefix:
        return SetString(&scene->visualPrefix, message);
    case kXmGetBackScene:
        message->isHandled = 1;
        *static_cast<void**>(message->payload) = scene->backScene;
        return kXuiOk;
    case kXmSetBackScene:
    {
        auto* const scenes = static_cast<void**>(message->payload);
        message->isHandled = 1;
        scenes[1] = scene->backScene;
        scene->backScene = XuiGetOuter(scenes[0]);
        return kXuiOk;
    }
    case kXmTransitionStart:
    {
        const int32_t result = XuiScene_OnTransitionStart(scene, static_cast<XuiTransitionData*>(message->payload),
                                                          &message->isHandled);
        if (result >= 0 && (scene->flags & kSceneInterrupts) != 0)
            XuiSetTimer(scene->object, kInterruptTimer, 250);
        return result;
    }
    case kXmTransitionEnd:
        message->isHandled = 1;
        if ((scene->flags & kSceneInterrupts) != 0)
            XuiKillTimer(scene->object, kInterruptTimer);
        return kXuiOk;
    case kXmKeyDown:
    case kXmKeyUp:
        for (size_t i = 0; i < scene->unfocusedInputControls.size(); ++i)
        {
            XuiSendMessage(scene->unfocusedInputControls[i], message);
            if (message->isHandled)
                break;
        }
        return kXuiOk;
    case kXmTimer:
        OnTimer(scene, message);
        return kXuiOk;
    case kXm42:
        message->isHandled = 1;
        XuiScene_ProcessMessage_helper_82A31998(scene);
        return kXuiOk;
    case kXm2007:
    {
        auto* const current = static_cast<XuiCurrentItemData*>(message->payload);
        const bool valid = XuiScene_ProcessMessage_helper_82A2E038(scene);
        message->isHandled = 1;
        current->index = valid ? XuiControl_GetTabIndex(scene->currentControl) : -1;
        current->control = valid ? scene->currentControl : nullptr;
        return kXuiOk;
    }
    case kXm2008:
        return SelectControl(scene, message);
    default:
        return kXuiOk;
    }
}

// 0x82A3CD40. Once its timeline ends the scene goes back to where it was.
int32_t XuiTransition_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    const auto* const transition = static_cast<const XuiTransitionInstance*>(instance);
    if (message->id != kXmTimelineEnd || *static_cast<void* const*>(message->payload) != transition->object)
        return kXuiOk;
    message->isHandled = 1;
    void* parent = nullptr;
    void* scene = nullptr;
    XuiElementGetParent(transition->object, &parent);
    XuiElementGetFirstChild(transition->object, &scene);
    XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    if (!parent || !data)
        return kXuiOk;
    const bool inTransition = (data->flags & kSceneInTransition) != 0;
    if (inTransition || !transition->mode)
    {
        XuiSetLoading(1);
        XuiElementUnlink(scene);
        void* next = nullptr;
        XuiElementGetNext(transition->object, &next);
        XuiElementInsertChild(parent, scene, transition->object, next);
        XuiSetLoading(0);
        XuiTransition_ObjectProc_helper_82A374D0(transition, scene);
    }
    data->flags &= ~kScenePlaysTransition;
    if (!inTransition)
    {
        XuiTransition_ObjectProc_helper_82A374D0(transition, scene);
        XuiScene_EndTransition(scene, transition->kind, transition->mode);
    }
    XuiDestroyObject(transition->object);
    return kXuiOk;
}

// 0x82A16380. 1 never interrupts, 2 does, and the default never does either.
int32_t XuiScene_SetInterruptTransitions(uint32_t, void* object, const XUIElementPropVal* value)
{
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    auto* const scene = static_cast<XuiSceneData*>(instance);
    if (!scene || value->type != kXuiValueUnsigned || XuiValue_Number(value) > 2)
        return kXuiErrorArgument;
    scene->interruptTransitions = XuiValue_Number(value);
    if (scene->interruptTransitions == 2)
        scene->flags |= kSceneInterrupts;
    else
        scene->flags &= ~kSceneInterrupts;
    return kXuiOk;
}

bool ValidUser(uint8_t user)
{
    return user < 4 || user == kXuiAnyUser || user == kNoFocus || user == kFocusUser;
}

uint8_t ResolveUser(void* element, uint8_t user)
{
    if (user != kFocusUser)
        return user;
    void* const inside = XuiElementGetFocusInside(element);
    return inside ? XuiElementGetFocusUser(inside) : kXuiAnyUser;
}

void SetOtherScene(void* scene, void* other)
{
    if (XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene))
        data->otherScene = other;
}
} // namespace

// 0x82A22D90
int32_t XuiScene_Register()
{
    static const XuiPropDef properties[] = {
        XuiMakeProp(u"DefaultFocus", kXuiValueString, offsetof(XuiSceneData, defaultFocus), XuiDefault_EmptyString(), 8),
        XuiMakeProp(u"TransFrom", kXuiValueString, offsetof(XuiSceneData, transFrom), XuiDefault_EmptyString()),
        XuiMakeProp(u"TransTo", kXuiValueString, offsetof(XuiSceneData, transTo), XuiDefault_EmptyString()),
        XuiMakeProp(u"TransBackFrom", kXuiValueString, offsetof(XuiSceneData, transBackFrom), XuiDefault_EmptyString()),
        XuiMakeProp(u"TransBackTo", kXuiValueString, offsetof(XuiSceneData, transBackTo), XuiDefault_EmptyString()),
        XuiMakeProp(u"InterruptTransitions", kXuiValueUnsigned, offsetof(XuiSceneData, interruptTransitions), XuiDefault_Unsigned(0),
                    8, XuiScene_SetInterruptTransitions),
        XuiMakeBoolProp(u"IgnorePresses", offsetof(XuiSceneData, flags), kSceneIgnoresPresses, XuiDefault_False()),
    };
    return XuiClass_Register(u"XuiScene", u"XuiControl", XuiScene_ProcessMessage, XuiInstance_Create<XuiSceneData>,
                             XuiInstance_Delete<XuiSceneData>, properties, static_cast<uint32_t>(std::size(properties)),
                             &g_xuiSceneClass);
}

// 0x82A22838
int32_t XuiTransition_Register()
{
    return XuiClass_Register(u"XuiTransition", u"XuiElement", XuiTransition_ProcessMessage,
                             XuiInstance_Create<XuiTransitionInstance>, XuiInstance_Delete<XuiTransitionInstance>,
                             nullptr, 0, &g_xuiTransitionClass);
}

// 0x82A294C0. Loads a file and takes the first scene out of it; flags' 2 has it load its resources right away.
int32_t XuiSceneCreateEx(const char16_t* basePath, const char16_t* scenePath, void* initData, void** scene,
                         uint32_t flags)
{
    if (!scenePath || !scene)
        return kXuiErrorArgument;
    *scene = nullptr;
    std::u16string path = scenePath;
    if (!XuiTypeface_IsLocator(scenePath))
    {
        if (!basePath)
            return kErrorNoBasePath;
        char16_t* composed = nullptr;
        const int32_t result = XuiResourceComposeLocator(&composed, basePath, scenePath);
        if (result >= 0 && composed)
            path = composed;
        XuiFree(composed);
        if (result < 0)
            return result;
    }
    void* root = nullptr;
    int32_t result = XuiLoadFromXur(path.c_str(), &root, 0, flags);
    if (result < 0)
        return result;
    void* child = nullptr;
    XuiElementGetFirstChild(root, &child);
    while (child && !XuiGetClassObject(XuiGetOuter(child), g_xuiSceneClass))
    {
        void* next = nullptr;
        XuiElementGetNext(child, &next);
        child = next;
    }
    void* const found = child ? XuiGetOuter(child) : nullptr;
    result = found ? XuiElement_SendSetBasePath(found, path.c_str()) : kXuiErrorNoObject;
    if (result < 0)
    {
        XuiDestroyObject(root);
        return result;
    }
    XuiSetLoading(1);
    XuiElementUnlink(found);
    XuiDestroyObject(root);
    XuiSetLoading(0);
    result = XuiElementInit(found, initData);
    if (result < 0)
    {
        XuiDestroyObject(found);
        return result;
    }
    if ((flags & 2) != 0)
        BroadcastInitResources(found);
    *scene = found;
    return kXuiOk;
}

// 0x82A29778
int32_t XuiSceneCreate(const char16_t* basePath, const char16_t* scenePath, void* initData, void** scene)
{
    return XuiSceneCreateEx(basePath, scenePath, initData, scene, 0);
}

// 0x82A25718. The number the names of the frames of its transitions end with, for the scenes it goes to or comes from.
int32_t XuiSceneSetBackScene(void* scene, uint32_t index, uint32_t backScene)
{
    XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(scene);
    if (!data)
        return kXuiErrorNoObject;
    (index == 1 ? data->destinationTransition : data->sourceTransition) = backScene;
    return kXuiOk;
}

// 0x82A26050
void* XuiSceneNavigate_ExchangeUnknown20(void* scene, void* back)
{
    XuiMessage message{};
    void* scenes[2] = {};
    XuiObject_XuiMessage_82A661E0(&message, kXmSetBackScene);
    XuiObject_XuiMessageSetData(&message, scenes, sizeof(scenes));
    scenes[0] = back;
    XuiSendMessage(scene, &message);
    return scenes[1];
}

// 0x82A27098. Ends the transitions of the scene and of the one it's navigating with.
void App_util_82A27098(void* object)
{
    const XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(object);
    if (!data)
        return;
    void* const other = data->otherScene ? data->otherScene : XuiSceneNavigate_GetUnknown20(object);
    if (InTransition(other))
        SendPlain(other, kXm42);
    if (InTransition(object))
        SendPlain(object, kXm42);
}

// 0x82A29790
int32_t XuiScene_PlayTransBackFrom(void* object)
{
    const XuiSceneData* const data = XuiSceneNavigate_XuiGetInstance(object);
    return data ? XuiScene_PlayTransition(object, data->transBackFrom, kTransBackFrom, 2) : kXuiErrorNoObject;
}

// 0x82A29B10
void XuiSceneNavigateFirst(void* parent, void* scene, uint8_t slot)
{
    if (!ValidUser(slot) || !scene)
        return;
    void* const outer = XuiGetOuter(scene);
    const uint8_t user = ResolveUser(parent, slot);
    if (XuiSceneNavigate_ExchangeUnknown20(outer, nullptr))
        return;
    void* current = nullptr;
    XuiElementGetParent(outer, &current);
    if (!current)
    {
        XuiElementData* const element = XuiElement_FromHandle(parent);
        if (!element || XuiElementData_InsertChild(element, outer) < 0)
            return;
    }
    BroadcastInitResources(outer);
    if (user != kNoFocus)
        XuiElementInitFocus(outer, user, 1);
    XuiElementEnableInput(outer, 0);
    XuiScene_PlayTransTo(outer);
}

// 0x82A29C50
int32_t XuiScene_NavigateForward(void* scene, int32_t stayVisible, void* forward, uint8_t user)
{
    if (!ValidUser(user) || !scene || !forward)
        return kXuiErrorArgument;
    void* const from = XuiGetOuter(scene);
    user = ResolveUser(from, user);
    // The scene may send it elsewhere, or stop it.
    XuiMessage message{};
    void* to = nullptr;
    XuiObject_XuiMessage_82A661E0(&message, kXm43);
    XuiObject_XuiMessageSetData(&message, &to, sizeof(to));
    to = XuiGetOuter(forward);
    XuiSendMessage(from, &message);
    if (!to)
        return 1;
    if (XuiSceneNavigate_ExchangeUnknown20(to, from))
        return kXuiErrorUnexpected;
    App_util_82A27098(from);
    void* parent = nullptr;
    XuiElementGetParent(to, &parent);
    if (!parent)
    {
        XuiElementGetParent(from, &parent);
        if (!parent)
            return kErrorNoParent;
        void* next = nullptr;
        XuiElementGetNext(from, &next);
        const int32_t result = XuiElementInsertChild(parent, to, from, next);
        if (result < 0)
            return result;
    }
    BroadcastInitResources(to);
    if (user != kNoFocus)
        XuiElementInitFocus(to, user, 1);
    XuiElementEnableInput(from, 0);
    XuiElementEnableInput(to, 0);
    SetOtherScene(from, to);
    XuiScene_PlayTransFrom(from, stayVisible == 0);
    XuiScene_PlayTransTo(to);
    return kXuiOk;
}

// 0x82A29E40. The scenes between the two are destroyed, and so is the one left once it's gone.
int32_t XuiScene_NavigateBackTo(void* scene, void* back, uint8_t user)
{
    if (!ValidUser(user) || !scene || !back)
        return kXuiErrorArgument;
    void* const from = XuiGetOuter(scene);
    void* const to = XuiGetOuter(back);
    user = ResolveUser(from, user);
    void* const previous = XuiSceneNavigate_GetUnknown20(from);
    void* found = previous;
    while (found && found != to)
        found = XuiSceneNavigate_GetUnknown20(found);
    if (!found)
        return kXuiErrorUnexpected;
    App_util_82A27098(from);
    if (previous != to)
    {
        void* between = XuiSceneNavigate_ExchangeUnknown20(from, to);
        while (between && between != to)
        {
            void* const next = XuiSceneNavigate_ExchangeUnknown20(between, nullptr);
            XuiDestroyObject(between);
            between = next;
        }
    }
    void* parent = nullptr;
    XuiElementGetParent(to, &parent);
    if (!parent)
    {
        XuiElementGetParent(from, &parent);
        if (!parent)
            return kErrorNoParent;
        void* before = nullptr;
        XuiElement_util_82A25000(from, &before);
        const int32_t result = XuiElementInsertChild(parent, to, before, from);
        if (result < 0)
            return result;
        BroadcastInitResources(to);
    }
    XuiMessage message{};
    void* left = nullptr;
    XuiObject_XuiMessage_82A661E0(&message, kXm26);
    XuiObject_XuiMessageSetData(&message, &left, sizeof(left));
    left = from;
    XuiSendMessage(to, &message);
    if (user != kNoFocus)
        XuiElementInitFocus(to, user, 1);
    XuiElementEnableInput(from, 0);
    XuiElementEnableInput(to, 0);
    SetOtherScene(to, from);
    XuiScene_PlayTransBackFrom(from);
    XuiScene_PlayTransBackTo(to);
    return kXuiOk;
}
