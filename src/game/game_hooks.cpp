#include "game/game_hooks.h"

#include <cmath>
#include <cstring>

#include "core/array.h"
#include "core/game_callbacks.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/app.h"
#include "game/content_albums.h"
#include "game/content_service.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/hud_draw.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/multiplayer.h"
#include "game/level_script.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/replay_events.h"
#include "game/replay_recorder.h"
#include "game/replay_saving.h"
#include "game/saving_icon.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/havok.h"

WorldRenderHook g_hudRenderHook; // 0x82E0B16C
ScriptNodeHook g_nodeRemovedHook; // 0x82E0B584
WorldRenderHook g_scenePassHook; // 0x82E0B588
WorldRenderHook g_laterScenePassHook; // 0x82E0B58C
Object* (*g_spawnPlayerHook)(GameWorld* world, const Vec4* position, const float* angles); // 0x82E19A1C
bool (*g_playerActorHook)(AssetId* actor); // 0x82E19A20
WorldHooks g_worldHooks; // 0x82E0B38C
int32_t g_quitMessageBoxId = -1; // 0x82D8CCEC
void (*dword_82E0B594)(intptr_t); // only WorldLevel_OnWorldLoading sets it, to the empty callback
int32_t g_countScale = 1;
int32_t g_countScalePowerOverride = -1; // 0x82D8B080
float g_minCountScale = 0.5f;           // 0x82D8B084
float g_maxCountScale = 1.5f;           // 0x82D8B088
float g_countScaleStep;                 // 0x82D8B08C

namespace
{
constexpr int32_t kSaveTextSize = 128;

// 0x824E3AD0
void NoCallback(intptr_t)
{
}

// 0x824E3AD0
void NoNodeHook(void*, uint32_t, uint32_t)
{
}

uint8_t s_raisedUiPause;   // 0x82E19C29, set by Game_OnGameplayPaused once it has raised g_uiPauseHolds
uint8_t s_heldPlayTimer;   // 0x82E19C2A, set by Game_OnGameplayPaused once it has held Multiplayer_GetPlayTimer's timer
uint8_t s_openedPauseMenu; // 0x82E19C2B, set once Game_PauseReplayOrOpenMenu has opened the pause menu
uint8_t s_pausedGameplay;  // 0x82E19C2C, set once Game_OnLoadingFinished or Game_LeaveForFrontend has paused the game
uint8_t s_askedToQuit;     // 0x82E19C2D, set once Game_LeaveToJoinSession has asked; cleared in the multiplayer frontend
uint8_t s_quitConfirmed;   // 0x82E19C2E, set once quitting is confirmed or needs no asking
uint8_t s_leftForFrontend; // 0x82E19C2F, set once Game_LeaveToJoinSession has left for a frontend

// 0x824F3090. The quit box's confirm: Game_LeaveToJoinSession leaves on its next call.
bool QuitBox_OnConfirm(void*, Profile*)
{
    s_quitConfirmed = 1;
    g_quitMessageBoxId = -1;
    return true;
}

// 0x824F30B0. The quit box's cancel.
bool QuitBox_OnCancel(void*, Profile*)
{
    if (g_isNetworkReady && g_partyParty->isJoinPending)
        MultiplayerSession_ResetJoinRequest(g_partyParty);
    s_askedToQuit = 0;
    s_quitConfirmed = 0;
    s_leftForFrontend = 0;
    g_quitMessageBoxId = -1;
    return true;
}

GameWorld* ActiveWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

bool IsHeldByLevel(const GameWorld* world)
{
    return world->level && world->level->photoMode.state;
}

// Drops the world's count in g_pauseBlockCount, then pauses the game once no count is left.
void PauseForLeaving(GameWorld* world)
{
    if (world->cutscenePlayer->isCounted)
    {
        world->cutscenePlayer->isCounted = 0;
        --g_pauseBlockCount;
    }
    if (g_gameplayState != 2 && g_canPauseGameplay && !g_pauseBlockCount)
    {
        s_pausedGameplay = 1;
        Gameplay_Pause();
    }
}
} // namespace

