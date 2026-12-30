#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "scripting/script_draw.h"

struct Entity;
struct lua_Debug;
struct lua_State;

// One mod's scripts: a Lua state of its own, so that mods can't get in each other's way. Everything here is for the
// game's own thread.
namespace scripting
{
struct ObjectHandle;

// By the order of kEventNames.
enum class Event : uint8_t
{
    Update,
    Draw,
    WorldEnter,
    WorldLeave,
    Spawn,
    Remove,
    Damage,
    Wrecked,
    Defeated,
    EnterVehicle,
    LeaveVehicle,
    Flag,
    Counter,
    Button,
    Key,
    Stop,
    Count,
};
extern const char* const kEventNames[static_cast<size_t>(Event::Count)];

class ScriptMod
{
public:
    using Arguments = std::function<int(lua_State*)>;      // pushes them and gives their number
    using Results = std::function<void(lua_State*, int)>;  // looks at the last so many values on the stack

    ScriptMod(std::string name, std::filesystem::path scripts);
    ~ScriptMod(); // scripts hear of the end by Stop
    ScriptMod(const ScriptMod&) = delete;
    ScriptMod& operator=(const ScriptMod&) = delete;

    void Start(); // runs main.lua
    void Stop(); // tells them, and keeps their data
    void Update(double seconds); // of the world's time: what waits for it goes on
    void DeliverQueued();

    bool Listens(Event event) const { return listenerCounts[static_cast<size_t>(event)] > 0; }
    void Emit(Event event, const Arguments& push = {}, const Results& take = {});
    // The same at the next DeliverQueued, for what happens in the middle of the game's own work.
    void Queue(Event event, const Arguments& push);

    const std::string& Name() const { return name; }
    double Time() const { return clock; }
    bool HasFailed() const { return hasFailed; }   // some error or other
    bool HasStopped() const { return hasStopped; } // for good, as main.lua failed or a script never came to an end

    // For the functions scripts call.
    static ScriptMod& Of(lua_State* state);
    bool IsOwnThread(lua_State* thread) const { return thread == running; }
    void WaitFor(double seconds) { waitTime = seconds; }
    uint32_t Listen(Event event, int function); // both take a reference in the registry, and give a number for Off
    uint32_t StartTimer(double seconds, bool repeats, int function);
    void Off(uint32_t id);
    bool IsOn(uint32_t id) const;
    std::optional<std::string> ReadScriptFile(std::string_view file) const; // only one in its own folder
    std::filesystem::path FileInFolder(std::string_view file) const;        // empty when it isn't there
    void NoteError(std::string text);
    void SaveData();
    // Time spent loading for a script isn't the script's.
    void GiveTime(std::chrono::steady_clock::duration time) { deadline += time; }

    std::unordered_map<Entity*, ObjectHandle*> objects; // those that scripts have a hold of
    DrawList drawing;

private:
    struct Worker // a coroutine that functions are called in, so that they can wait
    {
        lua_State* thread;
        int reference;
    };
    struct Listener
    {
        uint32_t id;
        Event event;
        int function;
        bool isOn;
    };
    struct Timer
    {
        uint32_t id;
        double due;
        double every; // 0 for once
        int function;
        bool isOn;
    };
    struct Waiting
    {
        Worker worker;
        double due;
    };
    struct Queued
    {
        Event event;
        int arguments; // a table of them, in the registry
        int count;
    };

    static void* Allocate(void* own, void* block, size_t oldSize, size_t newSize);
    static void OnCount(lua_State* thread, lua_Debug* record);

    void Open();
    void LoadData();
    Worker TakeWorker();
    void Call(int function, const Arguments& push, const Results& take);
    void Resume(Worker worker, int arguments, const Results& take);
    void EndWorker(const Worker& worker);
    void TakeError(lua_State* thread);
    void Sweep(); // forgets the listeners and timers that are off
    std::string DataPath() const;

    const std::string name;
    const std::filesystem::path folder;
    lua_State* state = nullptr;
    lua_State* running = nullptr; // the innermost worker at work
    size_t memory = 0;
    bool isLimited = false; // only while scripts run, as there's nobody to take the error elsewhere
    bool isRunaway = false;
    bool hasFailed = false;
    bool hasStopped = false;
    std::chrono::steady_clock::time_point deadline;
    double clock = 0.0;
    double waitTime = 0.0;
    uint32_t lastId = 0;
    std::array<int32_t, static_cast<size_t>(Event::Count)> listenerCounts{};
    std::vector<Listener> listeners;
    std::vector<Timer> timers;
    std::vector<Waiting> waiting;
    std::vector<Worker> idle;
    std::vector<Queued> queue;
    std::unordered_set<std::string> errors; // each is told once
    std::string savedData;
    bool dataFailed = false;
};

// Registers the denut table and the rest; in script_api.cpp.
void OpenApi(lua_State* state);
} // namespace scripting
