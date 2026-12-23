#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

// The canvas, visuals and groups, and the base paths and visual prefixes their children ask them for.

void* g_xuiVisualClass = nullptr; // 0x82DA3480
void* g_xuiCanvasClass = nullptr; // 0x82DA8F6C
void* g_xuiGroupClass = nullptr;  // 0x82DA8F94

namespace
{
struct XuiCanvasData // 12 bytes on the Xbox
{
    void* object = nullptr;           // 0x00
    char16_t* basePath = nullptr;     // 0x04, its base path
    char16_t* visualPrefix = nullptr; // 0x08, its visual prefix

    XuiCanvasData() = default;
    XuiCanvasData(const XuiCanvasData&) = delete;
    XuiCanvasData& operator=(const XuiCanvasData&) = delete;
    ~XuiCanvasData()
    {
        XuiFree(basePath);
        XuiFree(visualPrefix);
    }
};

struct XuiVisualData // 8 bytes on the Xbox
{
    void* object = nullptr;           // 0x00
    char16_t* visualPrefix = nullptr; // 0x04, its visual prefix

    XuiVisualData() = default;
    XuiVisualData(const XuiVisualData&) = delete;
    XuiVisualData& operator=(const XuiVisualData&) = delete;
    ~XuiVisualData() { XuiFree(visualPrefix); }
};

struct XuiGroupData // 8 bytes on the Xbox
{
    void* object = nullptr;    // 0x00
    void* lastFocus = nullptr; // 0x04, its child that had the focus last
};

int32_t SetString(char16_t** string, XuiMessage* message)
{
    const int32_t result = XuiClass_XuiCopyString(string, *static_cast<const char16_t* const*>(message->payload));
    if (result >= 0)
        message->isHandled = 1;
    return result;
}

int32_t GiveString(const char16_t* string, XuiMessage* message)
{
    *static_cast<const char16_t**>(message->payload) = string;
    message->isHandled = 1;
    return kXuiOk;
}

// 0x82A33258
int32_t XuiCanvas_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const canvas = static_cast<XuiCanvasData*>(instance);
    switch (message->id)
    {
    case kXmGetBasePath:
        return GiveString(canvas->basePath, message);
    case kXmSetBasePath:
        return SetString(&canvas->basePath, message);
    case kXmGetVisualPrefix:
        return GiveString(canvas->visualPrefix, message);
    case kXmSetVisualPrefix:
        return SetString(&canvas->visualPrefix, message);
    default:
        return kXuiOk;
    }
}

// 0x82A32220
void XuiVisual_ResizeTo(const XuiVisualData* visual, float width, float height)
{
    XuiElementData* const element = XuiElement_FromHandle(visual->object);
    float oldWidth = 0.0f;
    float oldHeight = 0.0f;
    if (!element || XuiElementGetBounds(visual->object, &oldWidth, &oldHeight) < 0)
        return;
    if (oldWidth == width && oldHeight == height)
        return;
    XuiElementSetBounds(visual->object, width, height);
    XuiElement_LayOutChildren(element, width, height);
    XuiElement_CacheLayout(element, width, height);
}

// 0x82A322E8. A visual is as big as its control.
int32_t XuiVisual_ProcessMessage(void*, XuiMessage* message, void* instance)
{
    auto* const visual = static_cast<XuiVisualData*>(instance);
    switch (message->id)
    {
    case kXmParentChanged:
    {
        const auto* const data = static_cast<const XuiParentChangedData*>(message->payload);
        float width = 0.0f;
        float height = 0.0f;
        if (data->hasParent && data->newParent && XuiGetClassObject(data->newParent, g_xuiControlClass) &&
            XuiElementGetBounds(data->newParent, &width, &height) >= 0)
            XuiVisual_ResizeTo(visual, width, height);
        message->isHandled = 1;
        return kXuiOk;
    }
    case kXm8:
    {
        const auto* const data = static_cast<const XuiSizeData*>(message->payload);
        XuiVisual_ResizeTo(visual, data->newWidth, data->newHeight);
        message->isHandled = 1;
        return kXuiOk;
    }
    case kXmGetBasePath:
        return GiveString(XuiSkinLocator(XuiElementGetVisualPrefix(visual->object)), message);
    case kXmGetVisualPrefix:
        return GiveString(visual->visualPrefix, message);
    case kXmSetVisualPrefix:
        return SetString(&visual->visualPrefix, message);
    case kXm2048:
        static_cast<XuiNavigateData*>(message->payload)->isStopped = 1;
        message->isHandled = 1;
        return kXuiOk;
    default:
        return kXuiOk;
    }
}

// The first control in the group, or null; navigating to it may be stopped.
void* FirstControl(const XuiGroupData* group)
{
    XuiMessage message{};
    XuiNavigateData data{};
    XuiMsgInit_XM_2048(&message, &data, 2, group->object);
    XuiSendMessage(group->object, &message);
    return message.isHandled && !data.isStopped ? data.target : nullptr;
}