// 0x82547D00. Leaves for the frontend: closes the focus scenes and forgets the scene to return to.
void Game_GoToFrontend()
{
    for (uint32_t i = 0; i < static_cast<uint32_t>(g_session.playerCount); ++i)
    {
        if (Profile* player = g_session.players[i])
            player->canSave = 0;
    }
    Session_OnHostLeft();
    for (int32_t& scene : g_session.focusScenes)
    {
        if (scene == -1)
            continue;
        const uint32_t id = static_cast<uint32_t>(scene);
        App_CloseScene(g_app, &id, 0);
        scene = -1;
    }
    g_returnsToFrontend = 1;
    g_leftLevel.level = 0;
    g_leftLevel.playerTransform = Matrix44{}; // unk_82E1BBD0, all zero
    g_leftLevel.levelKind = 0;
    g_leftLevel.garageBlueprint = 0;
    g_leftLevel.getsGolfCart = 0;
    g_leftLevel.builtBlueprint = 0;
    g_leftLevel.hasBuiltVehicle = 0;
    g_leftLevel.hasPlayerTransform = 0;
    Level_LoadScene(&g_frontendLevelId, 0);
}

// 0x82547E40. Clears g_leftLevel and loads the main menu scene.
void Game_GoToMainMenu()
{
    g_returnsToFrontend = 1;
    g_leftLevel.level = 0;
    g_leftLevel.playerTransform = Matrix44{}; // unk_82E1BBD0, all zero
    g_leftLevel.levelKind = 0;
    g_leftLevel.garageBlueprint = 0;
    g_leftLevel.getsGolfCart = 0;
    g_leftLevel.builtBlueprint = 0;
    g_leftLevel.hasBuiltVehicle = 0;
    g_leftLevel.hasPlayerTransform = 0;
    Level_LoadScene(&g_mainMenuSceneId, 0);
}

// 0x824F2440. Frees the level's polylines, ends its tubes and drops their capsules, and takes the 0x4730 and 0x4780
// entries out of the grid; then the level script's recording takes its handles.
void WorldLevel_OnWorldUnloading(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    WorldLevel* const block = world->level;
    InlineArray& polylines = block->poles;
    while (polylines.data != polylines.end)
    {
        auto* const polyline = reinterpret_cast<LevelPole*>(polylines.data);
        Mem_Free(polyline->points);
        InlineArray_RemoveUnordered(&polylines, polyline);
    }
    LevelTubes& tubes = block->vehicleParams;
    auto* const tubesEnd = InlineArray_End<LevelTube>(tubes.tubes);
    for (auto* tube = InlineArray_Begin<LevelTube>(tubes.tubes); tube < tubesEnd; ++tube)
    {
        if (tube->tube)
            tube->tube->isStopped = 1;
        if (tube->body)
        {
            int32_t result = 0;
            hkpWorld_RemoveEntity(&result, tubes.world->physics.havokWorld, tube->body);
            hkReferencedObject_removeReference(tube->body);
            tube->body = nullptr;
        }
    }
    tubes.tubes.count = 0;
    tubes.tubes.end = tubes.tubes.data;
    TownsfolkSpots& areas = block->townsfolkSpots;
    if (areas.isInGrid)
    {
        ObjectGrid* const grid = &areas.world->objectGrid;
        auto* const end = InlineArray_End<LevelTownsfolkSpot>(areas.spots);
        for (auto* entry = InlineArray_Begin<LevelTownsfolkSpot>(areas.spots); entry < end; ++entry)
            ObjectGrid_RemoveEntry(grid, &entry->gridEntry, &entry->gridEntry.minCode, &entry->gridEntry.maxCode);
    }
    LevelFillers& spawners = block->fillers;
    if (spawners.isInGrid)
    {
        ObjectGrid* const grid = &spawners.world->objectGrid;
        auto* const end = InlineArray_End<LevelElementFillerRegionEntry>(spawners.regions);
        for (auto* entry = InlineArray_Begin<LevelElementFillerRegionEntry>(spawners.regions); entry < end; ++entry)
            ObjectGrid_RemoveEntry(grid, &entry->gridEntry, &entry->gridEntry.minCode, &entry->gridEntry.maxCode);
    }
    LevelScript* const script = &block->script;
    if (script->keepsHandles && !script->isReplay)
        LevelScript_ReleaseRecording(script);
}

// 0x824F25E0. Tears down the world's level, its stat sheet and its dialogs, then resumes if it was paused for leaving.
void WorldLevel_OnWorldUnloaded(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    WorldLevel* const block = world->level;
    World_FreeLeavingObjects(world, false);
    if (block->statSheet)
        Asset_Release(block->statSheet);
    block->unk4A90 = 0;
    block->statSheet = nullptr;
    RingQueueHolder* const dialogs = block->dialogQueue;
    if (dialogs && dialogs->queue)
        Dialog_ClearAll(dialogs);
    if (s_pausedGameplay)
    {
        s_pausedGameplay = 0;
        Gameplay_Resume();
    }
}

