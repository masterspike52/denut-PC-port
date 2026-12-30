#include "scripting/script_mod.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <utility>

#include "assets/mods.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "scripting/script_data.h"
#include "scripting/script_log.h"
#include "scripting/script_lua.h"

namespace scripting
{
const char* const kEventNames[static_cast<size_t>(Event::Count)] = {
    "update",  "draw",     "world_enter",   "world_leave",   "spawn", "remove",  "damage", "wrecked",
    "defeated", "enter_vehicle", "leave_vehicle", "flag",  "counter", "button", "key",     "stop",
};

namespace
{
using SteadyClock = std::chrono::steady_clock;

constexpr size_t kMostMemory = 256u << 20;
constexpr auto kLongestCall = std::chrono::seconds(3);
constexpr int kCountedInstructions = 100000; // between looks at the time

// What each mod's data was last, as its file may still be waiting for the disk when the scripts start again.
std::unordered_map<std::string, std::string> s_lastData;

// Only plain names below the scripts folder, whatever system the mod was made on.
bool IsPlainPath(std::string_view file)
{
    if (file.empty())
        return false;
    size_t start = 0;
    while (start <= file.size())
    {
        const size_t end = std::min(file.find('/', start), file.size());
        const std::string_view part = file.substr(start, end - start);
        if (part.empty() || part == "." || part == ".." || part.find_first_of(std::string_view("\\:\0", 3)) != part.npos)
            return false;
        start = end + 1;
    }
    return true;
}
} // namespace

ScriptMod::ScriptMod(std::string name_, std::filesystem::path scripts)
    : name(std::move(name_)), folder(std::move(scripts))
{
}

ScriptMod::~ScriptMod()
{
    hasStopped = true;
    deadline = SteadyClock::now() + kLongestCall;
    if (state)
        lua_close(state);
}

ScriptMod& ScriptMod::Of(lua_State* state)
{
    return **static_cast<ScriptMod**>(lua_getextraspace(state));
}

void* ScriptMod::Allocate(void* own, void* block, size_t oldSize, size_t newSize)
{
    auto& mod = *static_cast<ScriptMod*>(own);
    if (!block)
        oldSize = 0; // it's the kind of thing to be made then
    if (!newSize)
    {
        std::free(block);
        mod.memory -= oldSize;
        return nullptr;
    }
    if (mod.isLimited && newSize > oldSize && mod.memory + (newSize - oldSize) > kMostMemory)
        return nullptr;
    void* const moved = std::realloc(block, newSize);
    if (moved)
        mod.memory += newSize - oldSize;
    return moved;
}

// From then on every instruction ends in the error, so that a script which catches it can't go on either.
void ScriptMod::OnCount(lua_State* thread, lua_Debug*)
{
    ScriptMod& mod = Of(thread);
    if (SteadyClock::now() < mod.deadline)
        return;
    mod.isRunaway = true;
    lua_sethook(thread, OnCount, LUA_MASKCOUNT, 1);
    luaL_error(thread, "a script ran for 3 seconds without an end, so this mod was stopped");
}

void ScriptMod::Open()
{
    state = lua_newstate(Allocate, this);
    *static_cast<ScriptMod**>(lua_getextraspace(state)) = this; // every coroutine's is a copy of this one's
    lua_sethook(state, OnCount, LUA_MASKCOUNT, kCountedInstructions);
    deadline = SteadyClock::now() + kLongestCall;
    OpenApi(state);
    LoadData();
}

void ScriptMod::Start()
{
    Open();
    const std::optional<std::string> text = ReadScriptFile(assets::kMainScript);
    const Worker worker = TakeWorker();
    if (!text)
    {
        NoteError("main.lua can't be read");
        hasStopped = true;
        return;
    }
    if (luaL_loadbufferx(worker.thread, text->data(), text->size(), "@main.lua", "t") != LUA_OK)
    {
        TakeError(worker.thread);
        EndWorker(worker);
    }
    else
    {
        Resume(worker, 0, {});
    }
    if (hasFailed)
        hasStopped = true;
}

void ScriptMod::Stop()
{
    Emit(Event::Stop);
    SaveData();
    hasStopped = true;
}

void ScriptMod::Update(double seconds)
{
    if (hasStopped)
        return;
    Sweep();
    if (seconds <= 0.0)
        return;
    clock += seconds;
    for (size_t i = 0, count = waiting.size(); i < count && !hasStopped;)
    {
        if (waiting[i].due > clock)
        {
            ++i;
            continue;
        }
        const Worker worker = waiting[i].worker;
        waiting.erase(waiting.begin() + static_cast<ptrdiff_t>(i));
        --count;
        Resume(worker, 0, {});
    }
    for (size_t i = 0, count = timers.size(); i < count && !hasStopped; ++i)
    {
        Timer& timer = timers[i];
        if (!timer.isOn || timer.due > clock)
            continue;
        if (timer.every > 0.0)
            timer.due = std::max(timer.due + timer.every, clock); // one that's behind doesn't catch up all at once
        else
            timer.isOn = false;
        Call(timer.function, {}, {});
    }
}

void ScriptMod::Emit(Event event, const Arguments& push, const Results& take)
{
    for (size_t i = 0, count = listeners.size(); i < count && !hasStopped && Listens(event); ++i)
    {
        const Listener listener = listeners[i];
        if (listener.isOn && listener.event == event)
            Call(listener.function, push, take);
    }
}

void ScriptMod::Queue(Event event, const Arguments& push)
{
    constexpr size_t kMostQueued = 20000; // while a world loads, nothing takes them
    if (hasStopped || !Listens(event) || queue.size() >= kMostQueued)
        return;
    const bool wasLimited = std::exchange(isLimited, false);
    lua_newtable(state);
    const int table = lua_gettop(state);
    const int count = push(state);
    for (int i = count; i > 0; --i)
        lua_rawseti(state, table, i);
    queue.push_back({event, luaL_ref(state, LUA_REGISTRYINDEX), count});
    isLimited = wasLimited;
}

void ScriptMod::DeliverQueued()
{
    const std::vector<Queued> now = std::exchange(queue, {});
    for (const Queued& queued : now)
    {
        const auto push = [&](lua_State* thread)
        {
            lua_rawgeti(thread, LUA_REGISTRYINDEX, queued.arguments);
            const int table = lua_gettop(thread);
            for (int i = 1; i <= queued.count; ++i)
                lua_rawgeti(thread, table, i);
            lua_remove(thread, table);
            return queued.count;
        };
        Emit(queued.event, push);
        luaL_unref(state, LUA_REGISTRYINDEX, queued.arguments);
    }
}

ScriptMod::Worker ScriptMod::TakeWorker()
{
    if (!idle.empty())
    {
        const Worker worker = idle.back();
        idle.pop_back();
        return worker;
    }
    lua_State* const thread = lua_newthread(state);
    return {thread, luaL_ref(state, LUA_REGISTRYINDEX)};
}

void ScriptMod::EndWorker(const Worker& worker)
{
    lua_closethread(worker.thread, state);
    luaL_unref(state, LUA_REGISTRYINDEX, worker.reference);
}

void ScriptMod::Call(int function, const Arguments& push, const Results& take)
{
    const bool wasLimited = std::exchange(isLimited, false);
    const Worker worker = TakeWorker();
    lua_rawgeti(worker.thread, LUA_REGISTRYINDEX, function);
    const int count = push ? push(worker.thread) : 0;
    Resume(worker, count, take);
    isLimited = wasLimited;
}

void ScriptMod::Resume(Worker worker, int arguments, const Results& take)
{
    lua_State* const caller = running;
    if (!caller)
        deadline = SteadyClock::now() + kLongestCall;
    const bool wasLimited = std::exchange(isLimited, true);
    running = worker.thread;
    waitTime = 0.0;
    int count = 0;
    const int status = lua_resume(worker.thread, caller ? caller : state, arguments, &count);
    running = caller;
    isLimited = false;
    if (status == LUA_YIELD)
    {
        lua_pop(worker.thread, count);
        waiting.push_back({worker, clock + waitTime});
    }
    else if (status == LUA_OK)
    {
        if (take)
            take(worker.thread, count);
        lua_settop(worker.thread, 0);
        idle.push_back(worker);
    }
    else
    {
        TakeError(worker.thread);
        EndWorker(worker);
    }
    isLimited = wasLimited;
    if (isRunaway)
        hasStopped = true;
}

void ScriptMod::TakeError(lua_State* thread)
{
    const char* message = lua_gettop(thread) > 0 ? lua_tostring(thread, -1) : nullptr;
    luaL_traceback(state, thread, message ? message : "an error without a text", 0);
    NoteError(lua_tostring(state, -1));
    lua_pop(state, 1);
}

void ScriptMod::NoteError(std::string text)
{
    constexpr size_t kMostErrors = 200;
    hasFailed = true;
    if (errors.size() >= kMostErrors || !errors.insert(text).second)
        return;
    Log(name, "ERROR: " + text);
    Notify(name + ": " + text.substr(0, text.find('\n')), 10.0f);
}

uint32_t ScriptMod::Listen(Event event, int function)
{
    listeners.push_back({++lastId, event, function, true});
    ++listenerCounts[static_cast<size_t>(event)];
    return lastId;
}

uint32_t ScriptMod::StartTimer(double seconds, bool repeats, int function)
{
    constexpr double kShortest = 1e-6; // so that 0 means every update
    seconds = std::max(seconds, 0.0);
    timers.push_back({++lastId, clock + seconds, repeats ? std::max(seconds, kShortest) : 0.0, function, true});
    return lastId;
}

void ScriptMod::Off(uint32_t id)
{
    for (Listener& listener : listeners)
    {
        if (listener.id == id && listener.isOn)
        {
            listener.isOn = false;
            --listenerCounts[static_cast<size_t>(listener.event)];
        }
    }
    for (Timer& timer : timers)
    {
        if (timer.id == id)
            timer.isOn = false;
    }
}

bool ScriptMod::IsOn(uint32_t id) const
{
    for (const Listener& listener : listeners)
    {
        if (listener.id == id)
            return listener.isOn;
    }
    for (const Timer& timer : timers)
    {
        if (timer.id == id)
            return timer.isOn;
    }
    return false;
}

void ScriptMod::Sweep()
{
    const auto isOver = [this](const auto& entry)
    {
        if (!entry.isOn)
            luaL_unref(state, LUA_REGISTRYINDEX, entry.function);
        return !entry.isOn;
    };
    std::erase_if(listeners, isOver);
    std::erase_if(timers, isOver);
}

std::filesystem::path ScriptMod::FileInFolder(std::string_view file) const
{
    if (!IsPlainPath(file))
        return {};
    const std::u8string_view name8(reinterpret_cast<const char8_t*>(file.data()), file.size());
    std::filesystem::path path = folder / std::filesystem::path(name8);
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) ? path : std::filesystem::path();
}

