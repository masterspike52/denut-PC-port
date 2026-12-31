#include "game/frontend.h"

#include <cstring>
#include <initializer_list>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/audio.h"
#include "game/content_albums.h"
#include "game/content_service.h"
#include "game/game_hooks.h"
#include "game/game_mode.h"
#include "game/game_state.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/packed_fields.h"
#include "game/profiles.h"
#include "game/script_commands.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/sound_effects.h"
#include "game/transitions.h"
#include "game/world_challenges.h"
#include "game/worlds.h"
#include "guide/leaderboards.h"

FontPair g_uiFontPairs[4];             // 0x82E2DB90
FontPair* g_uiFontSets[4];             // 0x82DEFCF8
ScriptEventFilter g_scriptEventFilter; // 0x82E0B580
AssetId dword_82DE97C0;
AssetId dword_82DE97C4;
AssetId dword_82DE97C8;
WorldChallenges* g_worldChallenges[9]; // 0x82E10094
uint8_t g_defaultAlbumNamesRead;       // 0x82E19AF0
char16_t g_defaultAlbumNames[4][30];   // 0x82E19AF2
PendingLevelLoad g_pendingLevelLoad;
int32_t g_lastGameResult;                // 0x82E0BE2C
int32_t g_showsFinishedGame;             // 0x82E0BE30
uint32_t g_levelFlagsOverride;           // 0x82E0BE34
uint32_t g_finishedGameAsset;            // 0x82E0BE38
void* g_finishedGameReplay;              // 0x82E0BE3C
int32_t g_finishedGameReplaySize;        // 0x82E0BE40
int32_t g_finishedGameThumbnailSize;     // 0x82E0FD84
char16_t g_finishedGameReplayName[260];  // 0x82E0BE44
uint8_t g_finishedGameThumbnail[0x3D00]; // 0x82E0C084
uint8_t g_finishedGameName[0x20];        // 0x82E0C04C
float g_finishedGameValue;               // 0x82E0C06C
int32_t g_finishedGameByScore;           // 0x82E0C070
int32_t g_finishedGameShowsMedals;
int32_t g_finishedGamePlace;         // 0x82E0C078
int32_t g_spawnsGameAward;           // 0x82E0C080
int32_t g_recordsLevels = 1;         // 0x82D8C268
int32_t g_isReplayPlaying;           // 0x82D8C26C
void (*g_onReplayEnd)(void*);        // 0x82D8C270
void* g_replayEndData;               // 0x82D8C274
void* g_replayBlueprint;             // 0x82D8C280
uint32_t g_replayBlueprintSize;      // 0x82D8C284
void* g_playedReplay;                // 0x82D8C288
uint32_t g_playedReplaySize;         // 0x82D8C28C
AudioSettingsAsset* g_audioSettings; // 0x82E1825C
void (*g_frontEndInitHook)(int32_t); // 0x82E1820C
uint8_t g_spawnsRobotPlayer;         // 0x82E19E2C
Profile* g_spawningPlayer;           // 0x82E19E30

namespace
{
constexpr int32_t kDefaultNameLength = 30;

// 0x824E3AD0
void NoUpdate(void*, ScriptCondition*)
{
}
} // namespace

