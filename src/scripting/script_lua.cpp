#include "scripting/script_lua.h"

#include <algorithm>
#include <cmath>

namespace scripting
{
namespace
{
// Upvalues: the functions, the getters.
int Index(lua_State* state)
{
    lua_pushvalue(state, 2);
    if (lua_rawget(state, lua_upvalueindex(1)) != LUA_TNIL)
        return 1;
    lua_pushvalue(state, 2);
    if (lua_rawget(state, lua_upvalueindex(2)) == LUA_TNIL)
        return 1;
    lua_pushvalue(state, 1);
    lua_call(state, 1, 1);
    return 1;
}

// Upvalues: the setters, what it is.
int NewIndex(lua_State* state)
{
    lua_pushvalue(state, 2);
    if (lua_rawget(state, lua_upvalueindex(1)) == LUA_TNIL)
        return luaL_error(state, "%s has no '%s' that can be set", lua_tostring(state, lua_upvalueindex(2)),
                          luaL_tolstring(state, 2, nullptr));
    lua_pushvalue(state, 1);
    lua_pushvalue(state, 3);
    if (lua_pcall(state, 2, 0, 0) == LUA_OK)
        return 0;
    if (lua_type(state, -1) != LUA_TSTRING)
        return lua_error(state);
    // To a script it's no argument of a function, which is how Lua's own checks tell of it.
    std::string text(CheckText(state, -1));
    if (const size_t start = text.find(" ("); text.starts_with("bad argument #") && start != std::string::npos)
        text = text.substr(start + 2, text.size() - start - 3);
    return luaL_error(state, "'%s' can't be set: %s", luaL_tolstring(state, 2, nullptr), text.c_str());
}

bool HexDigits(std::string_view text, uint32_t* out)
{
    uint32_t value = 0;
    for (const char letter : text)
    {
        const char small = static_cast<char>(letter | 0x20);
        const bool isDigit = letter >= '0' && letter <= '9';
        if (!isDigit && (small < 'a' || small > 'f'))
            return false;
        value = value << 4 | static_cast<uint32_t>(isDigit ? letter - '0' : small - 'a' + 10);
    }
    *out = value;
    return true;
}

struct NamedColour
{
    std::string_view name;
    uint32_t value;
};
constexpr NamedColour kColours[] = {
    {"white", 0xFFFFFFFF},  {"black", 0x000000FF},  {"red", 0xE8403CFF},    {"green", 0x4CC552FF},
    {"blue", 0x3C7DE8FF},   {"yellow", 0xFFD83CFF}, {"orange", 0xFF9430FF}, {"purple", 0x9C54D8FF},
    {"pink", 0xFF7DB8FF},   {"cyan", 0x40D8E8FF},   {"grey", 0x909090FF},   {"gray", 0x909090FF},
    {"brown", 0x8C5A32FF},
};
} // namespace

void SetProperties(lua_State* state, const Property* properties, const luaL_Reg* functions, const char* kind)
{
    const int table = lua_gettop(state);
    lua_newtable(state); // the functions
    luaL_setfuncs(state, functions, 0);
    lua_newtable(state); // the getters
    for (const Property* property = properties; property->name; ++property)
    {
        lua_pushcfunction(state, property->get);
        lua_setfield(state, -2, property->name);
    }
    lua_pushcclosure(state, Index, 2);
    lua_setfield(state, table, "__index");
    lua_newtable(state); // the setters
    for (const Property* property = properties; property->name; ++property)
    {
        if (!property->set)
            continue;
        lua_pushcfunction(state, property->set);
        lua_setfield(state, -2, property->name);
    }
    lua_pushstring(state, kind);
    lua_pushcclosure(state, NewIndex, 2);
    lua_setfield(state, table, "__newindex");
    lua_pushstring(state, kind);
    lua_setfield(state, table, "__name");
    lua_pushboolean(state, 0); // what getmetatable gives scripts
    lua_setfield(state, table, "__metatable");
}

void PushSpace(lua_State* state, const Property* properties, const luaL_Reg* functions, const char* name)
{
    lua_newtable(state);
    lua_newtable(state);
    SetProperties(state, properties, functions, name);
    lua_setmetatable(state, -2);
}

void PushVector(lua_State* state, const Vec4& vector)
{
    lua_createtable(state, 0, 3);
    lua_pushnumber(state, vector.x);
    lua_setfield(state, -2, "x");
    lua_pushnumber(state, vector.y);
    lua_setfield(state, -2, "y");
    lua_pushnumber(state, vector.z);
    lua_setfield(state, -2, "z");
    lua_getfield(state, LUA_REGISTRYINDEX, "denut.vec");
    lua_setmetatable(state, -2);
}

Vec4 CheckVector(lua_State* state, int index)
{
    luaL_argexpected(state, lua_istable(state, index), index, "vec");
    float values[3];
    const char* const names[] = {"x", "y", "z"};
    for (int i = 0; i < 3; ++i)
    {
        if (lua_getfield(state, index, names[i]) == LUA_TNIL)
        {
            lua_pop(state, 1);
            lua_rawgeti(state, index, i + 1);
        }
        int isNumber = 0;
        values[i] = static_cast<float>(lua_tonumberx(state, -1, &isNumber));
        lua_pop(state, 1);
        if (!isNumber || !std::isfinite(values[i]))
            luaL_argerror(state, index, "a vec needs three finite numbers");
    }
    return Vec4{values[0], values[1], values[2], 0.0f};
}

float CheckFloat(lua_State* state, int index)
{
    const auto value = static_cast<float>(luaL_checknumber(state, index));
    if (!std::isfinite(value))
        luaL_argerror(state, index, "a finite number expected");
    return value;
}

uint32_t CheckColour(lua_State* state, int index)
{
    if (lua_istable(state, index))
    {
        uint32_t colour = 0;
        for (int i = 1; i <= 4; ++i)
        {
            lua_rawgeti(state, index, i);
            const double part = luaL_optnumber(state, -1, 1.0);
            lua_pop(state, 1);
            colour = colour << 8 | static_cast<uint32_t>(std::clamp(part, 0.0, 1.0) * 255.0 + 0.5);
        }
        return colour;
    }
    const std::string_view text = CheckText(state, index);
    uint32_t value = 0;
    if (text.starts_with('#') && (text.size() == 7 || text.size() == 9) && HexDigits(text.substr(1), &value))
        return text.size() == 7 ? value << 8 | 0xFF : value;
    for (const NamedColour& colour : kColours)
    {
        if (colour.name == text)
            return colour.value;
    }
    luaL_argerror(state, index, "a colour is \"#rrggbb\", \"#rrggbbaa\", {r, g, b, a} from 0 to 1, or a name like \"red\"");
    return 0;
}

std::string_view CheckText(lua_State* state, int index)
{
    size_t length = 0;
    const char* const text = luaL_checklstring(state, index, &length);
    return {text, length};
}

void PushText(lua_State* state, std::string_view text)
{
    lua_pushlstring(state, text.data(), text.size());
}

bool PushOption(lua_State* state, int index, const char* name)
{
    if (lua_isnoneornil(state, index))
        return false;
    luaL_checktype(state, index, LUA_TTABLE);
    if (lua_getfield(state, index, name) != LUA_TNIL)
        return true;
    lua_pop(state, 1);
    return false;
}

float OptionFloat(lua_State* state, int index, const char* name, float usual)
{
    if (!PushOption(state, index, name))
        return usual;
    if (!lua_isnumber(state, -1) || !std::isfinite(lua_tonumber(state, -1)))
        luaL_error(state, "the option '%s' needs a finite number", name);
    const auto value = static_cast<float>(lua_tonumber(state, -1));
    lua_pop(state, 1);
    return value;
}

uint32_t OptionColour(lua_State* state, int index, uint32_t usual)
{
    if (!PushOption(state, index, "colour") && !PushOption(state, index, "color"))
        return usual;
    const uint32_t value = CheckColour(state, lua_gettop(state));
    lua_pop(state, 1);
    return value;
}

std::u16string Widen(std::string_view text)
{
    constexpr char16_t kUnknown = u'?';
    std::u16string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();)
    {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first < 0x80)
        {
            out.push_back(first);
            continue;
        }
        const int more = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : first >= 0xC0 ? 1 : 0;
        uint32_t letter = first & (0x3Fu >> more);
        int found = 0;
        for (; found < more && i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80; ++found)
            letter = letter << 6 | (static_cast<unsigned char>(text[i++]) & 0x3F);
        out.push_back(more && found == more && letter < 0x10000 ? static_cast<char16_t>(letter) : kUnknown);
    }
    return out;
}
} // namespace scripting
