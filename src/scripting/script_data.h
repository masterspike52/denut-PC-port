#pragma once

#include <string>

struct lua_State;

// denut.data, what a mod keeps from one start of the game to the next, as JSON.
namespace scripting
{
bool IsEmptyTable(lua_State* state, int index);
bool DumpData(lua_State* state, int index, std::string* out, std::string* why);
bool PushData(lua_State* state, const std::string& text, std::string* why); // pushes nothing when it fails
} // namespace scripting
