#include "game/saving_icon.h"

#include "core/frame_timer.h"
#include "game/app.h"
#include "game/ingame_scenes.h"
#include "game/loading_screen.h"
#include "libraries/xui.h"

uint8_t g_savingIconOpen;       // 0x82E1823B
int32_t g_savingIconHolds;      // 0x82E18244
float g_savingIconOpenTime;     // 0x82E18248
int32_t g_savingIconScene = -1; // 0x82D8BECC
char16_t g_saveGameInProgressText[128];
void* g_textDisplayClass;     // 0x82E10868
void* g_textDisplayBaseClass; // 0x82E10864

namespace
{
constexpr float kMinShowTime = 3.0f;
}

// 0x8255BAD0
void UsesStr_TextDisplay_c()
{
    void* scene = App_FindScene(g_app, static_cast<uint32_t>(g_savingIconScene));
    if (!scene)
        return;
    if (!g_textDisplayClass)
    {
        g_textDisplayClass = XuiFindClass(u"TextDisplay_c");
        g_textDisplayBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(scene, &instance);
    if (instance)
        Common_util_82A25780(static_cast<TextDisplay*>(instance)->text, g_saveGameInProgressText);
}

// 0x8228EC10
void SavingIcon_Update()
{
    if (g_savingIconOpen && !g_savingIconHolds && Time_SinceStartup() - g_savingIconOpenTime > kMinShowTime)
    {
        App_CloseScene(g_app, reinterpret_cast<const uint32_t*>(&g_savingIconScene), 1);
        g_savingIconScene = -1;
        g_savingIconOpen = 0;
    }
}
