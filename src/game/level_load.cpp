#include "game/level_load.h"

#include <cstring>
#include <new>

#include "core/game_callbacks.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/texture_pools.h"
#include "game/app.h"
#include "game/asset_bundle.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/game_mode.h"
#include "game/garage_block_sets.h"
#include "game/havok_block_pool.h"
#include "game/havok_setup.h"
#include "game/loading_screen.h"
#include "game/model_textures.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"

int32_t g_loadedWorldState;                     // 0x82E18138
int32_t g_awaitsUnloadTransition;               // 0x82E1813C
void (*g_worldsAdvancedHook)(GameWorld* world); // 0x82E18210
AssetId g_requestedLevel;
int32_t g_loadTransitionKind; // 0x82E18150
intptr_t g_levelLoadRequest;
int32_t dword_82E181D8;
int32_t g_requestIsUnloading;      // 0x82E181DC
int32_t g_requestRunsInBackground; // 0x82E181E0
int32_t dword_82E181E4;
int32_t g_requestActivates;  // 0x82E181EC
int32_t g_requestWorldState; // 0x82E181F0
WorldSlot* g_nextActiveSlot; // 0x82E181FC
int32_t dword_82E19A18;
void (*g_levelRequestedHook)(); // 0x82E19A24
int32_t g_returnsToFrontend;    // 0x82E0B5A0
LeftLevelState g_unknownWorldState;
void (*g_worldCreatedHook)(GameWorld* world);   // 0x82E18200
void (*g_worldDestroyedHook)(GameWorld* world); // 0x82E18204
void (*g_lastWorldGoneHook)(GameWorld* world);  // 0x82E18208
void (*g_worldActivatedHook)(GameWorld* world); // 0x82E18224
void (*g_worldLeavingHook)(GameWorld* world);   // 0x82E18228

namespace
{
GameWorld* ActiveWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

int32_t WorldCount()
{
    int32_t count = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++count;
    }
    return count;
}

// Tells the world that was active which one is now.
void PostStackActive(GameWorld* previous)
{
    WorldMessageStackActive message{};
    WorldMessage_Init(&message, kObjMsgSceneStackActive);
    message.active = ActiveWorld();
    message.world = previous;
    WorldMessages_Post(previous, &message);
}

// Leaves the active world for the one about to be activated.
void LeaveActiveWorld()
{
    if (GameWorld* const world = ActiveWorld())
    {
        if (g_worldLeavingHook)
            g_worldLeavingHook(world);
        World_OnLeaving(world, &g_requestedLevel);
    }
}
} // namespace

// 0x82289F18
void LevelLoad_Load()
{
    if (WorldSlot* const next = g_nextActiveSlot)
    {
        GameWorld* const previous = ActiveWorld();
        LeaveActiveWorld();
        g_currentWorldSlot = next;
        g_nextActiveSlot = nullptr;
        Level_Activate();
        if (previous)
            PostStackActive(previous);
    }
    for (int i = kWorldSlotCount - 1; i >= 0; --i)
    {
        WorldSlot* const slot = &g_worldSlots[i];
        if (!slot->isUnloading)
            continue;
        GameWorld* const world = slot->world;
        const bool wasActive = ActiveWorld() == world;
        Level_Destroy(slot);
        if (wasActive)
        {
            // The Xbox matches the old world against each slot's requestKey, not its world.
            g_currentWorldSlot = nullptr;
            for (int j = kWorldSlotCount - 1; j >= 0; --j)
            {
                WorldSlot* const other = &g_worldSlots[j];
                if (other->world && other->requestKey != reinterpret_cast<uintptr_t>(world))
                {
                    g_currentWorldSlot = other;
                    break;
                }
            }
            Level_Activate();
        }
        Level_FinishLoad(1, false);
    }
    if (g_requestedLevel || !ActiveWorld())
    {
        if (ActiveWorld())
        {
            Jobs_WaitForAcks();
            World_PrepareForLoad();
        }
        Level_StartRequested();
    }
}

