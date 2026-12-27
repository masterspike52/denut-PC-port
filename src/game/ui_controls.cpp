#include "game/ui_controls.h"

#include <cstddef>
#include <cstring>
#include <iterator>

#include "core/asset_key.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/loading_screen.h"
#include "game/loading_tips.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/speech_bubble.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "game/xui_list.h"
#include "libraries/d3d.h"
#include "libraries/xui.h"

void* g_dynamicTextureBaseClass;
void* g_dynamicTextureClass;
void* g_messageBoxControlBaseClass; // 0x82E0BC38
void* g_messageBoxControlClass;     // 0x82E0BC3C
void* g_sliderBaseClass;            // 0x82E0BC48
void* g_sliderClass;                // 0x82E0BC4C
Button* g_pressedButton;            // 0x82E19A34

namespace
{
constexpr uint32_t kMessageDestroy = 10;
constexpr uint32_t kMessageInit = 19;
constexpr uint32_t kMessageGetText = 2015;
constexpr uint32_t kMessageGetImage = 2017;
constexpr uint32_t kMessageSetBrush = 2018;
constexpr uint32_t kMessageUpdate = 0x08000001;
constexpr uint32_t kMessageRelease = 0x08000002;
constexpr uint32_t kMessagePress = 0x08000003;
constexpr uint32_t kMessageWorld = 0x08000004;
constexpr int32_t kWorldMessage163 = 163;
constexpr int32_t kEOutOfMemory = static_cast<int32_t>(0x8007000Eu);

constexpr uint32_t kFirstPadKey = 0x5800;
constexpr uint32_t kPadKeyCount = 0x38;

enum KeyState : int32_t
{
    kKeyPressed = 1,
    kKeyHeld = 2,
    kKeyUp = 3,
};

enum ButtonFrame : int32_t
{
    kFramePress,
    kFrameEndPress,
    kFrameHold,
    kFrameEndHold,
    kFrameRelease,
    kFrameEndRelease,
};

// off_82D90EB0
const char16_t* const kButtonFrames[kButtonFrameCount] = {u"Rare_PressButton",   u"Rare_EndPressButton",
                                                          u"Rare_HoldButton",    u"Rare_EndHoldButton",
                                                          u"Rare_ReleaseButton", u"Rare_EndReleaseButton"};

constexpr uint32_t kTextureFormat = 0x18280186;
constexpr uint32_t kDepthFormat = 0x1A220197;
constexpr uint32_t kDepthBase = 0x400;
constexpr uint32_t kMultisample4x = 2;

// The dynamic texture's quad: FLOAT2 position, two FLOAT2 texcoords.
struct QuadVertex
{
    float x;
    float y;
    float uv[2][2];
};

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

void SetBit2934(D3DDevice* device, uint32_t bit)
{
    device->depthStencil = (device->depthStencil & ~4u) | ((bit & 1) << 2);
    device->dirtyStates |= 0x800;
}

void SetLow2948(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | (value & 7);
    device->dirtyStates |= 0x40;
}

// depthStencil's bits 1 and 0 follow these only while a depth surface is set.
void Set2E6C(D3DDevice* device, uint32_t value)
{
    device->depthEnabled = value;
    device->depthStencil = (device->depthStencil & ~2u) | (((device->depthStencilSurface ? value : 0) & 1) << 1);
    device->dirtyStates |= 0x20800;
}

void Set2E70(D3DDevice* device, uint32_t value)
{
    device->stencilEnabled = value;
    device->depthStencil = (device->depthStencil & ~1u) | ((device->depthStencilSurface ? value : 0) & 1);
    device->dirtyStates |= 0x20800;
}

uint32_t RoundUpTo32(uint32_t value)
{
    return (value + 31) & ~31u;
}

Button* ButtonFromHandle(void* object)
{
    if (!g_buttonClass)
    {
        g_buttonClass = XuiFindClass(u"XuiClass_Button_c");
        g_buttonBaseClass = XuiFindClass(u"XuiButton");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<Button*>(instance);
}

uint32_t NumberProperty(void* object, const char16_t* name)
{
    uint32_t id = 0;
    XuiObjectGetPropertyId(object, name, &id);
    XUIElementPropVal value;
    XUIElementPropVal_Init(&value);
    XUIElementPropVal_SetUint(&value, 0);
    XuiObjectGetProperty(object, id, 0, &value);
    uint32_t number;
    std::memcpy(&number, &value.pointer, sizeof(number));
    XUIElementPropVal_Clear(&value);
    return number;
}

// Whether the message is one the button's scene doesn't take.
bool SceneIgnores(const UIScene* scene, const XuiMessage* message)
{
    return message->isWorldStopped && scene->description->pausesWithWorld;
}

// The keys the button steps: all of them, or its own; the Xbox steps the 16 bytes before them without one.
void KeyRange(const Button* button, int32_t* first, int32_t* end)
{
    if (button->acceptsAllInput)
    {
        *first = 0;
        *end = kButtonKeyCount;
        return;
    }
    const int32_t index = VkPad_ToButtonIndex(button->pressKey);
    *first = index < 0 ? 0 : index;
    *end = index + 1;
}

// Lets the key go, playing the release.
void EndKey(Button* button, ButtonKey* key)
{
    key->state = kKeyUp;
    key->isReleased = 0;
    XuiClass_shared_823B0898(button, kFrameRelease, kFrameEndRelease, 0);
}

template <typename Control>
int32_t CreateControl(void* object, void** instance)
{
    *instance = nullptr;
    auto* const control = new Control();
    if (!control)
        return kEOutOfMemory;
    control->object = object;
    *instance = control;
    return 0;
}
} // namespace

void* Button::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void Button::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x823AEB90
int32_t XuiClass_Button_c_CreateInstance(void* object, void** instance)
{
    return CreateControl<Button>(object, instance);
}

// 0x823AEC78
const XuiPropDef* XuiClass_Button_c_GetPropDefs(uint32_t* count)
{
    static const XuiPropDef kProperties[] = {
        {0, 0, static_cast<uint32_t>(offsetof(Button, imagePaths)), 0, u"ImagePath_1", kXuiPropString,
         XuiDefault_EmptyString(), 0, Button_GetImagePath, Button_SetImagePath, 0},
        {0, 1, static_cast<uint32_t>(offsetof(Button, imagePaths) + sizeof(char16_t*)), 0, u"ImagePath_2", kXuiPropString,
         XuiDefault_EmptyString(), 0, Button_GetImagePath, Button_SetImagePath, 0},
        {0, 2, static_cast<uint32_t>(offsetof(Button, imagePaths) + 2 * sizeof(char16_t*)), 0, u"ImagePath_3",
         kXuiPropString, XuiDefault_EmptyString(), 0, Button_GetImagePath, Button_SetImagePath, 0},
        {0, 3, static_cast<uint32_t>(offsetof(Button, acceptsAllInput)), 0, u"AcceptAllInput", kXuiPropBool,
         XuiDefault_False(), 0, nullptr, nullptr, 0}};
    *count = static_cast<uint32_t>(std::size(kProperties));
    return kProperties;
}

// 0x823AF980 is the deleting form: this, then operator delete's Mem_Free.
// 0x823AF9D0
Button::~Button()
{
    if (this == g_pressedButton)
        g_pressedButton = nullptr;
    for (const char16_t*& path : imagePaths)
    {
        XuiFree(const_cast<char16_t*>(path));
        path = nullptr;
    }
}

// The vtable holds UIScene's ObjectProc, which hands the message to slot 1.
int32_t Button::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823AF850. Images past its own three come from the button it's based on.
int32_t Button::HandleMessage(XuiMessage* message)
{
    switch (message->id)
    {
    case kMessageInit:
        return UsesStr_AcceptAllInput(this);
    case kMessageGetImage:
    {
        auto* const data = static_cast<XuiImageData*>(message->payload);
        if (data->imageIndex > 0 && data->imageIndex <= kButtonImageCount)
        {
            data->path = imagePaths[data->imageIndex - 1];
        }
        else
        {
            void* base = nullptr;
            XuiGetBaseObject(object, &base);
            XuiMessage baseMessage;
            XuiImageData baseData{};
            // 0x823AF7F0, inlined here.
            XuiObject_XuiMessage_82A661E0(&baseMessage, kMessageGetImage);
            XuiObject_XuiMessageSetData(&baseMessage, &baseData, sizeof(baseData));
            XuiSendMessage(base, &baseMessage);
            data->path = baseData.path;
        }
        message->isHandled = 1;
        return 0;
    }
    case kMessageUpdate:
        return XuiClass_Button_c_vf1_helper_823B0110(this, message, &message->isHandled);
    case kMessagePress:
        return XuiClass_Button_c_vf1_helper_823AFEA8(this, message, &message->isHandled);
    case kMessageRelease:
        return XuiClass_Button_c_vf1_helper_823AFFE0(this, message, &message->isHandled);
    case kMessageWorld:
        return XuiClass_Button_c_vf1_helper_823B0590(this, message);
    default:
        return 0;
    }
}

// 0x823AFA40. The start and back menu keys stand for A and B.
int32_t UsesStr_AcceptAllInput(Button* button)
{
    constexpr uint32_t kKeyA = 0x5800;
    constexpr uint32_t kKeyB = 0x5801;
    constexpr uint32_t kKeyMenuA = 0x5840;
    constexpr uint32_t kKeyMenuB = 0x5841;
    uint32_t key = NumberProperty(button->object, u"PressKey");
    if (key == kKeyMenuA)
        key = kKeyA;
    else if (key == kKeyMenuB)
        key = kKeyB;
    button->pressKey = key;
    button->acceptsAllInput = static_cast<int32_t>(NumberProperty(button->object, u"AcceptAllInput"));
    button->unfocusedInput = static_cast<int32_t>(NumberProperty(button->object, u"UnfocusedInput"));
    return 0;
}

// 0x823AFBD0
int32_t Button_GetImagePath(uint32_t index, void* object, XUIElementPropVal* value)
{
    XUIElementPropVal_SetString(value, ButtonFromHandle(object)->imagePaths[index]);
    return 0;
}

// 0x823AFC48. The button keeps the value's string and frees it as it goes.
int32_t Button_SetImagePath(uint32_t index, void* object, const XUIElementPropVal* value)
{
    ButtonFromHandle(object)->imagePaths[index] = static_cast<const char16_t*>(value->pointer);
    return 0;
}

// 0x823AFCC0. An inactive scene counts as taking the press.
bool XuiClass_Button_c_vf1_helper_823AFCC0(Button* button, uint32_t key, uint8_t user, int32_t taken)
{
    ButtonKey& state = button->keys[VkPad_ToButtonIndex(key)];
    state.pressTime = 0.0f;
    state.isTaken = taken;
    state.state = kKeyPressed;
    state.isReleased = 0;
    button->user = user;
    button->playsPress = !state.isTaken && !button->acceptsAllInput;
    XuiClass_shared_823B0898(button, kFramePress, kFrameEndPress, 0);
    if (state.isTaken)
        return false;
    UIScene* const scene = XuiElement_GetOwnerScene(button);
    const int32_t took = scene->IsActive() ? scene->vf13(button->object, static_cast<int32_t>(key), user) : 1;
    state.isTaken = took == 0;
    if (took)
    {
        g_pressedButton = button;
        UsesStr_buttonA(button);
    }
    return state.isTaken == 0;
}

// 0x823AFE00. The Xbox compares the bytes of the id's address, so none match; nothing uses the answer either way.
void UsesStr_buttonA(Button* button)
{
    const char16_t* id = nullptr;
    XuiObject_XuiGetInstance_wrapper_82242A68(button->object, &id);
    if (!id)
        return;
    for (const char16_t* const name : {u"buttonA", u"buttonB", u"buttonX", u"buttonY"})
    {
        if (WString_Compare(id, name) == 0)
        {
            XuiElementIsShown(XuiElement_GetOwnerScene(button)->object);
            return;
        }
    }
}

// 0x823AFEA8. Only one button is pressed at a time.
int32_t XuiClass_Button_c_vf1_helper_823AFEA8(Button* button, XuiMessage* message, int32_t* handled)
{
    const auto* const keystroke = reinterpret_cast<const XuiKeystrokeMessage*>(message);
    uint32_t key;
    std::memcpy(&key, keystroke->keyData, sizeof(key));
    if (SceneIgnores(XuiElement_GetOwnerScene(button), message) || g_pressedButton ||
        !XuiControlIsEnabled(button->object) || (!button->unfocusedInput && keystroke->focus != button->object) ||
        (!button->acceptsAllInput && key != button->pressKey))
        return 0;
    UIScene* const scene = XuiElement_GetOwnerScene(button);
    if (!button->playerSlotRead)
    {
        button->playerSlotRead = 1;
        button->playerSlot = scene->userIndex;
    }
    if (!scene->IsActive())
        return 0;
    const int32_t index = VkPad_ToButtonIndex(key);
    if (index < 0 || button->keys[index].state != kKeyUp)
        return 0;
    const uint8_t user = keystroke->keyData[12];
    if (XuiClass_Button_c_vf1_helper_823AFCC0(button, key, user, message->isKeyConsumed))
        message->isKeyConsumed = 1;
    *handled = 1;
    return 0;
}

// 0x823AFFE0. The next update lets the key go.
int32_t XuiClass_Button_c_vf1_helper_823AFFE0(Button* button, XuiMessage* message, int32_t* handled)
{
    const auto* const keystroke = reinterpret_cast<const XuiKeystrokeMessage*>(message);
    uint32_t key;
    std::memcpy(&key, keystroke->keyData, sizeof(key));
    if (SceneIgnores(XuiElement_GetOwnerScene(button), message) || (!button->acceptsAllInput && key != button->pressKey))
        return 0;
    const int32_t index = VkPad_ToButtonIndex(key);
    if (index < 0)
        return 0;
    ButtonKey& state = button->keys[index];
    if (state.state != kKeyUp)
    {
        state.isReleased = 1;
        message->isKeyConsumed = state.isTaken == 0;
        *handled = 1;
    }
    return 0;
}

// 0x823B0110. A press lasts its time however soon the key is let go; one that can be held then waits for that.
int32_t XuiClass_Button_c_vf1_helper_823B0110(Button* button, XuiMessage* message, int32_t* handled)
{
    *handled = 1;
    if (SceneIgnores(XuiElement_GetOwnerScene(button), message))
        return 0;
    void* visual = nullptr;
    if (!button->framesFound && XuiControlGetVisual(button->object, &visual) >= 0)
    {
        button->framesFound = 1;
        for (int32_t i = 0; i < kButtonFrameCount; ++i)
        {
            XuiElementFindNamedFrame(visual, kButtonFrames[i], &button->frames[i]);
            if (button->frames[i] == -1)
            {
                button->framesFound = 0;
                break;
            }
        }
    }

    int32_t first;
    int32_t end;
    KeyRange(button, &first, &end);
    for (int32_t i = first; i < end; ++i)
    {
        ButtonKey& state = button->keys[i];
        if (state.state == kKeyHeld)
        {
            if (state.isReleased)
                XuiClass_Button_c_vf1_helper_823B0498(button, &state, i, 0); // inlined on the Xbox
            continue;
        }
        if (state.state != kKeyPressed)
            continue;
        state.pressTime += g_frameTime;
        if (button->holdDelay > state.pressTime)
            continue;
        if (!state.isReleased && button->canHold)
        {
            state.state = kKeyHeld;
            XuiClass_shared_823B0898(button, kFrameHold, kFrameEndHold, 1);
            if (!state.isTaken)
            {
                UIScene* const scene = XuiElement_GetOwnerScene(button);
                if (scene->IsActive())
                    scene->vf10();
            }
            continue;
        }
        EndKey(button, &state);
        if (!state.isTaken)
        {
            UIScene* const scene = XuiElement_GetOwnerScene(button);
            if (scene->IsActive())
                scene->vf12(button->object, static_cast<int32_t>(VkPad_FromButtonIndex(i)),
                            static_cast<uint8_t>(button->user));
            g_pressedButton = nullptr;
        }
    }
    return 0;
}

// 0x823B0498. Lets a held key go, if it was or it's forced to.
void XuiClass_Button_c_vf1_helper_823B0498(Button* button, ButtonKey* key, int32_t, int32_t force)
{
    if (!key->isReleased && !force)
        return;
    EndKey(button, key);
    if (key->isTaken)
        return;
    UIScene* const scene = XuiElement_GetOwnerScene(button);
    if (scene->IsActive())
        scene->vf11();
    if (button == g_pressedButton)
        g_pressedButton = nullptr;
}

// 0x823B0590. World message 163 lets every held key go.
int32_t XuiClass_Button_c_vf1_helper_823B0590(Button* button, XuiMessage* message)
{
    const auto* const world = static_cast<const WorldMessage*>(reinterpret_cast<XuiWorldMessage*>(message)->worldMessage);
    if (world->type != kWorldMessage163)
        return 0;
    int32_t first;
    int32_t end;
    KeyRange(button, &first, &end);
    for (int32_t i = first; i < end; ++i)
    {
        if (button->keys[i].state == kKeyHeld)
            XuiClass_Button_c_vf1_helper_823B0498(button, &button->keys[i], i, 1);
    }
    return 0;
}

// 0x823B0090. The scene of the nearest parent that isn't a group.
UIScene* XuiElement_GetOwnerScene(const Button* button)
{
    void* parent = nullptr;
    XuiElementGetParent(button->object, &parent);
    while (XuiGetObjectClass(parent) == XuiFindClass(u"XuiGroup"))
        XuiElementGetParent(parent, &parent);
    return UIScene_FromObject(parent);
}

// 0x823B0898
bool XuiClass_shared_823B0898(Button* button, int32_t start, int32_t end, int32_t loop)
{
    if (!button->framesFound || !button->playsPress)
        return false;
    void* visual = nullptr;
    XuiControlGetVisual(button->object, &visual);
    return XuiElementPlayTimeline(visual, button->frames[start], button->frames[start], button->frames[end], loop,
                                  0) >= 0;
}

// 0x823B0640. The Xbox leaves the range check to its callers.
int32_t VkPad_ToButtonIndex(uint32_t key)
{
    const uint32_t offset = key - kFirstPadKey;
    if (offset >= kPadKeyCount || (offset & 8))
        return -1;
    return static_cast<int32_t>((offset >> 4) * 8 + (offset & 7));
}

// 0x823B0770. A past the last; the Xbox leaves that check to its callers.
uint32_t VkPad_FromButtonIndex(int32_t index)
{
    const auto place = static_cast<uint32_t>(index);
    if (place >= static_cast<uint32_t>(kButtonKeyCount))
        return kFirstPadKey;
    return kFirstPadKey + ((place / 8) << 4) + place % 8;
}

void* DialogSceneView_A0::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void DialogSceneView_A0::operator delete(void* block)
{
    Mem_Free(block);
}

// The Xbox leaves the surfaces, sizes, cullMode and maskTexture unset.
DialogSceneView_A0::DialogSceneView_A0()
    : object(nullptr), app(g_app), brush(nullptr), texture(nullptr), colourSurface(nullptr), depthSurface(nullptr), rect{},
      width(0), height(0), surfaceWidth(0), surfaceHeight(0), draw(nullptr), drawData(nullptr), cullMode(0), maskTexture(nullptr)
{
}

// 0x823AEE30
int32_t XuiClass_DynamicTexture_c_CreateInstance(void* object, void** instance)
{
    return CreateControl<DialogSceneView_A0>(object, instance);
}

// 0x823B0A38 is the deleting form: this, then operator delete's Mem_Free.
// 0x823B0A88
DialogSceneView_A0::~DialogSceneView_A0()
{
    Render_ResetDeviceState();
    Resource_UnbindAndRelease(&texture);
    if (depthSurface)
    {
        D3DResource_Release(depthSurface);
        depthSurface = nullptr;
    }
    if (colourSurface)
    {
        D3DResource_Release(colourSurface);
        colourSurface = nullptr;
    }
    XuiBrush_Delete(brush);
}

// The vtable holds UIScene's ObjectProc, which hands the message to slot 1.
int32_t DialogSceneView_A0::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823B09D0
int32_t DialogSceneView_A0::HandleMessage(XuiMessage* message)
{
    switch (message->id)
    {
    case kMessageInit:
        return XuiClass_DynamicTexture_c_CreateTextures(this);
    case kMessageGetImage:
        static_cast<XuiImageData*>(message->payload)->brush = brush;
        message->isHandled = 1;
        return 0;
    case kMessageUpdate:
        XuiClass_DynamicTexture_c_Render(this);
        return 0;
    default:
        return 0;
    }
}

namespace
{
// 0x823B0920. Message 2018 gives a visual's image its brush.
void InitSetBrushMessage(XuiMessage* message, XuiImageData* data, void* brush)
{
    XuiObject_XuiMessage_82A661E0(message, kMessageSetBrush);
    XuiObject_XuiMessageSetData(message, data, sizeof(XuiImageData));
    *data = XuiImageData{};
    data->brush = brush;
}

// 0x823B0988
int32_t SendSetBrush(void* object, void* brush)
{
    XuiMessage message;
    XuiImageData data;
    InitSetBrushMessage(&message, &data, brush);
    return XuiSendMessage(XuiGetOuter(object), &message);
}
} // namespace

// 0x823B0B08
int32_t XuiClass_DynamicTexture_c_CreateTextures(DialogSceneView_A0* texture)
{
    float width = 0.0f;
    float height = 0.0f;
    XuiElementGetBounds(texture->object, &width, &height);
    texture->width = RoundUpTo32(static_cast<uint32_t>(static_cast<int64_t>(width)));
    texture->height = RoundUpTo32(static_cast<uint32_t>(static_cast<int64_t>(height)));
    const float scale = Layout_PixelsPerUnit();
    texture->surfaceWidth = static_cast<uint32_t>(static_cast<float>(texture->width) * scale);
    texture->surfaceHeight = static_cast<uint32_t>(static_cast<float>(texture->height) * scale);
    texture->rect = {0, 0, static_cast<int32_t>(texture->surfaceWidth), static_cast<int32_t>(texture->surfaceHeight)};
    D3DSurfaceParameters parameters{};
    texture->colourSurface =
        D3DDevice_CreateSurface(texture->surfaceWidth, texture->surfaceHeight, kTextureFormat, kMultisample4x, &parameters);
    parameters.base = kDepthBase;
    texture->depthSurface =
        D3DDevice_CreateSurface(texture->surfaceWidth, texture->surfaceHeight, kDepthFormat, kMultisample4x, &parameters);
    texture->texture = D3DDevice_CreateTexture(texture->surfaceWidth, texture->surfaceHeight, 1, 1, 0, kTextureFormat, 0, 3);
    Common_util_823B1100(texture);
    XuiTexture_CreateFromD3DTexture(texture->texture, &texture->brush, texture->width, texture->height);
    SendSetBrush(texture->object, texture->brush);
    texture->maskTexture = nullptr;
    return 0;
}

// 0x823B0CA0. The Xbox also looks its parent's scene up and drops it.
void XuiClass_DynamicTexture_c_Render(DialogSceneView_A0* texture)
{
    if (!texture->draw)
        return;
    D3DDevice* const device = g_device;
    const D3DViewport viewport{0, 0, texture->surfaceWidth, texture->surfaceHeight, 1.0f, 0.0f};
    Render_SaveTargetsAndClear(&texture->rect);
    const uint32_t savedBit2934 = (device->depthStencil >> 2) & 1;
    const uint32_t saved2E6C = device->depthEnabled;
    const uint32_t saved2E70 = device->stencilEnabled;
    D3DDevice_SetRenderTarget(device, 0, texture->colourSurface);
    D3DDevice_SetDepthStencilSurface(device, texture->depthSurface);
    D3DDevice_SetStateBit30(device, 1);
    D3DDevice_SetStateBits21(device, 3);
    D3DDevice_SetStateBits24(device, 1);
    SetBit2934(device, 1);
    Set2E6C(device, 1);
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x40;
    device->dirtyStates |= 0x20800;
    Set2E70(device, 0);
    SetLow2948(device, static_cast<uint32_t>(texture->cullMode));
    Common_util_8225D188(device, 0);
    D3DDevice_SetViewport(device, &viewport);
    D3DDevice_ClearF(device, 0x3F, nullptr, nullptr, 0.0f, 0);

    uint64_t unk[3] = {};
    texture->draw(unk, texture->drawData);

    if (texture->maskTexture)
    {
        D3DDevice_Resolve(device, 0x100, &texture->rect, texture->texture, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
        D3DDevice_SetViewport(device, &viewport);
        SetLow2948(device, 0);
        D3DDevice_SetStateBit31(device, 0);
        device->alphaTest &= ~8u;
        device->dirtyStates |= 0x40200;
        Set2E6C(device, 1);
        SetBit2934(device, 0);
        device->vertexDeclaration = g_position2TextureX2Decl;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetVertexShader(device, g_textureX2VertexShader);
        D3DDevice_SetPixelShader(device, g_twoTextureBlendPixelShader);
        D3DDevice_SetTexture(device, 0, texture->texture, SamplerBit(0));
        Common_util_821EC7E8(static_cast<const TextureRecord*>(texture->maskTexture), 1);
        D3DDevice_SetVertexShaderConstantF(device, 0, &g_identityMatrix.r[0].x, 4, 1ull << 63);
        if (auto* const quad = static_cast<QuadVertex*>(D3DDevice_BeginVertices(device, 6, 4, sizeof(QuadVertex))))
        {
            quad[0] = {-1.0f, -1.0f, {{0.0f, 1.0f}, {0.0f, 1.0f}}};
            quad[1] = {-1.0f, 1.0f, {{0.0f, 0.0f}, {0.0f, 0.0f}}};
            quad[2] = {1.0f, -1.0f, {{1.0f, 1.0f}, {1.0f, 1.0f}}};
            quad[3] = {1.0f, 1.0f, {{1.0f, 0.0f}, {1.0f, 0.0f}}};
            device->commandPosition = device->verticesEnd;
        }
    }

    Restart_Begin();
    Viewport_ApplyAspect();
    Restart_Finish();
    D3DDevice_SetStateBit30(device, 0);
    D3DDevice_SetStateBits21(device, 0);
    D3DDevice_SetStateBits24(device, 0);
    Render_ResolveAndRestoreTargets(texture->texture);
    SetBit2934(device, savedBit2934);
    Set2E6C(device, saved2E6C);
    Set2E70(device, saved2E70);
}

// 0x8255EDA0
DialogSceneView_A0* XuiClass_DynamicTexture_c_FromHandle(void* handle)
{
    if (!g_dynamicTextureClass)
    {
        g_dynamicTextureClass = XuiFindClass(u"XuiClass_DynamicTexture_c");
        g_dynamicTextureBaseClass = XuiFindClass(u"XuiControl");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(handle, &instance);
    return static_cast<DialogSceneView_A0*>(instance);
}

// 0x823AEFD8
int32_t XuiClass_FaceButtonMenu_c_CreateInstance(void* object, void** instance)
{
    return CreateControl<FaceButtonMenuControl>(object, instance);
}

// 0x823B1240
FaceButtonMenuControl::FaceButtonMenuControl()
{
    const auto load = [](const char* name, void** asset, void** brush) {
        AssetId id;
        NamedAssets_Find(name, &id);
        *asset = Asset_Get(&id, 0);
        D3DTexture* texture = nullptr;
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(*asset), &texture);
        XuiTexture_CreateFromD3DTexture(texture, brush);
    };
    load("frozenbuttonoverlay", &frozenOverlay, &frozenBrush);
    load("empbuttonoverlay", &empOverlay, &empBrush);
    load("outofammobuttonoverlay", &noAmmoOverlay, &noAmmoBrush);
}

// The vtable holds UIScene's ObjectProc, which hands the message to slot 1.
int32_t FaceButtonMenuControl::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823B1180. Its visual's first three images are the buttons' textures, the next three their overlays.
int32_t FaceButtonMenuControl::HandleMessage(XuiMessage* message)
{
    if (message->id == kMessageDestroy)
        return Class82001418_ReleaseAssets(this);
    if (message->id != kMessageGetImage)
        return 0;
    auto* const data = static_cast<XuiImageData*>(message->payload);
    const auto image = static_cast<uint32_t>(data->imageIndex);
    if (image < 3)
    {
        data->brush = brushes[image];
    }
    else if (image < 6)
    {
        switch (overlays[image - 3])
        {
        case 0:
            data->brush = noAmmoBrush;
            break;
        case 1:
            data->brush = frozenBrush;
            break;
        case 2:
            data->brush = empBrush;
            break;
        default:
            data->brush = nullptr;
            break;
        }
    }
    message->isHandled = 1;
    return 0;
}

// 0x823B13A8. The destructor, whose deleting form is 0x823B1360, leaves these to message 10.
int32_t Class82001418_ReleaseAssets(FaceButtonMenuControl* control)
{
    Asset_Release(control->empOverlay);
    Asset_Release(control->noAmmoOverlay);
    Asset_Release(control->frozenOverlay);
    XuiBrush_Delete(control->empBrush);
    XuiBrush_Delete(control->noAmmoBrush);
    XuiBrush_Delete(control->frozenBrush);
    for (int i = 0; i < 3; ++i)
    {
        if (control->textures[i])
        {
            Asset_Release(control->textures[i]);
            XuiBrush_Delete(control->brushes[i]);
        }
    }
    return 0;
}

void* Slider::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void Slider::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x823AF158
int32_t XuiClass_Slider_c_CreateInstance(void* object, void** instance)
{
    return CreateControl<Slider>(object, instance);
}

// 0x823B3C58 is the deleting form: this, then operator delete's Mem_Free.
// 0x823B3CA8. The Xbox clears each image's fields before freeing it.
Slider::~Slider()
{
    for (SliderColumn& column : columns)
    {
        SliderImage* const image = column.image;
        if (!image)
            continue;
        if (image->asset)
            Asset_Release(image->asset);
        Mem_Free(image);
        column.image = nullptr;
    }
}

// The vtable holds UIScene's ObjectProc, which hands the message to slot 1.
int32_t Slider::ObjectProc(XuiMessage* message)
{
    return HandleMessage(message);
}

// 0x823B3BC8
int32_t Slider::HandleMessage(XuiMessage* message)
{
    switch (message->id)
    {
    case kMessageUpdate:
        return XuiClass_Slider_c_LoadImages(this);
    case kMessageGetImage:
    {
        auto* const data = static_cast<XuiImageData*>(message->payload);
        const SliderImage* const image = columns[data->imageIndex].image;
        data->path = image ? image->textureName : nullptr;
        message->isHandled = 1;
        return 0;
    }
    case kMessageGetText:
    {
        auto* const data = static_cast<XuiTextData*>(message->payload);
        data->text = columns[data->textIndex].text;
        message->isHandled = 1;
        return 0;
    }
    default:
        return 0;
    }
}

// 0x823B3D40. As on the Xbox, only an image that has data already is loaded.
int32_t XuiClass_Slider_c_LoadImages(Slider* slider)
{
    for (SliderColumn& column : slider->columns)
    {
        SliderImage* const image = column.image;
        if (!image)
            continue;
        if (image->asset && !image->isLoaded)
        {
            image->isLoaded = 1;
            if (image->assetId)
            {
                const AssetKey key(image->assetId);
                void* const data =
                    FileManager_Contains(&key, kAssetDatabaseAny) ? Asset_Get(&image->assetId, 0) : nullptr;
                if (data)
                {
                    image->asset = data;
                    ++image->loadCount;
                    WString_Printf(image->textureName, std::size(image->textureName), u"%s%X#", u"dbtexture://",
                                   Caff_Address(data));
                }
            }
        }
        if (image->unk54 > 0)
            image->unk54 = 0;
    }
    return 0;
}

// 0x823AEED0. The Xbox sets nothing but its object.
int32_t XuiClass_Scene_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new UIScene(0);
    if (!scene)
        return kEOutOfMemory;
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x823AEF48
int32_t XuiClass_MessageBox_CreateInstance(void* object, void** instance)
{
    return CreateControl<XuiClassMessageBox>(object, instance);
}

// 0x823B3B80
int32_t XuiClassMessageBox::OnInit(const void*)
{
    OnTransitionIn();
    return 1;
}

// 0x823B3BB0
void XuiClassMessageBox::vf5()
{
    OnTransitionOut(true);
}

// 0x823AF058
int32_t XuiClassList_c_CreateInstance(void* object, void** instance)
{
    return CreateControl<XuiClassList>(object, instance);
}

// 0x823AF360
void XuiClass_Button_c_RegisterClasses()
{
    const auto registerClass = [](const char16_t* name, const char16_t* base, int32_t (*create)(void*, void**),
                                  int32_t (*destroy)(void*), void** objectClass, void** baseClass,
                                  const XuiPropDef* properties = nullptr, uint32_t propertyCount = 0) {
        XuiClassInfo info{};
        info.name = name;
        info.baseName = base;
        info.objectProc = XuiCpp_ObjectProc;
        info.create = create;
        info.destroy = destroy;
        info.properties = properties;
        info.propertyCount = propertyCount;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        *objectClass = XuiFindClass(name);
        *baseClass = XuiFindClass(base);
    };
    uint32_t buttonPropertyCount = 0;
    const XuiPropDef* const buttonProperties = XuiClass_Button_c_GetPropDefs(&buttonPropertyCount);
    registerClass(u"XuiClass_Button_c", u"XuiButton", XuiClass_Button_c_CreateInstance,
                  XuiCppControl_DestroyInstance, &g_buttonClass, &g_buttonBaseClass, buttonProperties,
                  buttonPropertyCount);
    registerClass(u"XuiClass_DynamicTexture_c", u"XuiControl", XuiClass_DynamicTexture_c_CreateInstance,
                  XuiCppControl_DestroyInstance, &g_dynamicTextureClass, &g_dynamicTextureBaseClass);
    registerClass(u"XuiClassList_c", u"XuiList", XuiClassList_c_CreateInstance, XuiCppList_DestroyInstance,
                  &g_xuiClassListClass, &g_xuiClassListBaseClass);
    registerClass(u"XuiClass_Scene", u"XuiScene", XuiClass_Scene_CreateInstance, XuiCppScene_DestroyInstance,
                  &g_sceneClass, &g_sceneBaseClass);
    registerClass(u"XuiClass_MessageBox", u"XuiScene", XuiClass_MessageBox_CreateInstance,
                  XuiCppScene_DestroyInstance, &g_messageBoxControlClass, &g_messageBoxControlBaseClass);
    registerClass(u"XuiClass_SpeechBubble", u"XuiHtmlControl", XuiClass_SpeechBubble_CreateInstance,
                  XuiCppControl_DestroyInstance, &g_speechBubbleClass, &g_speechBubbleBaseClass);
    XuiClass_StatusDial_c_RegisterClass();
    g_statusDialClass = XuiFindClass(u"XuiClass_StatusDial_c");
    g_statusDialBaseClass = XuiFindClass(u"XuiControl");
    registerClass(u"XuiClass_FaceButtonMenu_c", u"XuiControl", XuiClass_FaceButtonMenu_c_CreateInstance,
                  XuiCppControl_DestroyInstance, &g_faceButtonControlClass, &g_faceButtonControlBaseClass);
    registerClass(u"XuiClass_Slider_c", u"XuiControl", XuiClass_Slider_c_CreateInstance,
                  XuiCppControl_DestroyInstance, &g_sliderClass, &g_sliderBaseClass);
}
