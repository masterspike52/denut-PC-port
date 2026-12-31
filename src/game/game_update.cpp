#include "game/game_update.h"

#include <atomic>
#include <cstring>

#include "core/frame_timer.h"
#include "core/game_callbacks.h"
#include "core/io/file_streamer.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "game/achievements.h"
#include "game/camera.h"
#include "game/engine.h"
#include "game/game_mode.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/screen_effects.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/transitions.h"
#include "game/worlds.h"
#include "scripting/scripts.h"

std::set<BundleRequest*> g_pendingBundleSet;

// 0x8228A720
void BundleRequest_OnLoaded(IoResult* result, void* data)
{
    auto* const request = static_cast<BundleRequest*>(data);
    std::atomic_thread_fence(std::memory_order_acquire);
    int32_t state;
    if (result->status)
    {
        std::atomic_thread_fence(std::memory_order_release);
        state = 3;
    }
    else
    {
        request->assetSize = Asset_GetSize(request->asset);
        std::atomic_thread_fence(std::memory_order_release);
        state = 2;
    }
    request->state = state;
}

// 0x8228A780
bool BundleRequest_IsDone(BundleRequest* request)
{
    switch (request->state)
    {
    case 0:
        break;
    case 1:
        g_pendingBundleSet.insert(request);
        return false;
    case 2:
        if (!request->isReleasing)
        {
            std::atomic_thread_fence(std::memory_order_release);
            request->isReleasing = 1;
        }
        Asset_Release(request->asset);
        request->asset = nullptr;
        request->assetSize = 0;
        request->state = 0;
        break;
    case 3:
        request->state = 0;
        break;
    default:
        std::atomic_thread_fence(std::memory_order_release);
        break;
    }
    Mem_Free(request);
    return true;
}

namespace
{
constexpr uint32_t kSkipPresenceFlush = 997; // a record whose 0x1B0 word holds this isn't flushed

// State 0 starts a load once one is requested; 1 unloads, 2 loads and 3 finishes.
void UpdateLevelLoad()
{
    switch (g_levelLoadState)
    {
    case 0:
        if (g_pendingLoads || g_pendingUnloads)
            g_levelLoadState = g_loadSkipsFirstState ? 2 : 1;
        break;
    case 1:
        LevelLoad_Unload();
        break;
    case 2:
        LevelLoad_Load();
        break;
    case 3:
        LevelLoad_Finish();
        return;
    default:
        return;
    }
    LevelLoad_Advance();
}

// Walks the slots from the last, updating the active world and any that update in the background.
void UpdateWorlds()
{
    WorldSlot* active = g_currentWorldSlot;
    g_activeWorldSlot = active;
    for (int i = kWorldSlotCount - 1; i >= 0; --i)
    {
        WorldSlot* slot = &g_worldSlots[i];
        if (!slot->world)
            continue;
        g_currentWorldSlot = slot;
        if (active == slot || slot->runsInBackground)
        {
            World_Update(slot->world);
            active = g_activeWorldSlot;
        }
    }
    g_currentWorldSlot = active;
    if (g_worldsSteppedHook)
        g_worldsSteppedHook(active->world);
}

void UpdateMode()
{
    switch (g_gameMode)
    {
    case 1:
        if (Game_ShouldEnterPadLost())
            Game_SetMode(2);
        break;
    case 2:
        if (Game_ShouldLeavePadLost())
            Game_SetMode(1);
        else
            Hooks_Call(42, 0);
        break;
    case 3:
        if (g_connectedPads)
            Game_SetMode(1);
        break;
    case 4:
        if (Game_ShouldLeavePadLost())
            Game_SetMode(1);
        else if (!g_hasPadLeft)
            Game_SetMode(2);
        Hooks_Call(42, 0);
        break;
    }
}
} // namespace

// 0x82283BB0
void Game_Update()
{
    Session_Update();
    Storage_Update();
    MultiplayerPrompts_Update();

    for (auto it = g_pendingBundleSet.begin(); it != g_pendingBundleSet.end();)
    {
        if (BundleRequest_IsDone(*it))
            it = g_pendingBundleSet.erase(it);
        else
            ++it;
    }

    UpdateLevelLoad();
    Transitions_Update(LoadingScreen_RunsAhead() ? 0.0f : g_frameTime);
    Achievements_FinishWrites();

    for (uint8_t i = 0; i < kPadCount; ++i)
    {
        const PresenceRecord& record = g_presenceRecords[i];
        if (record.isWriting && record.overlapped.state != kSkipPresenceFlush)
            Presence_Flush(i);
    }

    UpdateWorlds();
    Hooks_Call(9, 0);
    ScreenEffects_Update();
    CameraEffects_Update();
    UpdateMode();
    Hooks_Call(47, 0);
    SystemUI_Update();
    scripting::Update();
}
