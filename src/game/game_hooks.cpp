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
void (*dword_82E0B594)(intptr_t); // only GameCallback0 sets it, to the empty callback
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

uint8_t s_raisedUiPause;   // 0x82E19C29, set by GameCallback44 once it has raised g_uiPauseHolds
uint8_t s_heldPlayTimer;   // 0x82E19C2A, set by GameCallback44 once it has held Common_util_823D5520's timer
uint8_t s_openedPauseMenu; // 0x82E19C2B, set once GameCallback40 has opened the pause menu
uint8_t s_pausedGameplay;  // 0x82E19C2C, set once GameCallback14 or GameCallback50 has paused the game
uint8_t s_askedToQuit;     // 0x82E19C2D, set once GameCallback51 has asked; cleared in the multiplayer frontend
uint8_t s_quitConfirmed;   // 0x82E19C2E, set once quitting is confirmed or needs no asking
uint8_t s_leftForFrontend; // 0x82E19C2F, set once GameCallback51 has left for a frontend

// 0x824F3090. The quit box's confirm: GameCallback51 leaves on its next call.
bool GameCallback51_callback(void*, Profile*)
{
    s_quitConfirmed = 1;
    g_quitMessageBoxId = -1;
    return true;
}

// 0x824F30B0. The quit box's cancel.
bool GameCallback51_callback_824F30B0(void*, Profile*)
{
    if (g_isNetworkReady && g_partyParty->isJoinPending)
        Class8214D970_util_826ABB00(g_partyParty);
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
void Common_util_82547D00()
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
    g_unknownWorldState.level = 0;
    g_unknownWorldState.playerTransform = Matrix44{}; // unk_82E1BBD0, all zero
    g_unknownWorldState.levelKind = 0;
    g_unknownWorldState.garageBlueprint = 0;
    g_unknownWorldState.getsGolfCart = 0;
    g_unknownWorldState.builtBlueprint = 0;
    g_unknownWorldState.hasBuiltVehicle = 0;
    g_unknownWorldState.hasPlayerTransform = 0;
    Level_LoadScene(&g_frontendLevelId, 0);
}

// 0x82547E40. Clears g_unknownWorldState and loads the main menu scene.
void Common_util_82547E40()
{
    g_returnsToFrontend = 1;
    g_unknownWorldState.level = 0;
    g_unknownWorldState.playerTransform = Matrix44{}; // unk_82E1BBD0, all zero
    g_unknownWorldState.levelKind = 0;
    g_unknownWorldState.garageBlueprint = 0;
    g_unknownWorldState.getsGolfCart = 0;
    g_unknownWorldState.builtBlueprint = 0;
    g_unknownWorldState.hasBuiltVehicle = 0;
    g_unknownWorldState.hasPlayerTransform = 0;
    Level_LoadScene(&g_mainMenuSceneId, 0);
}

// 0x824F2440. Frees the level's polylines, ends its tubes and drops their capsules, and takes the 0x4730 and 0x4780
// entries out of the grid; then the level script's recording takes its handles.
void GameCallback5(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    WorldLevel* const block = world->level;
    InlineArray& polylines = block->poles;
    while (polylines.data != polylines.end)
    {
        auto* const polyline = reinterpret_cast<LevelPole*>(polylines.data);
        Mem_Free(polyline->points);
        InlineArray_Remove_822ED9F0(&polylines, polyline);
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
            avatar_util_8222B7D0(grid, &entry->gridEntry, &entry->gridEntry.minCode, &entry->gridEntry.maxCode);
    }
    LevelFillers& spawners = block->fillers;
    if (spawners.isInGrid)
    {
        ObjectGrid* const grid = &spawners.world->objectGrid;
        auto* const end = InlineArray_End<Element47Entry>(spawners.regions);
        for (auto* entry = InlineArray_Begin<Element47Entry>(spawners.regions); entry < end; ++entry)
            avatar_util_8222B7D0(grid, &entry->gridEntry, &entry->gridEntry.minCode, &entry->gridEntry.maxCode);
    }
    LevelScript* const script = &block->script;
    if (script->keepsHandles && !script->isReplay)
        WorldHook4_util_82527D58(script);
}

// 0x824F25E0. Tears down the world's level, its stat sheet and its dialogs, then resumes if it was paused for leaving.
void GameCallback6(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    WorldLevel* const block = world->level;
    Common_util_821BE050(world, false);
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
void UsesStr_stat_sheet(WorldLevel* block)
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
void GameCallback0(intptr_t arg)
{
    auto* const world = reinterpret_cast<GameWorld*>(arg);
    UsesStr_stat_sheet(world->level);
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
    World_util_8225F138(&script->world->scriptRequests);
}

// 0x824F2660. Runs the save, content and audio-volume services once a frame.
void Game_UpdateSystems(intptr_t)
{
    ReplaySaving_Update();
    ContentService_Update(ContentService_Get());
    LocalAlbum_Update(PhotoAlbum_Get(), false);
    ReplayAlbum_Update(ReplayAlbum_Get(), false);
    ContentTransfer_Update(ReplayShare_Get());
    ContentTransfer_Update(ContentShare_Get());
    AudioVolumes_Update();
    SavingIcon_Update();
}

// 0x824F2CC8. The Xbox reads the world without checking there is one.
void GameCallback14(intptr_t)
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
void GameCallback50(intptr_t)
{
    g_returnsToFrontend = 1;
    if (g_demoFlag[0])
    {
        if (ActiveWorld())
            Common_util_82547D00();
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
    Common_util_82547D00();
}

// 0x824F2DE8. Quitting to the title: asks first in a level, then leaves for the single or multiplayer frontend.
void GameCallback51(intptr_t)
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
                                                          GameCallback51_callback, nullptr, "cancel",
                                                          GameCallback51_callback_824F30B0, nullptr, nullptr,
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
            if (!Common_util_82286B88(party->joinUser))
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
        Common_util_82548110(&id, g_uiWorld, 0, nullptr);
    }
    else
    {
        Common_util_82547D00();
    }
    s_leftForFrontend = 1;
}

