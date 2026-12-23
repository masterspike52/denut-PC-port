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
    struct WorldLevel* (*createLevel)(GameWorld* world); // 0x04, WorldHook1, the world's level
    void (*destroyLevel)(GameWorld* world, struct WorldLevel* level); // 0x08, WorldHook2, frees the level
    WorldHook onStateStep;   // 0x0C, WorldHook3
    WorldHook onWorldStep;   // 0x10, WorldHook4, called once per world step
    WorldHook onStoppedStep; // 0x14, WorldHook5
    WorldHook onUpdateStart; // 0x18, WorldHook6
    WorldHook onUpdateEnd;   // 0x1C, WorldHook7
    WorldHook onFrameEnd;    // 0x20, WorldHook8
    void (*onStateChange)(void* world, int32_t state); // 0x24, on each world state change
    void (*loadFirstScene)();  // Game_LoadFirstScene, at the end of Game_InitFrontEnd
};

extern WorldRenderHook g_hudRenderHook;  // AssetStreamerHook, given (world, 1, the viewport)
extern ScriptNodeHook g_nodeRemovedHook; // when a script node is removed
extern WorldRenderHook g_scenePassHook;
extern WorldRenderHook g_laterScenePassHook;
extern Object* (*g_spawnPlayerHook)(GameWorld* world, const Vec4* position, const float* angles); // FrontendHook0
extern bool (*g_playerActorHook)(AssetId* actor); // FrontendHook1, the player's actor asset
extern WorldHooks g_worldHooks;
extern int32_t g_quitMessageBoxId; // GameCallback51's quit message box, -1 for none

extern int32_t g_countScale;              // CountScale_Get scales only while set
extern int32_t g_countScalePowerOverride; // CountScale_Get's power in place of the entity's, unless -1
extern float g_minCountScale;  // 0.5
extern float g_maxCountScale;  // 1.5; CountScale_Get reads it
extern float g_countScaleStep; // Game_InitState's (g_minCountScale / g_maxCountScale) to the 1/7, for CountScale_Get

void Game_RegisterCallbacks(); // 0x821C89D8
// Clears the countdown state, opens the game text, reads the save texts, starts the sessions and clears
// g_unknownWorldState.
void Game_InitState(); // 0x82513BC8
// Makes the world's level block: photo mode, replay, dialogs, indicators, the multiplayer game and the rest.
struct WorldLevel* WorldHook1(GameWorld* world); // 0x825141B0
void WorldHook2(GameWorld* world, struct WorldLevel* level); // 0x82514610
void WorldHook3(void* world);   // 0x822691F8
void WorldHook4(void* world);   // 0x82207320
void WorldHook5(void* world);   // 0x82514128
void WorldHook6(void* world);   // 0x821BDCE8
void WorldHook7(void* world);   // 0x8221CDD8
void WorldHook8(void* world);   // 0x82514080
bool WorldHook8_util(D3DTexture* texture); // 0x825160B0
void GameCallback0(intptr_t);   // 0x824F22C0, given the world
// Loads the block's stat sheet and counts its entries up to and with the one named "objTag_Null".
void UsesStr_stat_sheet(struct WorldLevel* block); // 0x82537DC0
void GameCallback5(intptr_t);   // 0x824F2440, given the world
void GameCallback6(intptr_t);   // 0x824F25E0, given the world
void Game_UpdateSystems(intptr_t); // 0x824F2660, callback 9
void GameCallback13(intptr_t);  // 0x824F26B8
void GameCallback44(intptr_t);  // 0x824F2708
void GameCallback45(intptr_t);  // 0x824F2848
void GameCallback14(intptr_t);  // 0x824F2CC8
void GameCallback50(intptr_t);  // 0x824F2BA0
void GameCallback51(intptr_t);  // 0x824F2DE8
void GameCallback40(intptr_t);  // 0x824F2928
void GameCallback41(intptr_t);  // 0x824F2AB8
void Common_util_82547D00();    // 0x82547D00
void Common_util_82547E40();    // 0x82547E40
