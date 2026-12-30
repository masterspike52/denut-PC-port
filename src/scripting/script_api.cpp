#include <chrono>
#include <cstring>
#include <string>

#include "game/entity.h"
#include "game/worlds.h"
#include "scripting/script_draw.h"
#include "scripting/script_game.h"
#include "scripting/script_log.h"
#include "scripting/script_lua.h"
#include "scripting/script_mod.h"

// What scripts find when they start: Lua's own libraries without those that reach the computer, the denut table, vec.
namespace scripting
{
namespace
{
constexpr const char* kHandleKind = "denut.handle";

constexpr const char* kPrelude = R"lua(
local vec = {}
vec.__index = vec
vec.__name = "vec"

local sqrt, type = math.sqrt, type
local function new(x, y, z)
    return setmetatable({x = x, y = y, z = z}, vec)
end

function vec.__add(a, b) return new(a.x + b.x, a.y + b.y, a.z + b.z) end
function vec.__sub(a, b) return new(a.x - b.x, a.y - b.y, a.z - b.z) end
function vec.__unm(a) return new(-a.x, -a.y, -a.z) end
function vec.__eq(a, b) return a.x == b.x and a.y == b.y and a.z == b.z end
function vec.__len(a) return a:length() end
function vec.__mul(a, b)
    if type(a) == "number" then return new(a * b.x, a * b.y, a * b.z) end
    if type(b) == "number" then return new(a.x * b, a.y * b, a.z * b) end
    return new(a.x * b.x, a.y * b.y, a.z * b.z)
end
function vec.__div(a, b) return new(a.x / b, a.y / b, a.z / b) end
function vec.__tostring(a) return ("(%.2f, %.2f, %.2f)"):format(a.x, a.y, a.z) end

function vec:length() return sqrt(self.x * self.x + self.y * self.y + self.z * self.z) end
function vec:unit()
    local length = self:length()
    if length == 0 then return new(0, 0, 0) end
    return self / length
end
function vec:dot(b) return self.x * b.x + self.y * b.y + self.z * b.z end
function vec:cross(b)
    return new(self.y * b.z - self.z * b.y, self.z * b.x - self.x * b.z, self.x * b.y - self.y * b.x)
end
function vec:distance(b) return (self - b):length() end
function vec:lerp(b, t) return self + (b - self) * t end

return setmetatable(vec, {__call = function(_, x, y, z) return new(x or 0, y or 0, z or 0) end})
)lua";

// The denut table's own functions

Event CheckEvent(lua_State* state, int index)
{
    const char* const name = luaL_checkstring(state, index);
    for (size_t i = 0; i < std::size(kEventNames); ++i)
    {
        if (!std::strcmp(kEventNames[i], name))
            return static_cast<Event>(i);
    }
    luaL_error(state, "there is no event '%s'", name);
    return Event::Count;
}

int PushHandle(lua_State* state, uint32_t id)
{
    *static_cast<uint32_t*>(lua_newuserdatauv(state, sizeof(uint32_t), 0)) = id;
    luaL_setmetatable(state, kHandleKind);
    return 1;
}

uint32_t CheckHandle(lua_State* state)
{
    return *static_cast<uint32_t*>(luaL_checkudata(state, 1, kHandleKind));
}

int TakeFunction(lua_State* state, int index)
{
    luaL_checktype(state, index, LUA_TFUNCTION);
    lua_pushvalue(state, index);
    return luaL_ref(state, LUA_REGISTRYINDEX);
}

int On(lua_State* state)
{
    const Event event = CheckEvent(state, 1);
    const int function = TakeFunction(state, 2);
    return PushHandle(state, ScriptMod::Of(state).Listen(event, function));
}

template <bool kRepeats>
int StartTimer(lua_State* state)
{
    const float seconds = CheckFloat(state, 1);
    const int function = TakeFunction(state, 2);
    return PushHandle(state, ScriptMod::Of(state).StartTimer(seconds, kRepeats, function));
}

int Wait(lua_State* state)
{
    const float seconds = lua_isnoneornil(state, 1) ? 0.0f : CheckFloat(state, 1);
    ScriptMod& mod = ScriptMod::Of(state);
    if (!mod.IsOwnThread(state) || !lua_isyieldable(state))
        return luaL_error(state, "denut.wait works neither in a coroutine of your own nor in a file while it's required");
    mod.WaitFor(seconds);
    return lua_yield(state, 0);
}

int NotifyPlayer(lua_State* state)
{
    constexpr float kUsual = 4.0f;
    const float seconds = lua_isnoneornil(state, 2) ? kUsual : CheckFloat(state, 2);
    size_t length = 0;
    const char* const text = luaL_tolstring(state, 1, &length);
    Notify({text, length}, seconds);
    return 0;
}

int ReadFile(lua_State* state)
{
    const std::optional<std::string> text = ScriptMod::Of(state).ReadScriptFile(CheckText(state, 1));
    if (!text)
        return 0;
    PushText(state, *text);
    return 1;
}

int Print(lua_State* state)
{
    std::string line;
    for (int i = 1, count = lua_gettop(state); i <= count; ++i)
    {
        size_t length = 0;
        const char* const text = luaL_tolstring(state, i, &length);
        line.append(i > 1 ? "\t" : "").append(text, length);
        lua_pop(state, 1);
    }
    Log(ScriptMod::Of(state).Name(), line);
    return 0;
}

int EndHandle(lua_State* state)
{
    ScriptMod::Of(state).Off(CheckHandle(state));
    return 0;
}

int IsHandleActive(lua_State* state)
{
    lua_pushboolean(state, ScriptMod::Of(state).IsOn(CheckHandle(state)));
    return 1;
}

int GetPlayer(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    PushObject(state, world ? world->players[0].entity : nullptr);
    return 1;
}

int GetVehicle(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    const Entity* const player = world ? world->players[0].entity : nullptr;
    PushObject(state, player ? player->ride : nullptr);
    return 1;
}

int GetTime(lua_State* state)
{
    lua_pushnumber(state, ScriptMod::Of(state).Time());
    return 1;
}

int GetMod(lua_State* state)
{
    PushText(state, ScriptMod::Of(state).Name());
    return 1;
}

constexpr Property kProperties[] = {
    {"player", GetPlayer, nullptr}, {"vehicle", GetVehicle, nullptr}, {"time", GetTime, nullptr}, {"mod", GetMod, nullptr}, {},
};
constexpr luaL_Reg kFunctions[] = {
    {"on", On},     {"after", StartTimer<false>}, {"every", StartTimer<true>}, {"wait", Wait}, {"notify", NotifyPlayer},
    {"read", ReadFile}, {nullptr, nullptr},
};
constexpr Property kNoProperties[] = {{}};
constexpr luaL_Reg kHandleFunctions[] = {{"off", EndHandle}, {"active", IsHandleActive}, {nullptr, nullptr}};

// In place of Lua's own

// Only from texts: Lua doesn't check compiled code, which could then do anything at all.
int Load(lua_State* state)
{
    const std::string_view text = CheckText(state, 1);
    const char* const name = luaL_optstring(state, 2, "=(load)");
    const bool hasEnvironment = !lua_isnone(state, 4);
    if (luaL_loadbufferx(state, text.data(), text.size(), name, "t") != LUA_OK)
    {
        lua_pushnil(state);
        lua_insert(state, -2);
        return 2;
    }
    if (hasEnvironment)
    {
        lua_pushvalue(state, 4);
        if (!lua_setupvalue(state, -2, 1))
            lua_pop(state, 1);
    }
    return 1;
}

int Require(lua_State* state)
{
    const std::string name = luaL_checkstring(state, 1);
    lua_settop(state, 1);
    lua_getfield(state, LUA_REGISTRYINDEX, "denut.loaded");
    if (lua_getfield(state, 2, name.c_str()) != LUA_TNIL)
        return 1;
    std::string file = name;
    for (char& letter : file)
        letter = letter == '.' ? '/' : letter;
    file += ".lua";
    const std::optional<std::string> text = ScriptMod::Of(state).ReadScriptFile(file);
    if (!text)
        return luaL_error(state, "there is no '%s' in the mod's scripts folder", file.c_str());
    if (luaL_loadbufferx(state, text->data(), text->size(), ("@" + file).c_str(), "t") != LUA_OK)
        return lua_error(state);
    lua_pushstring(state, name.c_str());
    lua_call(state, 1, 1);
    if (lua_isnil(state, -1))
    {
        lua_pop(state, 1);
        lua_pushboolean(state, 1);
    }
    lua_pushvalue(state, -1);
    lua_setfield(state, 2, name.c_str());
    return 1;
}

int Clock(lua_State* state)
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    lua_pushnumber(state, std::chrono::duration<double>(now).count());
    return 1;
}

