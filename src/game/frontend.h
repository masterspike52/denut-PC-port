#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct Profile;
struct WorldChallenges;

// Removes what an event cancels from a script's waiting list; nonzero when the event was handled.
using ScriptEventFilter = int32_t (*)(void* list, const int32_t* event);

// The 12 and 10 point bold fonts of each UI font set.
struct FontPair
{
    AssetId large; // "english_arial12_bold_font"
    AssetId small; // "english_arial10_bold_font"
};

// 0x82E0BE20, 12 bytes; cleared by Game_ResetVolatileState.
struct PendingLevelLoad
{
    uint32_t challenge; // 0x00
    uint32_t world;     // 0x04
    uint32_t unk08;
};

struct AudioSettingsAsset // 0x82E1825C
{
    uint8_t unk00[0x44];
    AssetId audioAsset; // 0x44, the asset Music_Init hands to the audio engine
    uint8_t unk48[0x38];
    uint32_t underwaterCue; // 0x80, the underwater cue
    uint32_t playbackCue;   // 0x84, what PlayerRewinds_Get keeps in its playbackCue
};
extern AudioSettingsAsset* g_audioSettings;

extern FontPair g_uiFontPairs[4];
extern FontPair* g_uiFontSets[4]; // the sets above, last first
extern ScriptEventFilter g_scriptEventFilter;
extern AssetId dword_82DE97C0; // "banjo_error", also in the next two
extern AssetId dword_82DE97C4;
extern AssetId dword_82DE97C8;
extern WorldChallenges* g_worldChallenges[9]; // the world challenges, by index
extern uint8_t g_defaultAlbumNamesRead;   // set once the names below are read
extern char16_t g_defaultAlbumNames[4][30]; // default local photo, live photo, local replay and live replay names
extern PendingLevelLoad g_pendingLevelLoad;
extern int32_t g_lastGameResult;      // ScriptCommand_FrontendC's type 99 compares it, 0 to 3
extern int32_t g_showsFinishedGame;   // Entity_ArriveForPendingChallenge shows the countdown while it's 1
extern uint32_t g_levelFlagsOverride; // flags type 100 tests in place of the level's dialogAnswer when set
extern uint32_t g_finishedGameAsset;  // the countdown params' replayGame
extern void* g_finishedGameReplay;    // freed and cleared by FinishedGame_OnResultsClosed
// Game_InitState clears them; ChallengeCountdown::OnPressing and ChallengeCountdown_c_OnReplayAlbumClosed use them.
extern int32_t g_finishedGameReplaySize;    // g_finishedGameReplay's size, as a replay those two save
extern int32_t g_finishedGameThumbnailSize; // g_finishedGameThumbnail's size
extern char16_t g_finishedGameReplayName[260]; // the name those two save the replay under; nothing writes it
extern uint8_t g_finishedGameThumbnail[0x3D00]; // the thumbnail those two save; nothing writes it
extern uint8_t g_finishedGameName[0x20]; // the countdown params' nameKey points here
extern float g_finishedGameValue;     // the countdown params' result
extern int32_t g_finishedGameByScore; // the countdown params' isScore
extern int32_t g_finishedGameShowsMedals;        // the countdown params' showsMedals
extern int32_t g_finishedGamePlace;   // the countdown params' rating; also picks the dialog suffix
extern int32_t g_spawnsGameAward;     // FinishedGame_OnResultsClosed makes the params object while set
extern int32_t g_recordsLevels;   // 1, and nothing changes it: levels are recorded while it's set
extern int32_t g_isReplayPlaying; // set while a replay plays
extern void (*g_onReplayEnd)(void* data); // Replay_EndPlayback calls it with g_replayEndData when it's set
extern void* g_replayEndData;
extern void* g_replayBlueprint;
extern uint32_t g_replayBlueprintSize;
extern void* g_playedReplay; // the replay Replay_StartPlayback copied, and its size
extern uint32_t g_playedReplaySize;
extern void (*g_frontEndInitHook)(int32_t); // nothing sets it

extern uint8_t g_spawnsRobotPlayer;  // set by LevelElementPlayerSpawn_Run; Player_PickActorAsset then picks the robot actor
extern Profile* g_spawningPlayer; // set by LevelElementPlayerSpawn_Run; a player Player_PickActorAsset checks before the session's first

void Game_InitFrontEnd();       // 0x82289470
struct Object;
struct GameWorld;
struct Vec4;
Object* World_SpawnPlayerActor(GameWorld* world, const Vec4* position, const float* angles); // 0x824FA2E0
bool Player_PickActorAsset(AssetId* actor); // 0x824FA358
void Frontend_Init();           // 0x824F19E0
void Game_ResetVolatileState(); // 0x824F1CE0
