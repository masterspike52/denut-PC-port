#pragma once

#include <cstdint>

struct Entity;
struct GameWorld;
struct lua_State;

// The parts of the denut table that reach into the game.
namespace scripting
{
class ScriptMod;

constexpr int32_t kAvatarType = 2; // the class of all that stands or moves in a world
constexpr int32_t kActorType = 5;
constexpr int32_t kVehicleType = 267;

GameWorld* UsableWorld(); // null while there's none, or it's being loaded or left
bool IsKind(int32_t type, int32_t ancestor);

void OpenObjects(lua_State* state);
// Nil for null, or for one that's leaving unless that's asked for. The same object always gives the same value.
void PushObject(lua_State* state, Entity* entity, bool evenLeaving = false);
Entity* CheckObject(lua_State* state, int index);  // null once it's gone
void ForgetObject(ScriptMod& mod, Entity* entity);

void OpenWorld(lua_State* state); // each pushes its table: denut.world and so on
void OpenSave(lua_State* state);
void OpenCamera(lua_State* state);
void OpenSound(lua_State* state);
void OpenPad(lua_State* state);
void OpenKeys(lua_State* state);

int32_t Counter_Count();
const char* Counter_Name(int32_t counter);
const char* Flag_Name(int32_t set, uint32_t flag); // null without one

void Camera_Apply(); // what scripts asked for since the last time

// What the pad and the keyboard have done since the last update. The names are for the events.
void Input_Take();
int32_t Input_PressedButtons(const char** names, int32_t most);
int32_t Input_PressedKeys(const char** names, int32_t most);

extern bool g_ignoresDamage; // while a script's own damage is dealt, so that it isn't told of it
extern bool g_isMidStep;     // while scripts are told of something in the middle of the world's step
} // namespace scripting
