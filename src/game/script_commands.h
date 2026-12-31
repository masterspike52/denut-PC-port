#pragma once

#include <cstdint>

#include "core/asset_id.h"

// Runs one level script command; 4 means the handler doesn't own it, so the next one is tried.
using ScriptCommand = int32_t (*)(void* command, void* script, bool unk, bool unk2);

constexpr int32_t kScriptCommandCapacity = 20;

// What the handlers return: 3 once a command is handled, 4 when it isn't the handler's. After a 1 the runner
// takes the scripts of the stack entry in use again.
constexpr int32_t kScriptCommandStackChanged = 1;
constexpr int32_t kScriptCommandNop = 2;
constexpr int32_t kScriptCommandDone = 3;
constexpr int32_t kScriptCommandNotMine = 4;

// A command in a level script: its size in bytes, its type, then its arguments. Handlers get a cursor to it.
struct ScriptCommandData
{
    uint32_t size;
    int32_t type;
    uint32_t args[1]; // 0x08
};

extern int32_t g_scriptCommandHandlerCount;                              // the handlers registered
extern ScriptCommand g_scriptCommandHandlers[kScriptCommandCapacity]; // tried in order for each command

// 0x82D9D474: the sorted actor strategy names; a strategy's id is 1001 plus its index, and 1000 is the Null name's.
constexpr int32_t kActorStrategyNames = 77;
extern const char* const kActorStrategyActionNames[kActorStrategyNames];

void Script_RegisterCameraFunctions(); // 0x822BB6A8, registers the base handlers, camera included

int32_t ScriptCommand_Nop(void* command, void* script, bool unk, bool unk2);              // 0x822BB800
int32_t ScriptCommand_ActivateAndExplode(void* command, void* script, bool unk, bool unk2);           // 0x8239A0D8
int32_t ScriptCommand_SetBackgroundModelValue(void* command, void* script, bool sceneHasBegun, bool unk2); // 0x8239A1C8
int32_t ScriptCommand_Marker(void* command, void* script, bool unk, bool unk2);           // 0x8239A6D0
int32_t ScriptCommand_Flow(void* command, void* script, bool sceneHasBegun, bool unk2);   // 0x8239A6F8
int32_t ScriptCommand_Progress(void* command, void* script, bool unk, bool unk2);         // 0x8239A898
int32_t ScriptCommand_ActorsByType(void* command, void* script, bool unk, bool unk2);           // 0x82399AD8
int32_t ScriptCommand_Conditions(void* command, void* script, bool unk, bool unk2);          // 0x8239A230
int32_t ScriptCommand_Sound(void* command, void* script, bool unk, bool unk2);            // 0x8239B620
int32_t ScriptCommand_LocalPlayer(void* command, void* script, bool sceneHasBegun, bool unk2);     // 0x8239C048
int32_t ScriptCommand_CutscenesAndMovies(void* command, void* script, bool unk, bool unk2);           // 0x8239B768
int32_t ScriptCommand_ObjectsAndPlacements(void* command, void* script, bool unk, bool unk2);         // 0x8239AA58
int32_t ScriptCommand_World(void* command, void* script, bool sceneHasBegun, bool unk2);  // 0x8239C318
int32_t ScriptCommand_CollectObjectOfType(void* entry, void* context); // 0x8239B5D0, an object grid callback

struct GameWorld;
int32_t ScriptCommand_RunMovie(GameWorld* world, const AssetId* id, float fadeInTime, float fadeOutTime,
                          float decibels, int32_t flag, int32_t intro); // 0x8239BDD8
int32_t ScriptCommand_FrontendE(void* command, void* script, bool unk, bool unk2); // 0x824FBEF0
int32_t ScriptCommand_FrontendC(void* command, void* script, bool unk, bool unk2); // 0x824FB9A0
int32_t ScriptCommand_FrontendD(void* command, void* script, bool unk, bool unk2); // 0x824FBA98
int32_t ScriptCommand_FrontendA(void* command, void* script, bool unk, bool unk2); // 0x824FB8C0
int32_t ScriptCommand_FrontendB(void* command, void* script, bool unk, bool unk2); // 0x824FBB90
int32_t ScriptCommand_FrontendF(void* command, void* script, bool unk, bool unk2); // 0x824FBF38
ScriptCommandData* ScriptCommand_FindElseOrEnd(ScriptCommandData* command);              // 0x822D8380

struct WorldObjectHolder;
void WorldObjectHolder_CreateDigitModels(WorldObjectHolder* objects, const AssetId* ids); // 0x8238B130, ten ids
ScriptCommandData* ScriptCommand_FindConditionBlockEnd(ScriptCommandData* command);     // 0x822D8400