// 0x82289908
void Level_Activate()
{
    GameWorld* const world = ActiveWorld();
    if (!world)
        return;
    if (g_uiWorld != world)
    {
        g_uiWorld = world;
        if (g_app)
            g_app->activeWorld = world;
    }
    World_OnActivated(world);
    if (g_worldActivatedHook)
        g_worldActivatedHook(world);
}

// 0x822899A0. Takes the first slot without a world for the request Level_Request recorded.
void Level_StartRequested()
{
    WorldSlot* slot = nullptr;
    for (WorldSlot& candidate : g_worldSlots)
    {
        if (!candidate.world)
        {
            slot = &candidate;
            break;
        }
    }
    if (!slot)
        return;
    // The Xbox copies the 32-byte request block at 0x82E181D4 and clears it; 0x82E181E8 is never set.
    slot->requestKey = static_cast<uintptr_t>(g_levelLoadRequest);
    slot->world = nullptr;
    slot->isUnloading = static_cast<uint32_t>(g_requestIsUnloading);
    slot->runsInBackground = g_requestRunsInBackground;
    slot->sceneId = static_cast<uint32_t>(dword_82E181E4);
    slot->havokPool = nullptr;
    slot->activatesOnLoad = g_requestActivates;
    slot->stateAfterLoad = g_requestWorldState;
    g_levelLoadRequest = 0;
    dword_82E181D8 = 0;
    g_requestIsUnloading = 0;
    g_requestRunsInBackground = 0;
    dword_82E181E4 = 0;
    g_requestActivates = 0;
    g_requestWorldState = 0;

    GameWorld* previous = nullptr;
    if (slot->activatesOnLoad)
    {
        previous = ActiveWorld();
        LeaveActiveWorld();
        g_currentWorldSlot = slot;
    }
    Level_Create(&g_requestedLevel, slot);
    if (slot->activatesOnLoad)
    {
        Level_Activate();
        if (previous)
            PostStackActive(previous);
    }
}

// 0x82289AD8. The first world also gets the Havok block pool.
void Level_Create(AssetId* id, WorldSlot* slot)
{
    if (g_displayModePending)
    {
        Display_ApplyPendingMode();
        Display_CreateRenderTargets(&g_displaySettings);
        if (g_app)
            GameApp_Start(g_app);
        Display_ComputeSafeAreas(&g_displaySettings);
        g_displayModePending = 0;
        CameraSystem_Init();
    }
    if (!WorldCount())
    {
        void* const memory = Mem_Alloc(sizeof(HavokBlockPool));
        HavokBlockPool* const pool = memory ? new (memory) HavokBlockPool() : nullptr;
        slot->havokPool = pool;
        g_havokBlockPool = pool;
    }
    slot->world = World_Create(id, slot->stateAfterLoad);
    if (g_app)
        AudioListener_SetWorld(g_app->layoutStack, slot->world);
    if (g_worldCreatedHook)
        g_worldCreatedHook(slot->world);
    World_PushState(slot->world, 2);
    *id = 0;
}

// 0x82289C30
void Level_Destroy(WorldSlot* slot)
{
    GameWorld* const world = slot->world;
    const AssetId level = world->assetId;
    if (g_uiWorld)
    {
        g_uiWorld = nullptr;
        if (g_app)
            g_app->activeWorld = nullptr;
    }
    Level_Destroy_helper_82391510(world);
    if (g_app)
        Level_Destroy_helper_823B8250(g_app->layoutStack, world);
    Level_Destroy_helper_823903A8(world);
    if (ActiveWorld() == world)
        g_currentWorldSlot = nullptr;
    SceneTable_ForEach(g_app->sceneTable, UIScene_CloseIfId, world);
    if (g_worldDestroyedHook)
        g_worldDestroyedHook(world);
    slot->world = nullptr;

    if (WorldCount())
    {
        if (Movie_SameAsset(&g_garageLevelId, &level))
            XuiPackage_Unload(6);
    }
    else
    {
        for (int i = 0; i < kXuiPackageCount; ++i)
        {
            if (g_xuiPackages[i].loadedData && !g_xuiPackages[i].staysLoaded)
                XuiPackage_Unload(i);
        }
    }
    BundleSlots_UnloadUnused();
    FileStreamer_WaitForPending(0);
    if (g_currentWorldSlot == slot)
        g_currentWorldSlot = nullptr;

    if (WorldCount())
    {
        Render_ResetDeviceState();
        World_PrepareForLoad();
        World_util_82211308();
        FileManager_WaitUntilIdle();
    }
    else
    {
        Havok_Quit();
        if (slot->havokPool)
        {
            delete slot->havokPool;
            slot->havokPool = nullptr;
            g_havokBlockPool = nullptr;
        }
        if (g_lastWorldGoneHook)
            g_lastWorldGoneHook(slot->world); // cleared above, so null
        while (g_slaveParty->state)
            MultiplayerPrompts_Update();
        Render_ResetDeviceState();
        World_PrepareForLoad();
        World_util_82211308();
        TexturePools_Create(0x100000, 1);
        FileManager_WaitUntilIdle();
        Havok_Init();
    }
    std::memset(slot, 0, sizeof(*slot));
}