std::optional<std::string> ScriptMod::ReadScriptFile(std::string_view file) const
{
    const std::filesystem::path path = FileInFolder(file);
    if (path.empty())
        return std::nullopt;
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return std::nullopt;
    return std::string(std::istreambuf_iterator<char>(stream), {});
}

std::string ScriptMod::DataPath() const
{
    return platform::UserFolder() + "\\mods\\" + name + ".json";
}

void ScriptMod::LoadData()
{
    if (const auto last = s_lastData.find(name); last != s_lastData.end())
    {
        savedData = last->second;
    }
    else
    {
        std::vector<uint8_t> bytes;
        if (platform::ReadWholeFile(DataPath(), &bytes))
            savedData.assign(bytes.begin(), bytes.end());
    }
    lua_getfield(state, LUA_REGISTRYINDEX, "denut.api");
    std::string why;
    if (savedData.empty())
    {
        lua_newtable(state);
    }
    else if (!PushData(state, savedData, &why))
    {
        dataFailed = true;
        lua_newtable(state);
        NoteError("user\\mods\\" + name + ".json can't be read (" + why +
                  "), so denut.data isn't kept until that file is mended or deleted");
        hasFailed = false; // the scripts themselves can still start
    }
    lua_pushstring(state, "data");
    lua_insert(state, -2);
    lua_rawset(state, -3);
    lua_pop(state, 1);
}

void ScriptMod::SaveData()
{
    if (dataFailed || hasStopped)
        return;
    lua_getfield(state, LUA_REGISTRYINDEX, "denut.api");
    lua_pushstring(state, "data");
    lua_rawget(state, -2);
    std::string text;
    std::string why;
    const bool isEmpty = lua_isnil(state, -1) || (lua_istable(state, -1) && IsEmptyTable(state, -1));
    const bool isKept = isEmpty || DumpData(state, -1, &text, &why);
    lua_pop(state, 2);
    if (!isKept)
    {
        NoteError("denut.data can't be kept: " + why);
        return;
    }
    if (isEmpty && savedData.empty())
        return;
    if (isEmpty)
        text = "{}";
    if (text == savedData)
        return;
    savedData = text;
    s_lastData[name] = text;
    platform::DoOnDiskThread(
        [path = DataPath(), text = std::move(text)]
        {
            platform::MakeFolder(platform::UserFolder() + "\\mods");
            platform::WriteWholeFile(path, text.data(), text.size());
        });
}
} // namespace scripting
