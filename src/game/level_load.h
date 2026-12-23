#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct WorldSlot; // 0x82E181F4
struct GameWorld;

extern int32_t g_loadedWorldState;       // the state the loaded world is given
extern int32_t g_awaitsUnloadTransition; // set while LevelLoad_Unload waits for the transition
extern void (*g_worldsAdvancedHook)(GameWorld* world); // after LevelLoad_Advance steps the worlds; nothing sets it

// What Level_Request and Level_Unload record.
extern AssetId g_requestedLevel;     // 0x82E18130, the level asked for, 0 for none
extern int32_t g_loadTransitionKind; // their last argument
extern intptr_t g_levelLoadRequest;  // 0x82E181D4, Level_Request's first argument
extern int32_t dword_82E181D8;
extern int32_t g_requestIsUnloading;
extern int32_t g_requestRunsInBackground;
extern int32_t dword_82E181E4;
extern int32_t g_requestActivates;
extern int32_t g_requestWorldState;        // set by every Level_Request
extern WorldSlot* g_nextActiveSlot; // Level_Unload clears it when it unloads that slot
extern int32_t dword_82E19A18;         // Level_Request clears it
extern void (*g_levelRequestedHook)(); // Level_Request calls it; nothing sets it
extern int32_t g_returnsToFrontend;    // set when the game heads back to the frontend

// 0x82E28C60: a scene to load later, with what Common_util_82548110 recorded about it.
struct LeftLevelState
{
    AssetId level;           // 0x00, the scene, 0 for none
    int32_t levelKind;       // 0x04
    int32_t getsGolfCart;    // 0x08
    int32_t hasBuiltVehicle; // 0x0C
    int32_t garageBlueprint; // 0x10
    int32_t builtBlueprint;  // 0x14
    uint8_t unk18[8];
    Matrix44 playerTransform;   // 0x20
    int32_t hasPlayerTransform; // 0x60, set when playerTransform was given
};
extern LeftLevelState g_unknownWorldState;

// Callbacks around a world's life; nothing sets them.
extern void (*g_worldCreatedHook)(GameWorld* world);   // after Level_Create makes it
extern void (*g_worldDestroyedHook)(GameWorld* world); // as Level_Destroy frees it
extern void (*g_lastWorldGoneHook)(GameWorld* world);  // once the last world is gone, given null
extern void (*g_worldActivatedHook)(GameWorld* world); // after Level_Activate activates it
extern void (*g_worldLeavingHook)(GameWorld* world);   // before the active world is left for another

// Destroys the slots marked to unload, then makes the requested world.
void LevelLoad_Load();       // 0x82289F18
void Level_Activate();       // 0x82289908, the slot g_currentWorldSlot holds
void Level_StartRequested(); // 0x822899A0
void Level_Create(AssetId* id, WorldSlot* slot); // 0x82289AD8, clears id
void Level_Destroy(WorldSlot* slot);                        // 0x82289C30
void LevelLoad_Advance();                                   // 0x8228A0F8
void LevelLoad_Unload();                                    // 0x8228A368
void LevelLoad_Finish();                                    // 0x8228A470
void Common_util_8228A1A0();                                // 0x8228A1A0
void Level_FinishLoad(int32_t state, bool wasLoad);         // 0x82289590
bool Level_Unload(uintptr_t level, int32_t transitionKind); // 0x82289640, by world or by the slot's requestKey
bool Level_Request(intptr_t request, const AssetId* id, int32_t unk, int32_t activates, int32_t runsInBackground,
                   int32_t transitionKind);                   // 0x82289720
bool Level_LoadScene(const AssetId* id, int32_t runsInBackground); // 0x82289810
// A replay's end callback: loads g_unknownWorldState's scene when it has one.
void Level_LoadScene_g_unknownWorldState(void* data); // 0x8259BF08, data unused
bool Common_util_82548110(const AssetId* id, const GameWorld* world, int32_t getsGolfCart,
                          const Matrix44* transform); // 0x82548110
// Loads a level picked from the "timeofdaysettings" asset; false while it isn't named.
bool Class82158240_util_82548080(const GameWorld* world); // 0x82548080
void Game_LoadFirstScene();                         // 0x82514178