// 0x82537DC0. The Xbox runs the search twice more and drops the results; it reads past the sheet when no entry has
// the name.
void WorldLevel_LoadStatSheet(WorldLevel* block)
{
    constexpr size_t kEntrySize = 192;
    NamedAssets_Find("stat_sheet", &block->statSheetId);
    const auto* const sheet = static_cast<const char*>(Asset_Get(&block->statSheetId, 0));
    block->statSheet = const_cast<char*>(sheet);
    int32_t count = 0;
    while (std::strcmp(sheet + count * kEntrySize, g_nullObjectTag) != 0)
        ++count;
    block->statSheetCount = count + 1;
}

// 0x824F22C0. Loads the stat sheet, then plays every record of the level script's replay from the start and waits
// on the world's 0xAA8 block.
void WorldLevel_OnWorldLoading(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    WorldLevel_LoadStatSheet(world->level);
    dword_82E0B594 = NoCallback;
    // The Xbox falls back to Level_CurrentScript for a null script, which the block's own never is.
    LevelScript* const script = &world->level->script;
    if (!script->backgroundRecords)
        return;
    for (uint32_t i = 0;; ++i)
    {
        void* const slot = Array_At(script->backgroundRecords->records, i);
        if (!slot)
            break;
        const ReplayRecord* const record = *static_cast<ReplayRecord* const*>(slot);
        if (!record)
            break;
        kReplayEventHandlers[record->type](script, record, record->payload, 0);
    }
    WorldScriptRequests_Update(&script->world->scriptRequests);
}

// 0x824F2660. Runs the save, content and audio-volume services once a frame.
void Game_UpdateSystems(intptr_t)
{
    ReplaySaving_Update();
    ContentService_Update(ContentService_Get());
    PhotoAlbum_Update(PhotoAlbum_Get(), false);
    ReplayAlbum_Update(ReplayAlbum_Get(), false);
    ContentListing_GiveUpIfStalled(ReplayShare_Get());
    ContentListing_GiveUpIfStalled(ContentShare_Get());
    AutoSave_Update();
    SavingIcon_Update();
}

// 0x824F2CC8. The Xbox reads the world without checking there is one.
void Game_OnLoadingFinished(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    const AssetId id = world->assetId;
    if (!g_session.hasFirstPlayer && !Level_IsTransition(&id) && !s_pausedGameplay)
        PauseForLeaving(world);
    s_leftForFrontend = 0;
    if (Movie_SameAsset(&g_mpFrontendLevelId, &id))
    {
        s_quitConfirmed = 0;
        s_askedToQuit = 0;
    }
}

// 0x824F2BA0. Leaves for the frontend, first pausing the game outside multiplayer and transition levels.
void Game_LeaveForFrontend(intptr_t)
{
    g_returnsToFrontend = 1;
    if (g_demoFlag[0])
    {
        if (ActiveWorld())
            Game_GoToFrontend();
        return;
    }
    if (g_isOnline)
        return;
    GameWorld* const world = ActiveWorld();
    if (!world)
        return;
    const AssetId id = world->assetId;
    if (Level_IsTransition(&id))
        return;
    PauseForLeaving(world);
    Game_GoToFrontend();
}

