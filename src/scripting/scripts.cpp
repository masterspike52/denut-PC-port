#include "scripting/scripts.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "assets/content.h"
#include "assets/mods.h"
#include "core/frame_timer.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/worlds.h"
#include "scripting/script_draw.h"
#include "scripting/script_game.h"
#include "scripting/script_log.h"
#include "scripting/script_lua.h"
#include "scripting/script_mod.h"

namespace scripting
{
bool g_hasScripts;
bool g_isMidStep;

namespace
{
struct Entry
{
    std::string name;
    std::filesystem::path scripts;
    bool isWanted = false;
    bool knowsWorld = false; // it has been told of the world
    std::unique_ptr<ScriptMod> mod;
    std::atomic<uint64_t> stamp{0}; // of the files as they are, from the watcher; 0 for not known yet
    uint64_t usedStamp = 0;
};

// Never freed, as the watcher runs until the very end.
std::vector<std::unique_ptr<Entry>>& Entries()
{
    static auto* const entries = new std::vector<std::unique_ptr<Entry>>;
    return *entries;
}

std::thread::id s_gameThread;
GameWorld* s_world; // the one scripts know of
uint32_t s_worldId;
float s_worldTime;
Entity* s_ride;
bool s_hasLostRide; // it was destroyed
std::vector<int32_t> s_counters;
std::chrono::steady_clock::time_point s_nextSave;

std::mutex s_destroyedLock;
std::vector<Entity*> s_destroyed; // on other threads than the game's
std::atomic<bool> s_hasDestroyed;
std::atomic<bool> s_haveRun;

bool IsOnGameThread()
{
    return std::this_thread::get_id() == s_gameThread;
}

template <typename Do>
void ForEachMod(const Do& act)
{
    for (const std::unique_ptr<Entry>& entry : Entries())
    {
        if (entry->mod)
            act(*entry->mod);
    }
}

uint64_t StampOf(const std::filesystem::path& folder)
{
    uint64_t stamp = 14695981039346656037ull;
    const auto mix = [&](uint64_t value) { stamp = (stamp ^ value) * 1099511628211ull; };
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator file(folder, error), end; !error && file != end; file.increment(error))
    {
        std::error_code ignored;
        if (!file->is_regular_file(ignored))
            continue;
        mix(static_cast<uint64_t>(file->last_write_time(ignored).time_since_epoch().count()));
        mix(file->file_size(ignored));
    }
    return stamp | 1;
}

// Tells of a change once the files have stayed the same for a moment, as editors write in several steps.
void WatchScripts()
{
    std::vector<uint64_t> last(Entries().size());
    for (;;)
    {
        for (size_t i = 0; i < last.size(); ++i)
        {
            Entry& entry = *Entries()[i];
            const uint64_t now = StampOf(entry.scripts);
            if (now == last[i])
                entry.stamp = now;
            last[i] = now;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}

// The first mistake that keeps one of the scripts from being read, or nothing.
std::string FindMistake(const std::filesystem::path& folder)
{
    std::string mistake;
    lua_State* const state = luaL_newstate();
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator file(folder, error), end; !error && file != end; file.increment(error))
    {
        if (file->path().extension() != ".lua")
            continue;
        std::ifstream stream(file->path(), std::ios::binary);
        const std::string text(std::istreambuf_iterator<char>(stream), {});
        const std::string name = "@" + file->path().lexically_relative(folder).generic_string();
        if (luaL_loadbufferx(state, text.data(), text.size(), name.c_str(), "t") != LUA_OK && mistake.empty())
            mistake = lua_tostring(state, -1);
        lua_settop(state, 0);
    }
    lua_close(state);
    return mistake;
}

void StopMod(Entry& entry)
{
    entry.mod->Stop();
    entry.mod.reset();
    entry.knowsWorld = false;
}

void StartMod(Entry& entry)
{
    s_haveRun = true;
    entry.usedStamp = entry.stamp;
    entry.mod = std::make_unique<ScriptMod>(entry.name, entry.scripts);
    entry.mod->Start();
}

void FollowFiles(Entry& entry)
{
    const uint64_t stamp = entry.stamp;
    if (stamp == entry.usedStamp)
        return;
    const bool isFirst = entry.usedStamp == 0;
    entry.usedStamp = stamp;
    if (isFirst)
        return;
    if (const std::string mistake = FindMistake(entry.scripts); !mistake.empty())
    {
        entry.mod->NoteError(mistake); // what runs goes on as it was
        return;
    }
    StopMod(entry);
    StartMod(entry);
    if (!entry.mod->HasFailed())
        Notify(entry.name + ": scripts loaded again");
}

void ForgetDestroyedElsewhere()
{
    if (!s_hasDestroyed.exchange(false))
        return;
    const std::lock_guard lock(s_destroyedLock);
    for (Entity* const entity : s_destroyed)
        ForEachMod([&](ScriptMod& mod) { ForgetObject(mod, entity); });
    s_destroyed.clear();
}

// Gives how long the world has moved on by.
double FollowWorld()
{
    GameWorld* const world = UsableWorld();
    const bool isSame = world && world == s_world && world->assetId == s_worldId && world->clock.time >= s_worldTime;
    if (s_world && !isSame)
    {
        const std::string name = assets::Content_NameOf(s_worldId);
        for (const std::unique_ptr<Entry>& entry : Entries())
        {
            if (entry->mod && entry->knowsWorld)
            {
                entry->mod->Emit(Event::WorldLeave, [&](lua_State* state) { return PushText(state, name), 1; });
                entry->mod->SaveData();
            }
            entry->knowsWorld = false;
        }
        s_world = nullptr;
        s_ride = nullptr;
        s_hasLostRide = false;
    }
    if (!world)
        return g_frameTime;
    constexpr int32_t kPlaying = 1;
    constexpr double kLongest = 0.25;
    if (!s_world)
    {
        if (world->state != kPlaying || !world->players[0].entity) // the title screen is a world without a player
            return g_frameTime;
        s_world = world;
        s_worldId = world->assetId;
        s_worldTime = world->clock.time;
    }
    const double passed = world->clock.time - s_worldTime;
    s_worldTime = world->clock.time;
    return std::min(passed, kLongest);
}

void TellOfWorld(Entry& entry)
{
    if (!s_world || entry.knowsWorld)
        return;
    entry.knowsWorld = true;
    const std::string name = assets::Content_NameOf(s_worldId);
    entry.mod->Emit(Event::WorldEnter, [&](lua_State* state) { return PushText(state, name), 1; });
}

void TellOfInput()
{
    constexpr int32_t kMost = 32;
    const char* names[kMost];
    const auto tell = [&](Event event, int32_t count)
    {
        for (int32_t i = 0; i < count; ++i)
            ForEachMod([&](ScriptMod& mod) { mod.Emit(event, [&](lua_State* state) { return lua_pushstring(state, names[i]), 1; }); });
    };
    tell(Event::Button, Input_PressedButtons(names, kMost));
    tell(Event::Key, Input_PressedKeys(names, kMost));
}

void FollowVehicle()
{
    const Entity* const player = s_world ? s_world->players[0].entity : nullptr;
    Entity* const ride = player ? player->ride : nullptr;
    if (ride == s_ride && !s_hasLostRide)
        return;
    Entity* const before = s_ride;
    const bool hadRide = before || s_hasLostRide;
    s_ride = ride;
    s_hasLostRide = false;
    const auto tell = [](Event event, Entity* vehicle)
    {
        ForEachMod([&](ScriptMod& mod)
                   { mod.Emit(event, [&](lua_State* state) { return PushObject(state, vehicle), 1; }); });
    };
    if (hadRide)
        tell(Event::LeaveVehicle, before);
    if (ride)
        tell(Event::EnterVehicle, ride);
}

void FollowCounters()
{
    bool isHeard = false;
    ForEachMod([&](const ScriptMod& mod) { isHeard |= mod.Listens(Event::Counter); });
    // Outside of a world they change all at once, as a save is loaded.
    const Profile* const player = s_world && g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
    if (!isHeard || !player || !player->counters)
    {
        s_counters.clear();
        return;
    }
    const std::vector<int32_t> now(player->counters, player->counters + Counter_Count());
    const std::vector<int32_t> before = std::exchange(s_counters, now);
    if (before.size() != now.size())
        return;
    for (int32_t i = 1; i < Counter_Count(); ++i)
    {
        const int32_t value = now[static_cast<size_t>(i)];
        const int32_t old = before[static_cast<size_t>(i)];
        // The game's own clocks, such as "Timer_ShowdownTown", change all the time.
        if (value == old || std::string_view(Counter_Name(i)).starts_with("Timer_"))
            continue;
        const auto push = [&](lua_State* state)
        {
            lua_pushstring(state, Counter_Name(i));
            lua_pushinteger(state, value);
            lua_pushinteger(state, old);
            return 3;
        };
        ForEachMod([&](ScriptMod& mod) { mod.Emit(Event::Counter, push); });
    }
}

void QueueObject(Event event, Entity* entity)
{
    if (!IsOnGameThread())
        return;
    const auto push = [&](lua_State* state) { return PushObject(state, entity, true), 1; };
    ForEachMod([&](ScriptMod& mod) { mod.Queue(event, push); });
}
} // namespace

void Start()
{
    s_gameThread = std::this_thread::get_id();
    for (const assets::Mod& mod : assets::Content_Mods())
    {
        if (!mod.hasScripts)
            continue;
        auto entry = std::make_unique<Entry>();
        entry->name = mod.name;
        entry->scripts = mod.folder / assets::kScriptsFolder;
        entry->isWanted = mod.isOn;
        Entries().push_back(std::move(entry));
    }
    g_hasScripts = !Entries().empty();
    if (g_hasScripts)
        std::thread(WatchScripts).detach();
}

void SetOn(const assets::Mod& mod, bool isOn)
{
    for (const std::unique_ptr<Entry>& entry : Entries())
    {
        if (entry->name == mod.name)
            entry->isWanted = isOn;
    }
}

bool HasFailed(std::string_view mod)
{
    for (const std::unique_ptr<Entry>& entry : Entries())
    {
        if (entry->name == mod)
            return entry->mod && entry->mod->HasFailed();
    }
    return false;
}

bool HaveRun()
{
    return s_haveRun;
}

void detail::Update()
{
    constexpr auto kSaveEvery = std::chrono::seconds(5);
    ForgetDestroyedElsewhere();
    for (const std::unique_ptr<Entry>& entry : Entries())
    {
        if (entry->mod && !entry->isWanted)
            StopMod(*entry);
        else if (!entry->mod && entry->isWanted)
            StartMod(*entry);
        else if (entry->mod)
            FollowFiles(*entry);
    }
    ForEachMod([](ScriptMod& mod) { mod.drawing.clear(); });
    Input_Take();
    const double seconds = FollowWorld();
    for (const std::unique_ptr<Entry>& entry : Entries())
    {
        if (entry->mod)
            TellOfWorld(*entry);
    }
    ForEachMod([](ScriptMod& mod) { mod.DeliverQueued(); });
    FollowVehicle();
    FollowCounters();
    TellOfInput();
    ForEachMod(
        [&](ScriptMod& mod)
        {
            mod.Update(seconds);
            if (seconds > 0.0)
                mod.Emit(Event::Update, [&](lua_State* state) { return lua_pushnumber(state, seconds), 1; });
            mod.Emit(Event::Draw);
        });
    Camera_Apply();
    const auto now = std::chrono::steady_clock::now();
    if (now >= s_nextSave)
    {
        s_nextSave = now + kSaveEvery;
        ForEachMod([](ScriptMod& mod) { mod.SaveData(); });
    }
    Log_Update();
}

void detail::Draw()
{
    bool hasAny = Notices_Any();
    ForEachMod([&](const ScriptMod& mod) { hasAny |= !mod.drawing.empty(); });
    if (!hasAny)
        return;
    Draw_Begin();
    ForEachMod([](const ScriptMod& mod) { Draw_Run(mod.drawing); });
    Notices_Draw();
    Draw_End();
}

void detail::ObjectCreated(Object* object)
{
    // While a world loads, all that's in it comes at once; scripts find that in denut.world.objects().
    if (s_world && s_world == UsableWorld() && IsKind(object->type, kAvatarType))
        QueueObject(Event::Spawn, reinterpret_cast<Entity*>(object));
}

void detail::ObjectDestroyed(Object* object)
{
    if (!IsKind(object->type, kAvatarType))
        return;
    auto* const entity = reinterpret_cast<Entity*>(object);
    if (!IsOnGameThread())
    {
        const std::lock_guard lock(s_destroyedLock);
        s_destroyed.push_back(entity);
        s_hasDestroyed = true;
        return;
    }
    if (s_world && s_world == UsableWorld())
        QueueObject(Event::Remove, entity);
    if (entity == s_ride)
    {
        s_ride = nullptr;
        s_hasLostRide = true;
    }
    ForEachMod([&](ScriptMod& mod) { ForgetObject(mod, entity); });
}

float detail::Damaged(Entity* entity, float amount)
{
    if (g_ignoresDamage || !s_world || !IsOnGameThread())
        return amount;
    ForgetDestroyedElsewhere();
    const auto push = [&](lua_State* state)
    {
        PushObject(state, entity);
        lua_pushnumber(state, amount);
        return 2;
    };
    const auto take = [&](lua_State* state, int count)
    {
        if (count > 0 && lua_isnumber(state, -count) && std::isfinite(lua_tonumber(state, -count)))
            amount = static_cast<float>(lua_tonumber(state, -count));
    };
    const bool wasMidStep = std::exchange(g_isMidStep, true);
    ForEachMod([&](ScriptMod& mod) { mod.Emit(Event::Damage, push, take); });
    g_isMidStep = wasMidStep;
    return amount;
}

void detail::Wrecked(Entity* vehicle)
{
    QueueObject(Event::Wrecked, vehicle);
}

void detail::Defeated(Entity* actor)
{
    QueueObject(Event::Defeated, actor);
}

void detail::FlagChanged(const Profile* player, int32_t set, uint32_t flag, bool isSet)
{
    const char* const name = Flag_Name(set, flag);
    if (!name || !IsOnGameThread() || !g_session.hasFirstPlayer || player != g_session.players[0])
        return;
    const auto push = [&](lua_State* state)
    {
        lua_pushstring(state, name);
        lua_pushboolean(state, isSet);
        return 2;
    };
    ForEachMod([&](ScriptMod& mod) { mod.Queue(Event::Flag, push); });
}
} // namespace scripting