int Time(lua_State* state)
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    lua_pushinteger(state, std::chrono::duration_cast<std::chrono::seconds>(now).count());
    return 1;
}

void OpenLibraries(lua_State* state)
{
    constexpr luaL_Reg kLibraries[] = {
        {LUA_GNAME, luaopen_base},       {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
        {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}, {LUA_COLIBNAME, luaopen_coroutine},
    };
    for (const luaL_Reg& library : kLibraries)
    {
        luaL_requiref(state, library.name, library.func, 1);
        lua_pop(state, 1);
    }
    for (const char* const name : {"dofile", "loadfile"})
    {
        lua_pushnil(state);
        lua_setglobal(state, name);
    }
    lua_register(state, "load", Load);
    lua_register(state, "print", Print);
    lua_register(state, "require", Require);
    lua_newtable(state);
    lua_setfield(state, LUA_REGISTRYINDEX, "denut.loaded");
    lua_createtable(state, 0, 2);
    lua_pushcfunction(state, Clock);
    lua_setfield(state, -2, "clock");
    lua_pushcfunction(state, Time);
    lua_setfield(state, -2, "time");
    lua_setglobal(state, "os");
}
} // namespace

void OpenApi(lua_State* state)
{
    OpenLibraries(state);

    luaL_loadbufferx(state, kPrelude, std::strlen(kPrelude), "=vec", "t");
    lua_call(state, 0, 1);
    lua_pushvalue(state, -1);
    lua_setfield(state, LUA_REGISTRYINDEX, "denut.vec");
    lua_setglobal(state, "vec");

    luaL_newmetatable(state, kHandleKind);
    SetProperties(state, kNoProperties, kHandleFunctions, "this");
    lua_pop(state, 1);
    OpenObjects(state);

    PushSpace(state, kProperties, kFunctions, "denut");
    struct Space
    {
        const char* name;
        void (*open)(lua_State* state);
    };
    constexpr Space kSpaces[] = {
        {"world", OpenWorld}, {"save", OpenSave}, {"camera", OpenCamera}, {"sound", OpenSound},
        {"pad", OpenPad},     {"keys", OpenKeys}, {"draw", OpenDrawing},
    };
    for (const Space& space : kSpaces)
    {
        lua_pushstring(state, space.name);
        space.open(state);
        lua_rawset(state, -3);
    }
    lua_pushvalue(state, -1);
    lua_setfield(state, LUA_REGISTRYINDEX, "denut.api");
    lua_setglobal(state, "denut");
}
} // namespace scripting
