#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "core/math.h"
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

// What the functions scripts call have in common. Lua is built as C++, so its errors unwind as exceptions do.
namespace scripting
{
struct Property
{
    const char* name;
    lua_CFunction get; // both called with the object first; the new value is second
    lua_CFunction set; // null when scripts can only read it
};

// Gives the table or metatable at the top __index and __newindex for the properties. What else is looked up is in the
// table of functions below it, or null, and `kind` names the thing in errors.
void SetProperties(lua_State* state, const Property* properties, const luaL_Reg* functions, const char* kind);
// Pushes a table with the functions and properties, such as denut.world.
void PushSpace(lua_State* state, const Property* properties, const luaL_Reg* functions, const char* name);

void PushVector(lua_State* state, const Vec4& vector); // x, y and z
Vec4 CheckVector(lua_State* state, int index);
float CheckFloat(lua_State* state, int index); // refuses infinities and what isn't a number at all
uint32_t CheckColour(lua_State* state, int index); // as 0xRRGGBBAA, from "#rrggbb[aa]", a name or {r, g, b, a}
std::string_view CheckText(lua_State* state, int index);
void PushText(lua_State* state, std::string_view text);

// A field of the table of options at the index, which may be missing altogether.
float OptionFloat(lua_State* state, int index, const char* name, float usual);
uint32_t OptionColour(lua_State* state, int index, uint32_t usual); // "colour" or "color"
bool PushOption(lua_State* state, int index, const char* name);     // false, and nothing pushed, without it

std::u16string Widen(std::string_view text); // from UTF-8
} // namespace scripting
