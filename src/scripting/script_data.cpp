#include "scripting/script_data.h"

#include <cmath>
#include <cstdio>
#include <map>

#include "assets/json.h"
#include "scripting/script_lua.h"

namespace scripting
{
namespace
{
using assets::Json;

constexpr int kDeepest = 32;

Json DumpValue(lua_State* state, int index, int depth, std::string* why);

Json DumpNumber(lua_State* state, int index, std::string* why)
{
    if (lua_isinteger(state, index))
        return Json::Signed(lua_tointeger(state, index));
    const double value = lua_tonumber(state, index);
    if (!std::isfinite(value))
    {
        *why = "it has a number that isn't finite";
        return {};
    }
    char text[40];
    std::snprintf(text, sizeof(text), "%.17g", value);
    std::string written = text;
    if (written.find_first_of(".e") == std::string::npos)
        written += ".0"; // or it would come back as an integer
    return Json::Number(written);
}

Json DumpTable(lua_State* state, int index, int depth, std::string* why)
{
    if (depth > kDeepest)
    {
        *why = "its tables are too deep, or one has itself inside";
        return {};
    }
    lua_checkstack(state, 4);
    const auto length = static_cast<lua_Integer>(lua_rawlen(state, index));
    if (length > 0)
    {
        lua_Integer keys = 0;
        for (lua_pushnil(state); lua_next(state, index); lua_pop(state, 1))
            ++keys;
        if (keys != length)
        {
            *why = "a table has both a list and names, or a list with gaps";
            return {};
        }
        Json list = Json::Array();
        for (lua_Integer i = 1; i <= length && why->empty(); ++i)
        {
            lua_rawgeti(state, index, i);
            list.Add(DumpValue(state, lua_gettop(state), depth + 1, why));
            lua_pop(state, 1);
        }
        return list;
    }
    std::map<std::string, Json> members; // by name, so that the same data always gives the same text
    for (lua_pushnil(state); lua_next(state, index); lua_pop(state, 1))
    {
        if (!why->empty())
            continue;
        if (lua_type(state, -2) != LUA_TSTRING)
            *why = "a table has a key that is neither a name nor part of a list; tostring() makes it a name";
        else
            members.emplace(lua_tostring(state, -2), DumpValue(state, lua_gettop(state), depth + 1, why));
    }
    Json object = Json::Object();
    for (auto& [key, value] : members)
        object.Set(key, std::move(value));
    return object;
}

Json DumpValue(lua_State* state, int index, int depth, std::string* why)
{
    switch (lua_type(state, index))
    {
    case LUA_TBOOLEAN:
        return Json::Bool(lua_toboolean(state, index) != 0);
    case LUA_TNUMBER:
        return DumpNumber(state, index, why);
    case LUA_TSTRING:
    {
        size_t length = 0;
        const char* const text = lua_tolstring(state, index, &length);
        return Json::String({text, length});
    }
    case LUA_TTABLE:
        return DumpTable(state, index, depth, why);
    default:
        *why = std::string("it has a ") + luaL_typename(state, index) + ", and only numbers, texts, true, false and tables can be";
        return {};
    }
}

bool IsVector(const Json& object)
{
    if (object.Count() != 3)
        return false;
    for (const char* const name : {"x", "y", "z"})
    {
        const Json* const value = object.Find(name);
        if (!value || value->GetKind() != Json::Kind::Number)
            return false;
    }
    return true;
}

void PushValue(lua_State* state, const Json& value)
{
    lua_checkstack(state, 4);
    switch (value.GetKind())
    {
    case Json::Kind::Null:
        lua_pushnil(state);
        break;
    case Json::Kind::Bool:
    {
        bool isTrue = false;
        value.GetBool(&isTrue);
        lua_pushboolean(state, isTrue);
        break;
    }
    case Json::Kind::Number:
        if (!lua_stringtonumber(state, value.Text().c_str()))
            lua_pushinteger(state, 0);
        break;
    case Json::Kind::String:
        PushText(state, value.Text());
        break;
    case Json::Kind::Array:
        lua_createtable(state, static_cast<int>(value.Count()), 0);
        for (size_t i = 0; i < value.Count(); ++i)
        {
            PushValue(state, value.At(i));
            lua_rawseti(state, -2, static_cast<lua_Integer>(i) + 1);
        }
        break;
    case Json::Kind::Object:
        lua_createtable(state, 0, static_cast<int>(value.Count()));
        for (size_t i = 0; i < value.Count(); ++i)
        {
            PushText(state, value.KeyAt(i));
            PushValue(state, value.ValueAt(i));
            lua_rawset(state, -3);
        }
        if (IsVector(value))
        {
            lua_getfield(state, LUA_REGISTRYINDEX, "denut.vec");
            lua_setmetatable(state, -2);
        }
        break;
    }
}
} // namespace

bool IsEmptyTable(lua_State* state, int index)
{
    index = lua_absindex(state, index);
    lua_pushnil(state);
    if (!lua_next(state, index))
        return true;
    lua_pop(state, 2);
    return false;
}

bool DumpData(lua_State* state, int index, std::string* out, std::string* why)
{
    if (!lua_istable(state, index))
    {
        *why = "it isn't a table any more";
        return false;
    }
    const Json file = DumpTable(state, lua_absindex(state, index), 0, why);
    if (!why->empty())
        return false;
    *out = file.Dump();
    return true;
}

bool PushData(lua_State* state, const std::string& text, std::string* why)
{
    Json file;
    if (!Json::Parse(text, &file, why))
        return false;
    if (file.GetKind() != Json::Kind::Object && file.GetKind() != Json::Kind::Array)
    {
        *why = "it isn't a table";
        return false;
    }
    PushValue(state, file);
    return true;
}
} // namespace scripting