// 0x82A2E110
bool XuiGroup_ObjectProc_helper_82A2E110(const XuiGroupData* group)
{
    return XuiHandleIsValid(group->lastFocus) && XuiElementIsDescendant_thunk(group->object, group->lastFocus);
}

int32_t SetFocus(XuiGroupData* group, XuiMessage* message)
{
    const auto* const focus = static_cast<const XuiFocusData*>(message->payload);
    message->isHandled = 1;
    void* const outer = XuiGetOuter(group->object);
    XuiMessage notify{};
    XuiNotifyData notifyData{};
    void* previous = nullptr;
    XuiMsgInit_XM_NOTIFY_2(&notify, &notifyData, &previous, outer, focus->otherElement);
    void* parent = nullptr;
    XuiElementGetParent(outer, &parent);
    XuiBubbleMessage(parent, &notify);
    if (!XuiGroup_ObjectProc_helper_82A2E110(group))
        group->lastFocus = nullptr;
    else if (j_XuiElementSetUserFocus(group->lastFocus, focus->user) >= 0)
        return kXuiOk;
    if (void* const first = FirstControl(group))
        j_XuiElementSetUserFocus(first, focus->user);
    return kXuiOk;
}
} // namespace

// 0x821CD128, with 0x82A32FF8
int32_t XuiGroup_ObjectProc(void*, XuiMessage* message, void* instance)
{
    auto* const group = static_cast<XuiGroupData*>(instance);
    switch (message->id)
    {
    case kXmWantFocus:
        message->isHandled = 1;
        *static_cast<int32_t*>(message->payload) = FirstControl(group) != nullptr;
        return kXuiOk;
    case kXmSetFocus:
        return SetFocus(group, message);
    case kXmNotify:
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        void* child = nullptr;
        if (notify->kind == kXnSetFocus && XuiElementIsDescendant(group->object, notify->source, &child))
            group->lastFocus = child;
        return kXuiOk;
    }
    case kXmSize:
        if (XuiElementData* const element = XuiElement_FromHandle(group->object))
        {
            const auto* const size = static_cast<const XuiSizeData*>(message->payload);
            XuiElement_LayOutChildren(element, size->newWidth, size->newHeight);
            XuiElement_CacheLayout(element, size->newWidth, size->newHeight);
        }
        return kXuiOk;
    default:
        return kXuiOk;
    }
}

// 0x82A1F950
int32_t XuiCanvas_Register()
{
    return XuiClass_Register(u"XuiCanvas", u"XuiElement", XuiCanvas_ProcessMessage, XuiInstance_Create<XuiCanvasData>,
                             XuiInstance_Delete<XuiCanvasData>, nullptr, 0, &g_xuiCanvasClass);
}

// 0x82A1FB90
int32_t XuiVisual_Register()
{
    return XuiClass_Register(u"XuiVisual", u"XuiElement", XuiVisual_ProcessMessage, XuiInstance_Create<XuiVisualData>,
                             XuiInstance_Delete<XuiVisualData>, nullptr, 0, &g_xuiVisualClass);
}

// 0x82A20160
int32_t XuiGroup_Register()
{
    return XuiClass_Register(u"XuiGroup", u"XuiElement", XuiGroup_ObjectProc, XuiInstance_Create<XuiGroupData>,
                             XuiInstance_Delete<XuiGroupData>, nullptr, 0, &g_xuiGroupClass);
}

namespace
{
const char16_t* AskForString(void* element, uint32_t id)
{
    XuiMessage message{};
    const char16_t* string = nullptr;
    XuiObject_XuiMessage_82A661E0(&message, id);
    XuiObject_XuiMessageSetData(&message, &string, sizeof(string));
    return XuiBubbleMessage(XuiGetOuter(element), &message) < 0 ? nullptr : string;
}

int32_t SendString(void* element, uint32_t id, const char16_t* text)
{
    XuiMessage message{};
    const char16_t* string = nullptr;
    XuiObject_XuiMessage_82A661E0(&message, id);
    XuiObject_XuiMessageSetData(&message, &string, sizeof(string));
    string = text;
    return XuiSendMessage(XuiGetOuter(element), &message);
}
} // namespace

// 0x82A2FA10
const char16_t* XuiElementGetBasePath(void* element)
{
    return AskForString(element, kXmGetBasePath);
}

// 0x82A25ED8
int32_t XuiElement_SendSetBasePath(void* element, const char16_t* path)
{
    return SendString(element, kXmSetBasePath, path);
}

// 0x82A25E28
const char16_t* XuiElementGetVisualPrefix(void* element)
{
    return AskForString(element, kXmGetVisualPrefix);
}

// 0x82A25E80
int32_t XuiElementSetVisualPrefix(void* element, const char16_t* prefix)
{
    return SendString(element, kXmSetVisualPrefix, prefix);
}
