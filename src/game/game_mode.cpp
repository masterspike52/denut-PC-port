#include "game/game_mode.h"

#include "core/game_callbacks.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

int32_t g_gameMode;              // 0x82DE89D8
int32_t g_isPadLost;             // 0x82DE89DC
int32_t g_hasPadLeft;            // 0x82DE89E0
int32_t g_gameplayPauseCount;    // 0x82DE89E8
uint32_t g_activeModeBits;       // 0x82E185F8
int32_t g_lastLoadingPumpTime;   // 0x82E180E0
int32_t g_isLoadingPumping;      // 0x82E180E4
int32_t g_pauseBlockCount;       // 0x82E18128
int32_t g_gameplayState;
int32_t g_pauseRequests;
int32_t g_levelLoadState;
int32_t g_pendingUnloads;      // 0x82E18144
int32_t g_pendingLoads;        // 0x82E18148
int32_t g_loadSkipsFirstState; // 0x82E1814C
int32_t g_isGameplayPaused;
int32_t g_canPauseGameplay;               // 0x82E185B8
RumbleMotors g_rumbleMotors[kRumblePads]; // 0x82E0B180
Array* g_rumbleEffects;                   // 0x82E0B170

// 0x822853A0
void Gameplay_Pause()
{
    if (++g_pauseRequests != 1 || g_gameplayState == 2)
        return;
    g_gameplayState = 2;
    g_isGameplayPaused = 1;
    ++g_gameplayPauseCount;
    Hooks_Call(44, 0);
}

// 0x82285408
void Gameplay_Resume()
{
    if (g_pauseRequests-- != 1 || g_gameplayState == 1)
        return;
    if (g_gameplayState == 2)
    {
        g_isGameplayPaused = 0;
        --g_gameplayPauseCount;
        Hooks_Call(45, 0);
    }
    g_gameplayState = 1;
}

namespace
{
GameWorld* ActiveWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}
} // namespace

// 0x82285130. True in mode 1 once a pad of the world is disconnected; g_hasPadLeft is cleared when two are.
bool Game_ShouldEnterPadLost()
{
    MultiPlayerMenu_c* const overlay = UIManager_Get()->menu;
    if (overlay && XuiElementIsShown(overlay->object))
        return false;
    if (g_gameMode != 1 || g_gameplayPauseCount || !ActiveWorld())
        return false;
    WorldPad* first;
    WorldPad* second;
    World_AreAllPadsConnected(ActiveWorld(), &first, &second);
    if (!first && !second)
        return false;
    g_hasPadLeft = first && second ? 0 : 1;
    return true;
}

// 0x82285218. True once no pad of the world is disconnected, or without a world, while the game isn't paused.
bool Game_ShouldLeavePadLost()
{
    if (!ActiveWorld())
        return g_gameplayState != 2;
    WorldPad* first;
    WorldPad* second;
    World_AreAllPadsConnected(ActiveWorld(), &first, &second);
    const bool leave = !first && !second;
    g_hasPadLeft = first && second ? 0 : 1;
    return leave;
}

// 0x822852D8
void Game_SetMode(int32_t mode)
{
    if (mode == g_gameMode)
        return;

    if (g_gameMode == 2)
    {
        g_isPadLost = 0;
        g_activeModeBits &= ~4u;
        Hooks_Call(41, 0);
        if (g_gameplayState == 2)
            Gameplay_Resume();
    }

    g_gameMode = mode;
    if (mode == 2)
    {
        g_isPadLost = 1;
        g_activeModeBits |= 4u;
        if (!g_isLoadingPumping && g_gameCallbacks[44] && !g_pauseBlockCount)
        {
            Hooks_Call(40, 0);
            Gameplay_Pause();
        }
    }
}
