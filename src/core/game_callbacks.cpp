#include "core/game_callbacks.h"

GameCallback g_gameCallbacks[kGameCallbackCount];

// 0x821DE9A8
bool Hooks_Call(int index, intptr_t arg)
{
    GameCallback callback = g_gameCallbacks[index];
    if (!callback)
        return false;
    callback(arg);
    return true;
}