// 0x824F2928. Pauses: through the level script while its isReplay is set, else by opening the pause menu.
void GameCallback40(intptr_t)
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
            GameCallback40_util(&level->script);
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
void GameCallback41(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    WorldLevel* const level = world ? world->level : nullptr;
    if (level)
    {
        if (level->photoMode.state)
            return;
        if (level->script.isReplay)
        {
            GameCallback41_util(&level->script);
            return;
        }
    }
    if (s_openedPauseMenu && g_pauseScene != kNoScene && !g_pauseMenuClosing)
        PauseMenu_Close(WorldHook4_util_8255B7E8(), 0);
    s_openedPauseMenu = 0;
}

// 0x824F2708. Raises g_uiPauseHolds once, outside the main menu, garage and transition levels.
void GameCallback44(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    if (!world || g_isLoadingPumping || IsHeldByLevel(world))
        return;
    const AssetId id = world->assetId;
    if (Movie_SameAsset(&g_mainMenuSceneId, &id) || Movie_SameAsset(&g_garageLevelId, &id) ||
        Level_IsTransition(&id) || s_raisedUiPause)
        return;
    if (g_isOnline && Common_util_823D5520()->state == 1)
    {
        PausableTimer* const timer = Common_util_823D5520();
        timer->holdTime = SystemClock_GetInstance()->GetMilliseconds();
        timer->state = 2;
        s_heldPlayTimer = 1;
    }
    Common_util_823AE8A0();
    s_raisedUiPause = 1;
}

// 0x824F2848. Undoes GameCallback44: restarts the held timer and lowers g_uiPauseHolds.
void GameCallback45(intptr_t)
{
    GameWorld* const world = ActiveWorld();
    if (world && IsHeldByLevel(world))
        return;
    if (s_heldPlayTimer)
        Common_util_823D5590(Common_util_823D5520());
    s_heldPlayTimer = 0;
    if (s_raisedUiPause && g_uiPauseHolds > 0)
    {
        if (g_uiPauseHolds-- == 1)
            Common_util_8228A1A0();
    }
    s_raisedUiPause = 0;
}

// 0x821C89D8
void Game_RegisterCallbacks()
{
    g_gameCallbacks[0] = GameCallback0;
    g_gameCallbacks[3] = GameCallback3;
    g_gameCallbacks[6] = GameCallback6;
    g_gameCallbacks[4] = NoCallback;
    g_gameCallbacks[5] = GameCallback5;
    g_gameCallbacks[9] = Game_UpdateSystems;
    g_gameCallbacks[16] = NoCallback;
    g_gameCallbacks[13] = GameCallback13;
    g_gameCallbacks[14] = GameCallback14;
    g_gameCallbacks[18] = NoCallback;
    g_gameCallbacks[40] = GameCallback40;
    g_gameCallbacks[44] = GameCallback44;
    g_gameCallbacks[45] = GameCallback45;
    g_gameCallbacks[51] = GameCallback51;
    g_gameCallbacks[50] = GameCallback50;
    g_gameCallbacks[41] = GameCallback41;

    g_hudRenderHook = AssetStreamerHook;
    g_nodeRemovedHook = ScriptEventHook0;
    g_scenePassHook = ScriptEventHook1;
    g_laterScenePassHook = NoNodeHook;
    g_playerActorHook = FrontendHook1;
    g_spawnPlayerHook = FrontendHook0;

    g_worldHooks.initState = Game_InitState;
    g_worldHooks.createLevel = WorldHook1;
    g_worldHooks.onStateStep = WorldHook3;
    g_worldHooks.destroyLevel = WorldHook2;
    g_worldHooks.onWorldStep = WorldHook4;
    g_worldHooks.onStoppedStep = WorldHook5;
    g_worldHooks.onUpdateEnd = WorldHook7;
    g_worldHooks.onUpdateStart = WorldHook6;
    g_worldHooks.onStateChange = nullptr;
    g_worldHooks.onFrameEnd = WorldHook8;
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
    g_unknownWorldState.level = 0;
    g_unknownWorldState.levelKind = 0;
    g_unknownWorldState.getsGolfCart = 0;
    g_unknownWorldState.garageBlueprint = 0;
    g_unknownWorldState.builtBlueprint = 0;
    g_unknownWorldState.hasBuiltVehicle = 0;
    g_unknownWorldState.playerTransform = Matrix44{}; // unk_82E1BBD0, all zero
    g_unknownWorldState.hasPlayerTransform = 0;
}