// 0x8228A0F8. Steps the active world and any that run in the background, from the last slot.
void LevelLoad_Advance()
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
            World_StepState(slot->world);
            active = g_activeWorldSlot;
        }
    }
    g_currentWorldSlot = active;
    if (g_worldsAdvancedHook)
        g_worldsAdvancedHook(active->world);
}

// 0x8228A1A0. Queues state 1 on each updating world; a world already in state 1 needs 1 to 3 queued states.
void Common_util_8228A1A0()
{
    for (WorldSlot& slot : g_worldSlots)
    {
        GameWorld* const world = slot.world;
        if (!world || (g_activeWorldSlot != &slot && !slot.runsInBackground))
            continue;
        const int32_t depth = world->queuedStateCount;
        const bool lastIsOne = depth > 0 && depth < 4 && world->queuedStates[depth - 1] == 1;
        if (world->state == 1)
        {
            if (depth > 0 && depth < 4 && !lastIsOne)
                World_PushState(world, 1);
        }
        else if (!lastIsOne)
        {
            World_PushState(world, 1);
        }
    }
}

// 0x8228A368. Starts the transition and queues state 0 on the active world, then waits for it to cover the screen.
void LevelLoad_Unload()
{
    if (g_awaitsUnloadTransition)
    {
        if (Game_IsLoading())
        {
            g_levelLoadState = 2;
            g_awaitsUnloadTransition = 0;
        }
        return;
    }
    Transitions_Begin(g_loadTransitionKind != 0, g_pendingLoads > 0);
    g_loadTransitionKind = 0;
    g_awaitsUnloadTransition = 1;
    if (GameWorld* const world = ActiveWorld())
        World_PushState(world, 0);
}

// 0x8228A470. The Xbox reads the active world without a null check.
void LevelLoad_Finish()
{
    if (g_transitionHolds-- == 1)
        Transitions_RestoreAfterHold();
    World_PushState(ActiveWorld(), g_loadedWorldState);
    GameWorld* const world = ActiveWorld();
    LevelScript_OnLoaded(world ? &world->level->script : nullptr);
    g_levelLoadState = 0;
}

// 0x82289590. Counts one load or unload down; the last of both sets the next state.
void Level_FinishLoad(int32_t state, bool wasLoad)
{
    int32_t loads = g_pendingLoads;
    int32_t unloads = g_pendingUnloads;
    if (wasLoad)
        loads = --g_pendingLoads;
    else
        unloads = --g_pendingUnloads;
    if (loads || unloads)
        return;
    if (g_loadSkipsFirstState)
    {
        World_PushState(ActiveWorld(), state);
        g_levelLoadState = 0;
    }
    else
    {
        g_levelLoadState = 3;
    }
    g_loadedWorldState = state;
}

