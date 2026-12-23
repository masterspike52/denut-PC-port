#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct LevelScript;
struct Profile;
struct GameWorld;

extern uint8_t g_replayControlsSkipFrame; // Replay_SetMenuState sets it; the controls then skip a frame and clear it

void Replay_SetMenuState(LevelScript* script, int32_t state); // 0x8251CDC0
bool UsesStr_ReplayEndRepeat(LevelScript* script);            // 0x825235F8, the replayed game's results
void Replay_OnPhotoModeExit();                                // 0x82522748
int32_t Replay_OnBlueprintVehicleSelected(void* script, const uint32_t* blueprint, uint32_t price,
                                          int32_t closed); // 0x82523A80
void Replay_OnBlueprintNameEntered(bool success, void* script); // 0x82523BB0
bool Replay_SaveBlueprint(void* script, Profile* player);       // 0x82523CC8
bool Replay_OnDialogDismissed(void* script, Profile* player);   // 0x82523DA0
void UsesStr_replay_end_title_helper(Profile* player, bool isFirstPlace, int32_t rating, const AssetId* asset,
                                     float value); // 0x82553880, the Xbox's r6 is skipped: it isn't read
bool Live_HasPendingInvite_wrapper(); // 0x82523DC8, true while GameCallback51's quit box is down and no invite waits
bool Replay_OnQuitConfirmed(void* script, Profile* owner); // 0x8251E1F0
bool Replay_OnQuitCancelled(void* script, Profile* owner); // 0x8251E218
void Replay_ShowControlsButtonBar(LevelScript* script);    // 0x82524090
void Replay_EndPlayback(LevelScript* script);              // 0x82518410, a null script means Level_CurrentScript's
void Replay_Restart(LevelScript* script);                  // 0x82518320
// Loads the replay scene and keeps copies of the replay and of blueprint; error gets Replay_ValidateHeader's, or 3.
bool Replay_StartPlayback(const GameWorld* world, const void* replay, uint32_t size, const void* blueprint,
                          uint32_t blueprintSize, void (*onEnd)(void* data), void* onEndData, int32_t* error); // 0x825180A8
// Plays the player's saved replay with the id; when it ends the challenge it was of autobegins.
bool Replay_StartPlaybackFromFile(const GameWorld* world, Profile* player, const AssetId* id); // 0x82518228
void UsesStr_replay_scene_callback(void* data); // 0x823D5258, data unused
void UsesStr_replay_really_quit_title_helper_82522CD8(LevelScript* script); // 0x82522CD8
void UsesStr_replay_really_quit_title_helper_82523930(LevelScript* script); // 0x82523930, a null script means Level_CurrentScript's
void UsesStr_replay_really_quit_title(LevelScript* script); // 0x82269388, a null script means Level_CurrentScript's
// With g_isReplayPlaying set, sets the script up to play the copied replay: camera, pad, quads, rows and records.
// Else frees the copies.
void UsesStr_camera_globalsettings(LevelScript* script); // 0x825173D8
// Undoes UsesStr_camera_globalsettings when it set the script up, freeing the replay's objects and records.
void WorldHook2_helper_82517BE0(LevelScript* script); // 0x82517BE0
// Sets the script up to record the level, unless it's playing a replay or is a front end, garage or transition level.
void UsesStr_replay_supportedscripts(LevelScript* script); // 0x82527B10