// 0x824F19E0
void Frontend_Init()
{
    AssetId errorId;
    NamedAssets_Find("banjo_error", &errorId);
    for (int i = 3; i >= 0; --i)
    {
        NamedAssets_Find("english_arial12_bold_font", &g_uiFontPairs[i].large);
        NamedAssets_Find("english_arial10_bold_font", &g_uiFontPairs[i].small);
    }
    g_uiFontSets[1] = &g_uiFontPairs[2];
    g_uiFontSets[0] = &g_uiFontPairs[3];
    g_uiFontSets[2] = &g_uiFontPairs[1];
    g_uiFontSets[3] = &g_uiFontPairs[0];

    for (ScriptCommand command : {ScriptCommand_FrontendA, ScriptCommand_FrontendB, ScriptCommand_FrontendC,
                                  ScriptCommand_FrontendD, ScriptCommand_FrontendE, ScriptCommand_FrontendF})
        g_scriptCommandHandlers[g_scriptCommandHandlerCount++] = command;
    g_scriptEventFilter = Script_FilterEvent;
    dword_82DE97C0 = errorId;
    dword_82DE97C4 = errorId;
    dword_82DE97C8 = errorId;
    g_scriptConditionTypes[17] = {ScriptCondition_TestPlayerEnteredRide, ScriptCondition_UpdatePlayerEnteredRide};
    g_scriptConditionTypes[19] = {ScriptCondition_TestVehicleUpright, NoUpdate};
    g_scriptConditionTypes[21] = {ScriptCondition_TestCounter, NoUpdate};

    ObjectTypes_BuildIndex();
    for (int32_t i = 0; i < 9; ++i)
        g_worldChallenges[i] = WorldChallenges_Create(i);
    guide::ListLeaderboards();

    AssetId id;
    NamedAssets_Find("settings_audio", &id);
    g_audioSettings = static_cast<AudioSettingsAsset*>(Asset_Get(&id, 0));

    // Each getter makes its service on first use.
    ContentService_Get();
    PhotoAlbum_Get();
    ReplayAlbum_Get();
    ContentShare_Get();
    BlueprintInbox_Get();
    ReplayShare_Get();
    BlueprintOutbox_Get();
    ContentService_Start(ContentService_Get());

    NamedAssets_Find("ingame_loctext", &id);
    LocTextReader reader;
    LocTextReader_Open(&reader, &id, "ingame");
    LocTextReader_Get(&reader, "album_defaultLocalPhotoName", g_defaultAlbumNames[0], kDefaultNameLength, 1);
    LocTextReader_Get(&reader, "album_defaultLivePhotoName", g_defaultAlbumNames[1], kDefaultNameLength, 1);
    LocTextReader_Get(&reader, "album_defaultLocalReplayName", g_defaultAlbumNames[2], kDefaultNameLength, 1);
    LocTextReader_Get(&reader, "album_defaultLiveReplayame", g_defaultAlbumNames[3], kDefaultNameLength, 1);
    if (reader.data)
        Asset_Release(reader.data);
    g_defaultAlbumNamesRead = 1;
}

namespace
{
// Inlined in Game_InitFrontEnd and Game_ResetVolatileState.
void ClearPlayersVolatileData()
{
    for (uint32_t i = 0; i < static_cast<uint32_t>(g_session.playerCount); ++i)
    {
        if (g_gameStateDefinition.clearsVolatileFlags)
        {
            ProfileVolatileData* data = Session_GetLocalPlayerInSlot(i, false)->volatileFlags;
            std::memset(data->data, 0, data->size);
        }
    }
}
} // namespace

// 0x82289470
void Game_InitFrontEnd()
{
    SoundEffects_Init();
    PackedFields_Init(unk_82DA21B0, 3);
    PackedFields_Init(unk_82DA21F8, 2);
    if (g_worldHooks.initState)
        g_worldHooks.initState();
    if (g_frontEndInitHook)
        g_frontEndInitHook(0);
    if (!Transitions_IsIdle() && --g_transitionHolds == 0)
        Transitions_RestoreAfterHold();

    g_levelLoadState = 0;
    g_pendingUnloads = 0;
    g_pendingLoads = 0;
    ClearPlayersVolatileData();
    if (g_worldHooks.loadFirstScene)
        g_worldHooks.loadFirstScene();
}

// 0x824F1CE0
void Game_ResetVolatileState()
{
    ClearPlayersVolatileData();

    std::memset(&g_pendingLevelLoad, 0, sizeof(g_pendingLevelLoad));
    g_isReplayPlaying = 0;
    if (g_playedReplay)
    {
        Mem_Free(g_playedReplay);
        g_playedReplaySize = 0;
        g_playedReplay = nullptr;
    }
    if (g_replayBlueprint)
    {
        Mem_Free(g_replayBlueprint);
        g_replayBlueprintSize = 0;
        g_replayBlueprint = nullptr;
    }
}

// 0x824FA2E0. Spawns the actor g_playerActorHook picks, or nothing when it picks none.
Object* World_SpawnPlayerActor(GameWorld* world, const Vec4* position, const float* angles)
{
    AssetId actor;
    if (!g_playerActorHook(&actor))
        actor = 0;
    return World_SpawnObjectFromAssetUnscaled(world, position, angles, &actor, nullptr, nullptr, 0, 1, 0);
}

// 0x824FA358. Banjo wears the tuxedo once bit 6 of the player's volatile byte 0x5E is set.
bool Player_PickActorAsset(AssetId* actor)
{
    if (g_spawnsRobotPlayer)
        return NamedAssets_Find("robotbanjo_actor", actor);
    Profile* player = g_spawningPlayer;
    if (!player)
    {
        if (g_session.hasFirstPlayer)
            player = g_session.players[0];
        if (!player)
            return NamedAssets_Find("banjo_actor", actor);
    }
    if (player->flags->data[0x5E] & 0x40)
        return NamedAssets_Find("tuxedobanjo_actor", actor);
    return NamedAssets_Find("banjo_actor", actor);
}
