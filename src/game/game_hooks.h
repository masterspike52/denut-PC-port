#pragma once

#include <cstdint>

#include "core/asset_id.h"

struct D3DTexture;
struct Object;
struct GameWorld;
struct Vec4;

// Hook slots the game fills at boot for the engine to call. Slots typed as taking nothing have unknown arguments.
using ScriptNodeHook = void (*)(void* unk, void* node);
using WorldHook = void (*)(void* world);
// The render helpers pass 0 as unk2 to g_scenePassHook and g_laterScenePassHook.
using WorldRenderHook = void (*)(void* world, uint32_t unk, uint32_t unk2);

// 0x82E0B38C, 44 bytes.
struct WorldHooks
{
    void (*initState)();       // Game_InitState
    struct WorldLevel* (*createLevel)(GameWorld* world); // 0x04, WorldLevel_Create, the world's level
    void (*destroyLevel)(GameWorld* world, struct WorldLevel* level); // 0x08, WorldLevel_Destroy, frees the level
    WorldHook onStateStep;   // 0x0C, WorldLevel_OnStateStep
    WorldHook onWorldStep;   // 0x10, WorldLevel_OnWorldStep, called once per world step
    WorldHook onStoppedStep; // 0x14, WorldLevel_OnStoppedStep
    WorldHook onUpdateStart; // 0x18, WorldLevel_OnUpdateStart
    WorldHook onUpdateEnd;   // 0x1C, WorldLevel_OnUpdateEnd
    WorldHook onFrameEnd;    // 0x20, WorldLevel_OnFrameEnd
    void (*onStateChange)(void* world, int32_t state); // 0x24, on each world state change
    void (*loadFirstScene)();  // Game_LoadFirstScene, at the end of Game_InitFrontEnd
};

extern WorldRenderHook g_hudRenderHook;  // HudIndicators_DrawViewport, given (world, 1, the viewport)
extern ScriptNodeHook g_nodeRemovedHook; // when a script node is removed
extern WorldRenderHook g_scenePassHook;
extern WorldRenderHook g_laterScenePassHook;
extern Object* (*g_spawnPlayerHook)(GameWorld* world, const Vec4* position, const float* angles); // World_SpawnPlayerActor
extern bool (*g_playerActorHook)(AssetId* actor); // Player_PickActorAsset, the player's actor asset
extern WorldHooks g_worldHooks;
extern int32_t g_quitMessageBoxId; // Game_LeaveToJoinSession's quit message box, -1 for none

extern int32_t g_countScale;              // CountScale_Get scales only while set
extern int32_t g_countScalePowerOverride; // CountScale_Get's power in place of the entity's, unless -1
extern float g_minCountScale;  // 0.5
extern float g_maxCountScale;  // 1.5; CountScale_Get reads it
extern float g_countScaleStep; // Game_InitState's (g_minCountScale / g_maxCountScale) to the 1/7, for CountScale_Get

void Game_RegisterCallbacks(); // 0x821C89D8
// Clears the countdown state, opens the game text, reads the save texts, starts the sessions and clears
// g_leftLevel.
void Game_InitState(); // 0x82513BC8
// Makes the world's level block: photo mode, replay, dialogs, indicators, the multiplayer game and the rest.
struct WorldLevel* WorldLevel_Create(GameWorld* world); // 0x825141B0
void WorldLevel_Destroy(GameWorld* world, struct WorldLevel* level); // 0x82514610
void WorldLevel_OnStateStep(void* world);   // 0x822691F8
void WorldLevel_OnWorldStep(void* world);   // 0x82207320
void WorldLevel_OnStoppedStep(void* world);   // 0x82514128
void WorldLevel_OnUpdateStart(void* world);   // 0x821BDCE8
void WorldLevel_OnUpdateEnd(void* world);   // 0x8221CDD8
void WorldLevel_OnFrameEnd(void* world);   // 0x82514080
bool FrontBuffer_CopyToTexture(D3DTexture* texture); // 0x825160B0
void WorldLevel_OnWorldLoading(intptr_t);   // 0x824F22C0, given the world
// Loads the block's stat sheet and counts its entries up to and with the one named "objTag_Null".
void WorldLevel_LoadStatSheet(struct WorldLevel* block); // 0x82537DC0
void WorldLevel_OnWorldUnloading(intptr_t);   // 0x824F2440, given the world
void WorldLevel_OnWorldUnloaded(intptr_t);   // 0x824F25E0, given the world
void Game_UpdateSystems(intptr_t); // 0x824F2660, callback 9
void FrontendLoadVehicleDisplay_CloseAll(intptr_t);  // 0x824F26B8
void Game_OnGameplayPaused(intptr_t);  // 0x824F2708
void Game_OnGameplayResumed(intptr_t);  // 0x824F2848
void Game_OnLoadingFinished(intptr_t);  // 0x824F2CC8
void Game_LeaveForFrontend(intptr_t);  // 0x824F2BA0
void Game_LeaveToJoinSession(intptr_t);  // 0x824F2DE8
void Game_PauseReplayOrOpenMenu(intptr_t);  // 0x824F2928
void Game_PlayReplayOrCloseMenu(intptr_t);  // 0x824F2AB8
void Game_GoToFrontend();    // 0x82547D00
void Game_GoToMainMenu();    // 0x82547E40