// 0x824F2DE8. Runs offline while the party has a join pending: asks first in a level, then leaves for the multiplayer
// frontend when the join is the first player's, else for the single player one.
void Game_LeaveToJoinSession(intptr_t)
{
    char16_t text[0x800] = {};
    if (s_leftForFrontend)
        return;

    if (!s_askedToQuit)
    {
        bool asked = false;
        GameWorld* const world = ActiveWorld();
        if (!g_isOnline && world)
        {
            AssetId id = world->assetId;
            if (world->state != 2)
            {
                s_askedToQuit = 1;
                if (!Movie_SameAsset(&g_mpFrontendLevelId, &id) && !Level_IsTransition(&id) &&
                    !Movie_SameAsset(&g_mainMenuSceneId, &id) && !Level_IsMainMenu(&id))
                {
                    GameText_GetFrontEnd("pause_confirmquittotitlescreen", text, 0x800, 1);
                    g_quitMessageBoxId = MessageBox_ShowYesNo(g_session.players[0], nullptr, text, "confirm",
                                                          QuitBox_OnConfirm, nullptr, "cancel",
                                                          QuitBox_OnCancel, nullptr, nullptr,
                                                          nullptr, 1);
                    asked = true;
                }
            }
        }
        if (!asked)
            s_quitConfirmed = 1;
    }

    if (!s_quitConfirmed)
        return;
    g_returnsToFrontend = 1;
    if (g_isOnline)
        return;

    MultiplayerSession* const party = g_partyParty;
    GameWorld* const world = ActiveWorld();
    bool multiplayer = false;
    if (world)
    {
        AssetId id = world->assetId;
        if (world->state == 2)
            return;
        if (Level_IsTransition(&id))
        {
            if (!Session_SetFirstPlayerFromPad(party->joinUser))
                return;
            multiplayer = true;
        }
        else
        {
            if (Movie_SameAsset(&g_mpFrontendLevelId, &id))
                return;
            if (g_session.hasFirstPlayer)
            {
                Profile* const first = g_session.players[0];
                multiplayer = party->joinUser == 255 || Profile_FindLocal(party->joinUser) == first;
            }
        }
    }

    if (multiplayer)
    {
        UIManager_Get()->allowsLive = 1;
        AssetId id;
        NamedAssets_Find("multiplayer_frontend", &id);
        Level_LeaveForScene(&id, g_uiWorld, 0, nullptr);
    }
    else
    {
        Game_GoToFrontend();
    }
    s_leftForFrontend = 1;
}

// 0x824F2928. Pauses: through the level script while its isReplay is set, else by opening the pause menu.
void Game_PauseReplayOrOpenMenu(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    if (!world || g_isLoadingPumping)
        return;
    const AssetId id = world->assetId;
    WorldLevel* const level = world->level;
    if (level)
    {
        if (level->photoMode.state)
            return;
        if (level->script.isReplay)
        {
            Replay_Pause(&level->script);
            return;
        }
    }
    if (Movie_SameAsset(&g_mainMenuSceneId, &id) || Movie_SameAsset(&g_garageLevelId, &id) || Level_IsTransition(&id) ||
        s_openedPauseMenu || g_pauseScene != kNoScene)
        return;
    Profile* const player = g_session.players[0];
    if (!player)
        return;

    // The Xbox reads the level block here without checking there is one.
    void* target = nullptr;
    if (world->level->gameId)
        target = &world->level->world;
    else if (!player->isAI && static_cast<uint32_t>(player->padIndex) < 4)
        target = world->players[player->padIndex].entity;
    if (!target)
        return;
    PauseMenu_Open(target, player);
    s_openedPauseMenu = 1;
}

// 0x824F2AB8. Unpauses: through the level script while its isReplay is set, else by closing the pause menu.
void Game_PlayReplayOrCloseMenu(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    WorldLevel* const level = world ? world->level : nullptr;
    if (level)
    {
        if (level->photoMode.state)
            return;
        if (level->script.isReplay)
        {
            Replay_Play(&level->script);
            return;
        }
    }
    if (s_openedPauseMenu && g_pauseScene != kNoScene && !g_pauseMenuClosing)
        PauseMenu_Close(PauseMenu_GetPlayer(), 0);
    s_openedPauseMenu = 0;
}

// 0x824F2708. Raises g_uiPauseHolds once, outside the main menu, garage and transition levels.
void Game_OnGameplayPaused(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    if (!world || g_isLoadingPumping || IsHeldByLevel(world))
        return;
    const AssetId id = world->assetId;
    if (Movie_SameAsset(&g_mainMenuSceneId, &id) || Movie_SameAsset(&g_garageLevelId, &id) ||
        Level_IsTransition(&id) || s_raisedUiPause)
        return;
    if (g_isOnline && Multiplayer_GetPlayTimer()->state == 1)
    {
        PausableTimer* const timer = Multiplayer_GetPlayTimer();
        timer->holdTime = SystemClock_GetInstance()->GetMilliseconds();
        timer->state = 2;
        s_heldPlayTimer = 1;
    }
    UI_AddPauseHold();
    s_raisedUiPause = 1;
}

// 0x824F2848. Undoes Game_OnGameplayPaused: restarts the held timer and lowers g_uiPauseHolds.
void Game_OnGameplayResumed(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    if (world && IsHeldByLevel(world))
        return;
    if (s_heldPlayTimer)
        PausableTimer_Run(Multiplayer_GetPlayTimer());
    s_heldPlayTimer = 0;
    if (s_raisedUiPause && g_uiPauseHolds > 0)
    {
        if (g_uiPauseHolds-- == 1)
            Worlds_Resume();
    }
    s_raisedUiPause = 0;
}

