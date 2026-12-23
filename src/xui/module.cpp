#include <iterator>

#include "platform/platform.h"
#include "xui/controls.h"
#include "xui/core.h"
#include "xui/object.h"

// Starting and ending XUI, and the module the game's app is derived from.

uint32_t g_xuiInitFlags = 0;

namespace
{
bool g_initialised = false; // dword_82DA9074

struct CoreClass
{
    const char16_t* name;
    void** objectClass;
    int32_t (*registerClass)();
};
// The ones registered before the controls, each after the class it's derived from.
const CoreClass kCoreClasses[] = {
    {u"XuiElement", &g_xuiElementClass, XuiElement_Register},
    {u"XuiCanvas", &g_xuiCanvasClass, XuiCanvas_Register},
    {u"XuiFigure", &g_xuiFigureClass, XuiFigure_Register},
    {u"XuiText", &g_xuiTextClass, XuiText_Register},
    {u"XuiVisual", &g_xuiVisualClass, XuiVisual_Register},
    {u"XuiGroup", &g_xuiGroupClass, XuiGroup_Register},
    {u"XuiSound", &g_xuiSoundClass, XuiSound_Register},
    {u"XuiTransition", &g_xuiTransitionClass, XuiTransition_Register},
};

int32_t RegisterClasses()
{
    for (const CoreClass& core : kCoreClasses)
    {
        const int32_t result = core.registerClass();
        if (result < 0)
            return result;
    }
    // XuiScene is derived from XuiControl, and the last controls from XuiScene.
    for (const auto registerClasses :
         {XuiEffects_Register, XuiControls_Register, XuiScene_Register, XuiSceneControls_Register})
    {
        const int32_t result = registerClasses();
        if (result < 0)
            return result;
    }
    return kXuiOk;
}
} // namespace

// 0x82A22FD8. 1 when it's initialised already.
int32_t XuiInit(const XuiInitParams* params)
{
    if (params && params->size > 12)
        return kXuiErrorUnexpected;
    if (g_initialised)
        return 1;
    if (params)
        g_xuiInitFlags = params->flags;
    g_initialised = true;
    const int32_t result = RegisterClasses();
    if (result < 0)
    {
        XuiUninit();
        return result;
    }
    XuiFocus_Init();
    return kXuiOk;
}

// 0x82A22218
int32_t XuiUninit()
{
    if (!g_initialised)
        return 1;
    XuiObject_DestroyAll();
    XuiEffects_Unregister();
    XuiSceneControls_Unregister();
    XuiClass_Unregister(u"XuiScene", &g_xuiSceneClass);
    XuiControls_Unregister();
    for (size_t i = std::size(kCoreClasses); i-- > 0;)
        XuiClass_Unregister(kCoreClasses[i].name, kCoreClasses[i].objectClass);
    XuiClasses_Clear();
    XuiVisuals_Uninit();
    XuiTimers_Clear();
    XuiResource_Uninit();
    XuiTypefaces_Uninit();
    XuiFocus_Uninit();
    g_initialised = false;
    return kXuiOk;
}

// 0x82A271E8. Bits: 1 the drawing's and 4 the fonts.
int32_t XuiFreeResources(void* resources, uint32_t resourceBits)
{
    if (!resourceBits)
        return kXuiOk;
    if (resources)
    {
        XuiMessage message{};
        uint32_t bits = 0;
        XuiObject_XuiMessage_82A661E0(&message, kXmDiscardResources);
        XuiObject_XuiMessageSetData(&message, &bits, sizeof(bits));
        bits = resourceBits;
        XuiBroadcastMessage(resources, &message);
    }
    if ((resourceBits & 1) != 0)
        XuiFreeResources_helper_82A532E0(0);
    if ((resourceBits & 4) != 0)
        XuiText_ReleaseFontCache();
    return kXuiOk;
}

CXuiModule::CXuiModule()
    : unk04{}, canvas(nullptr), deviceContext(nullptr), isInitialised(0), ownsDeviceContext(0), unk18(0), unk1C{},
      counterFrequency(platform::QueryFrequency()), lastFrameCounter(platform::QueryCounter())
{
}

// 0x823B6A78
CXuiModule::~CXuiModule() = default;

// 0x823B6BA8
int32_t CXuiModule::Uninit()
{
    if (canvas)
    {
        XuiDestroyObject(canvas);
        canvas = nullptr;
    }
    int32_t result = UnregisterXuiClasses();
    if (ownsDeviceContext)
    {
        if (deviceContext)
        {
            XuiRenderDestroyDC(deviceContext);
            deviceContext = nullptr;
        }
        if (isInitialised)
            XuiUninit();
        result = XuiRenderUninitShared();
    }
    isInitialised = 0;
    return result;
}

// 0x823B6CD0
int32_t CXuiModule::RunFrame(float milliseconds)
{
    ProcessInput();
    XuiTimelines_Advance(milliseconds);
    return kXuiOk;
}

// 0x823B6C40
int32_t CXuiModule::RunFrame_823B6C40()
{
    const int64_t now = platform::QueryCounter();
    const double seconds = static_cast<double>(now - lastFrameCounter) / static_cast<double>(counterFrequency);
    lastFrameCounter = now;
    return RunFrame(static_cast<float>(seconds * 1000.0));
}

// 0x823B6D10
int32_t CXuiModule::ProcessInput()
{
    platform::Keystroke keystroke{};
    if (platform::GetKeystroke(platform::kAnyUser, platform::kAnyUser, &keystroke) == 0)
        Common_util_82A26C68(&keystroke);
    return kXuiOk;
}

// 0x823B6DB8
int32_t CXuiModule::Render()
{
    const int32_t result = Game_util_821CB380(deviceContext, 0xFF000000);
    if (result < 0)
        return result;
    XuiMessage message{};
    XuiRenderData data{};
    XuiMsgInit_XM_0(&message, &data, deviceContext, 0xFFFFFFFF, 1);
    XuiSendMessage(canvas, &message);
    CXuiModule_util(deviceContext);
    CXuiModule_Render_helper_82A52E38(deviceContext);
    return kXuiOk;
}

// 0x823B6D50. Draws the elements that draw into textures of their own.
int32_t CXuiModule::RenderWithoutPresent()
{
    const int32_t result = CXuiModule_RenderWithoutPresent_helper_82A52DA8(deviceContext, 0xFF000000);
    if (result < 0)
        return result;
    XuiMessage message{};
    XuiRenderData data{};
    XuiMsgInit_XM_0(&message, &data, deviceContext, 0xFFFFFFFF, 1);
    message.id = kXmPreRender;
    XuiSendMessage(canvas, &message);
    CXuiModule_util(deviceContext);
    return kXuiOk;
}

// 0x823B6E30
int32_t CXuiModule::CreateMainCanvas()
{
    if (!isInitialised || canvas)
        return kXuiErrorUnexpected;
    uint32_t width = 0;
    uint32_t height = 0;
    int32_t result = XuiRenderGetBackBufferSize(deviceContext, &width, &height);
    if (result >= 0)
        result = XuiCreateObject(u"XuiCanvas", &canvas);
    if (result < 0)
        return result;
    result = XuiElementSetBounds(canvas, static_cast<float>(width), static_cast<float>(height));
    return result < 0 ? result : kXuiOk;
}