// 0x82289640. Marks each slot holding the level as unloading, from the last slot, and runs hook 13 on its world.
bool Level_Unload(uintptr_t level, int32_t transitionKind)
{
    bool unloaded = false;
    for (int i = kWorldSlotCount - 1; i >= 0; --i)
    {
        WorldSlot* const slot = &g_worldSlots[i];
        if (slot->world)
            Hooks_Call(11, static_cast<intptr_t>(level));
        const bool match = level == reinterpret_cast<uintptr_t>(slot->world) || level == slot->requestKey;
        if (!match || slot->isUnloading)
            continue;
        slot->isUnloading = 1;
        WorldSlot* const saved = g_currentWorldSlot;
        unloaded = true;
        g_currentWorldSlot = slot;
        Hooks_Call(13, reinterpret_cast<intptr_t>(slot->world));
        g_currentWorldSlot = saved;
        if (g_nextActiveSlot == slot)
            g_nextActiveSlot = nullptr;
    }
    if (unloaded)
    {
        g_loadTransitionKind = transitionKind;
        g_loadSkipsFirstState = 0;
        ++g_pendingUnloads;
    }
    return unloaded;
}

// 0x82289720. Records the level to load; a level still waiting is counted as loaded first.
bool Level_Request(intptr_t request, const AssetId* id, int32_t unk, int32_t activates, int32_t runsInBackground, int32_t transitionKind)
{
    if (request)
        Hooks_Call(11, request);
    if (*id)
    {
        g_loadTransitionKind = transitionKind;
        g_loadSkipsFirstState = 0;
        ++g_pendingLoads;
    }
    if (g_requestedLevel)
    {
        Level_FinishLoad(1, true);
        g_requestedLevel = 0;
    }
    g_requestedLevel = *id;
    dword_82E19A18 = 0;
    if (g_levelRequestedHook)
        g_levelRequestedHook();
    Hooks_Call(12, 0);
    g_levelLoadRequest = request;
    dword_82E181D8 = 0;
    g_requestIsUnloading = 0;
    g_requestRunsInBackground = runsInBackground;
    dword_82E181E4 = unk;
    g_requestWorldState = 1;
    g_requestActivates = activates;
    return true;
}

// 0x82548080
bool Class82158240_util_82548080(const GameWorld* world)
{
    if (!g_timeOfDaySettingsId)
        return false;
    void* const settings = Asset_Get(&g_timeOfDaySettingsId, 0);
    AssetId id = *Class82158240_util_helper(settings);
    Asset_Release(settings);
    Common_util_82548110(&id, world, 0, nullptr);
    return true;
}

// 0x82548110. Loads the scene, first recording the world's level and values in g_unknownWorldState.
bool Common_util_82548110(const AssetId* id, const GameWorld* world, int32_t getsGolfCart, const Matrix44* transform)
{
    if (world)
    {
        if (world->levelNumber == 1)
        {
            if (transform)
                g_unknownWorldState.playerTransform = *transform;
            g_unknownWorldState.hasPlayerTransform = transform != nullptr;
        }
        g_unknownWorldState.builtBlueprint = 0;
        g_unknownWorldState.hasBuiltVehicle = 0;
        g_unknownWorldState.getsGolfCart = getsGolfCart;
        g_unknownWorldState.levelKind = world->levelNumber;
        g_unknownWorldState.level = world->assetId;
    }
    return Level_LoadScene(id, 0);
}

// 0x82289810. Saves the first player's game when it may, unloads every loaded world, then requests the level.
bool Level_LoadScene(const AssetId* id, int32_t runsInBackground)
{
    if (g_session.hasFirstPlayer)
    {
        Profile* const player = g_session.players[0];
        if (player->hasUnsavedProgress && g_savesInFlight.load() <= 0 && player->canSave && !player->isGuest && !player->isSignedOut)
            Player_SaveGame(player);
    }
    for (int i = kWorldSlotCount - 1; i >= 0; --i)
    {
        const WorldSlot& slot = g_worldSlots[i];
        if (slot.world && !slot.isUnloading)
            Level_Unload(reinterpret_cast<uintptr_t>(slot.world), 0);
    }
    return Level_Request(0, id, 0, 1, runsInBackground, 0);
}

// 0x8259BF08
void Level_LoadScene_g_unknownWorldState(void*)
{
    if (g_unknownWorldState.level)
        Level_LoadScene(&g_unknownWorldState.level, 0);
}

// 0x82514178
void Game_LoadFirstScene()
{
    AssetId id;
    NamedAssets_Find("first_scene", &id);
    Level_LoadScene(&id, 0);
}