// 0x821C89D8
void Game_RegisterCallbacks()
{
    g_gameCallbacks[0] = WorldLevel_OnWorldLoading;
    g_gameCallbacks[3] = WorldLevel_OnSceneBegun;
    g_gameCallbacks[6] = WorldLevel_OnWorldUnloaded;
    g_gameCallbacks[4] = NoCallback;
    g_gameCallbacks[5] = WorldLevel_OnWorldUnloading;
    g_gameCallbacks[9] = Game_UpdateSystems;
    g_gameCallbacks[16] = NoCallback;
    g_gameCallbacks[13] = FrontendLoadVehicleDisplay_CloseAll;
    g_gameCallbacks[14] = Game_OnLoadingFinished;
    g_gameCallbacks[18] = NoCallback;
    g_gameCallbacks[40] = Game_PauseReplayOrOpenMenu;
    g_gameCallbacks[44] = Game_OnGameplayPaused;
    g_gameCallbacks[45] = Game_OnGameplayResumed;
    g_gameCallbacks[51] = Game_LeaveToJoinSession;
    g_gameCallbacks[50] = Game_LeaveForFrontend;
    g_gameCallbacks[41] = Game_PlayReplayOrCloseMenu;

    g_hudRenderHook = HudIndicators_DrawViewport;
    g_nodeRemovedHook = LevelFillers_ForgetObject;
    g_scenePassHook = LevelGame_DrawObjectives;
    g_laterScenePassHook = NoNodeHook;
    g_playerActorHook = Player_PickActorAsset;
    g_spawnPlayerHook = World_SpawnPlayerActor;

    g_worldHooks.initState = Game_InitState;
    g_worldHooks.createLevel = WorldLevel_Create;
    g_worldHooks.onStateStep = WorldLevel_OnStateStep;
    g_worldHooks.destroyLevel = WorldLevel_Destroy;
    g_worldHooks.onWorldStep = WorldLevel_OnWorldStep;
    g_worldHooks.onStoppedStep = WorldLevel_OnStoppedStep;
    g_worldHooks.onUpdateEnd = WorldLevel_OnUpdateEnd;
    g_worldHooks.onUpdateStart = WorldLevel_OnUpdateStart;
    g_worldHooks.onStateChange = nullptr;
    g_worldHooks.onFrameEnd = WorldLevel_OnFrameEnd;
    g_worldHooks.loadFirstScene = Game_LoadFirstScene;
}

// 0x82513BC8. The object grid's cells become 50 by 1000 by 50.
void Game_InitState()
{
    g_showsFinishedGame = 0;
    g_finishedGameReplay = nullptr;
    g_finishedGameReplaySize = 0;
    g_finishedGameThumbnailSize = 0;
    g_levelFlagsOverride = 0;
    GameText_Open();
    g_countScaleStep = static_cast<float>(
        std::pow(static_cast<double>(g_minCountScale / g_maxCountScale), static_cast<double>(1.0f / 7.0f)));
    g_objectGridCellSize[0] = 50;
    g_objectGridCellSize[1] = 1000;
    g_objectGridCellSize[2] = 50;

    AssetId id;
    NamedAssets_Find("ingame_loctext", &id);
    LocTextReader reader;
    LocTextReader_Open(&reader, &id, "ingame");
    LocTextReader_Get(&reader, "savegameloadfail", g_saveLoadFailedText, kSaveTextSize, 1);
    LocTextReader_Get(&reader, "savegamename", g_saveDisplayName, kSaveTextSize, 1);
    if (reader.data)
        Asset_Release(reader.data);
    NamedAssets_Find("ingame_loctext", &id);
    LocTextReader progress;
    LocTextReader_Open(&progress, &id, "ingame");
    LocTextReader_Get(&progress, "savegameinprogress", g_saveGameInProgressText, kSaveTextSize, 1);
    if (progress.data)
        Asset_Release(progress.data);

    Network_InitSessions();
    g_leftLevel.level = 0;
    g_leftLevel.levelKind = 0;
    g_leftLevel.getsGolfCart = 0;
    g_leftLevel.garageBlueprint = 0;
    g_leftLevel.builtBlueprint = 0;
    g_leftLevel.hasBuiltVehicle = 0;
    g_leftLevel.playerTransform = Matrix44{}; // unk_82E1BBD0, all zero
    g_leftLevel.hasPlayerTransform = 0;
}
