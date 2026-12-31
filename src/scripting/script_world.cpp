#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <string>
#include <utility>

#include "assets/content.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/installed_database.h"
#include "game/achievements.h"
#include "game/audio_main.h"
#include "game/avatar_projectile.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/game_flag_names.h"
#include "game/game_state.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/session.h"
#include "game/vehicle_spawn.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "scripting/script_game.h"
#include "scripting/script_lua.h"
#include "scripting/script_mod.h"

namespace scripting
{
namespace
{
constexpr float kDegrees = 57.2957795f;
constexpr int32_t kPlaying = 1; // GameWorld::state

// What the game loads for a script doesn't count as the script's own time.
class LoadingTime
{
public:
    explicit LoadingTime(lua_State* state) : mod(ScriptMod::Of(state)) {}
    ~LoadingTime() { mod.GiveTime(std::chrono::steady_clock::now() - start); }

private:
    ScriptMod& mod;
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};

GameWorld* NeedWorld(lua_State* state)
{
    GameWorld* const world = UsableWorld();
    if (!world)
        luaL_error(state, "there is no world yet; wait for the event 'world_enter'");
    return world;
}

float DistanceSquared(const Vec4& a, const Vec4& b)
{
    const Vec4 way{a.x - b.x, a.y - b.y, a.z - b.z, 0.0f};
    return way.x * way.x + way.y * way.y + way.z * way.z;
}

// denut.world

int WorldName(lua_State* state)
{
    if (const GameWorld* const world = UsableWorld())
        PushText(state, assets::Content_NameOf(world->assetId));
    else
        lua_pushnil(state);
    return 1;
}

int WorldNumber(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    if (!world)
        return 0;
    lua_pushinteger(state, world->levelNumber);
    return 1;
}

int WorldTime(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    lua_pushnumber(state, world ? world->clock.time : 0.0);
    return 1;
}

int WorldPaused(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    lua_pushboolean(state, world && (world->state != kPlaying || world->clock.stopTime > 0.0f));
    return 1;
}

int WorldGravity(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    lua_pushnumber(state, world ? world->gravityScale : 1.0);
    return 1;
}

int SetWorldGravity(lua_State* state)
{
    constexpr float kStrongest = 20.0f;
    const float scale = std::clamp(CheckFloat(state, 2), -kStrongest, kStrongest);
    GameWorld* const world = NeedWorld(state);
    world->gravityScale = scale;
    world->gravityChanged = 1;
    return 0;
}

int WorldSpeed(lua_State* state)
{
    const GameWorld* const world = UsableWorld();
    lua_pushnumber(state, world ? world->clock.timeScale : 1.0);
    return 1;
}

int SetWorldSpeed(lua_State* state)
{
    constexpr float kSlowest = 0.01f; // or no script would ever hear of the time again
    constexpr float kFastest = 4.0f;
    const float speed = std::clamp(CheckFloat(state, 2), kSlowest, kFastest);
    NeedWorld(state)->clock.timeScale = speed;
    return 0;
}

int32_t CheckClass(lua_State* state, int index)
{
    if (lua_isnoneornil(state, index))
        return kAvatarType;
    const char* const name = luaL_checkstring(state, index);
    const int32_t type = ObjectTypes_Find(name);
    if (!type)
        luaL_error(state, "the game has no class '%s'", name);
    return type;
}

template <typename Take>
void ForEachObject(const GameWorld* world, int32_t kind, const Take& take)
{
    const auto* const end = reinterpret_cast<const WorldObjectEntry*>(world->objects.end);
    for (auto* entry = reinterpret_cast<const WorldObjectEntry*>(world->objects.data); entry < end; ++entry)
    {
        auto* const entity = reinterpret_cast<Entity*>(entry->object);
        if (entity && !entity->removalLink.prev && IsKind(entity->type, kind) && IsKind(entity->type, kAvatarType))
            take(entity);
    }
}

int Objects(lua_State* state)
{
    const int32_t kind = CheckClass(state, 1);
    lua_newtable(state);
    const int list = lua_gettop(state);
    lua_Integer count = 0;
    if (const GameWorld* const world = UsableWorld())
    {
        ForEachObject(world, kind,
                      [&](Entity* entity)
                      {
                          PushObject(state, entity);
                          lua_rawseti(state, list, ++count);
                      });
    }
    return 1;
}

int Nearest(lua_State* state)
{
    const Vec4 place = CheckVector(state, 1);
    const int32_t kind = CheckClass(state, 2);
    const double farthest = luaL_optnumber(state, 3, HUGE_VAL);
    const Entity* ignored = nullptr;
    if (!lua_isnoneornil(state, 4))
        ignored = CheckObject(state, 4);
    Entity* best = nullptr;
    double bestDistance = farthest * farthest;
    if (const GameWorld* const world = UsableWorld())
    {
        ForEachObject(world, kind,
                      [&](Entity* entity)
                      {
                          const double distance = DistanceSquared(entity->position, place);
                          if (entity == ignored || distance > bestDistance)
                              return;
                          best = entity;
                          bestDistance = distance;
                      });
    }
    PushObject(state, best);
    return 1;
}

Entity* SpawnVehicle(GameWorld* world, uint32_t id, const Vec4& position, const float* angles)
{
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    BlueprintAssetSpawner spawn(world, &id, &position, &rotation);
    spawn.isRaised = 1;
    spawn.isCentred = 1;
    if (g_session.hasFirstPlayer)
        spawn.player = g_session.players[0];
    return spawn.SpawnIntoWorld();
}

int Spawn(lua_State* state)
{
    const std::string name(CheckText(state, 1));
    const Vec4 position = CheckVector(state, 2);
    const float yaw = OptionFloat(state, 3, "yaw", 0.0f);
    const float scale = OptionFloat(state, 3, "scale", 1.0f);
    GameWorld* const world = NeedWorld(state);
    const float angles[3] = {0.0f, yaw / kDegrees, 0.0f};
    uint32_t id = assets::Content_Find("objparams", name);
    if (!id)
        id = assets::Content_Find("objparams", "props_" + name);
    const uint32_t vehicle = id ? 0 : assets::Content_Find("vehicle", name);
    if (!id && !vehicle)
        return luaL_error(state, "the game has nothing to spawn called '%s'; denut.world.names lists what it has",
                          name.c_str());

    const LoadingTime loading(state);
    InstalledDatabase_Mount(); // it may be from another world
    const InstalledAssetsScope installed;
    Entity* entity = nullptr;
    if (vehicle)
    {
        entity = SpawnVehicle(world, vehicle, position, angles);
    }
    else
    {
        void* const data = Asset_Get(&id, 0); // or nothing could tell what kind of thing it is
        const auto* const params = static_cast<const ObjCreateParams*>(data);
        const bool isPlaced = params && Asset_GetSize(data) >= sizeof(AvatarParams) &&
                              IsKind(ObjectTypes_Find(ObjCreateParams_ClassName(params)), kAvatarType);
        if (isPlaced)
            entity = reinterpret_cast<Entity*>(
                World_SpawnObjectFromAssetUnscaled(world, &position, angles, &id, nullptr, nullptr, 0, 0, 0));
        if (data)
            Asset_Release(data);
        if (!isPlaced)
            return luaL_error(state, "'%s' isn't something that stands in a world", name.c_str());
    }
    if (entity && scale != 1.0f && scale > 0.0f)
    {
        entity->modelScale *= scale;
        entity->hasTransform = 0;
    }
    if (entity && !g_isMidStep) // it would otherwise only come into the world in its next step
    {
        World_InsertArrivingObjects(world);
        if (entity->rigidBody)
            hkpEntity_Activate(entity->rigidBody);
    }
    PushObject(state, entity);
    return 1;
}

int Ray(lua_State* state)
{
    constexpr uint32_t kLayers = 0x2010E8BE; // what stops a shot
    constexpr uint32_t kEverything = 0xFFFFFFFF;
    const Vec4 from = CheckVector(state, 1);
    Vec4 to = CheckVector(state, 2);
    GameWorld* const world = NeedWorld(state);
    projectile::Query query(world);
    if (PushOption(state, 3, "ignore"))
    {
        if (Entity* const ignored = CheckObject(state, lua_gettop(state)))
        {
            query.Ignore(ignored);
            if (IsKind(ignored->type, kActorType) && ignored->ride)
                query.Ignore(ignored->ride);
        }
        lua_pop(state, 1);
    }
    query.entry->collisionLayers = kLayers;
    if (WorldQuery_CastRay(query.entry, &from, &to, kEverything, 0, 0) != 1)
        return 0;
    const CastHit& hit = query.First(0);
    Entity* found = nullptr; // what was hit may also be the level itself
    ForEachObject(world, kAvatarType, [&](Entity* entity) { found = entity == hit.entity ? entity : found; });
    lua_createtable(state, 0, 4);
    PushVector(state, hit.position);
    lua_setfield(state, -2, "position");
    PushVector(state, hit.normal);
    lua_setfield(state, -2, "normal");
    lua_pushnumber(state, std::sqrt(DistanceSquared(from, hit.position)));
    lua_setfield(state, -2, "distance");
    PushObject(state, found);
    lua_setfield(state, -2, "object");
    return 1;
}

int Load(lua_State* state)
{
    const std::string name(CheckText(state, 1));
    const uint32_t id = assets::Content_Find("script", name);
    if (!id)
        return luaL_error(state, "the game has no world '%s'; denut.world.names(\"worlds\") lists them", name.c_str());
    NeedWorld(state);
    lua_pushboolean(state, Level_LoadScene(&id, 0));
    return 1;
}

int Names(lua_State* state)
{
    static const char* const kKinds[] = {"objects", "vehicles", "worlds", nullptr};
    static const char* const kTypes[] = {"objparams", "vehicle", "script"};
    const int kind = luaL_checkoption(state, 1, nullptr, kKinds);
    const std::string_view part = lua_isnoneornil(state, 2) ? std::string_view() : CheckText(state, 2);
    lua_newtable(state);
    lua_Integer count = 0;
    for (const std::string& name : assets::Content_Names(kTypes[kind]))
    {
        // Some of the game's scripts are only pieces of worlds.
        if (name.find(part) == std::string::npos || name.starts_with("lightsetup_") || name.starts_with("instructions_"))
            continue;
        PushText(state, name);
        lua_rawseti(state, -2, ++count);
    }
    return 1;
}

constexpr Property kWorldProperties[] = {
    {"name", WorldName, nullptr},       {"number", WorldNumber, nullptr},
    {"time", WorldTime, nullptr},       {"paused", WorldPaused, nullptr},
    {"gravity", WorldGravity, SetWorldGravity}, {"speed", WorldSpeed, SetWorldSpeed},
    {},
};
constexpr luaL_Reg kWorldFunctions[] = {
    {"objects", Objects}, {"nearest", Nearest}, {"spawn", Spawn}, {"ray", Ray},
    {"load", Load},       {"names", Names},     {nullptr, nullptr},
};

// denut.save

struct FlagSet
{
    const char* prefix;
    uint32_t count;
    const char* const* names;
};

FlagSet FlagNames(int32_t set)
{
    const GameStateDefinition& all = g_gameStateDefinition;
    switch (set)
    {
    case 0:
        return {"gameFlag_Normal_", all.flagCount, all.flagNames};
    case 1:
        return {"gameFlag_Global_", all.globalFlagCount, all.globalFlagNames};
    default:
        return {"gameFlag_Volatile_", all.volatileFlagCount, all.volatileFlagNames};
    }
}
constexpr int32_t kFlagSets = 3;
constexpr const char* kCounterPrefix = "gameCounter_BanjoX_";

Profile* NeedPlayer(lua_State* state)
{
    if (!g_session.hasFirstPlayer || !g_session.players[0] || !g_session.players[0]->flags)
        luaL_error(state, "no game is being played yet");
    return g_session.players[0];
}

std::pair<int32_t, uint32_t> CheckFlag(lua_State* state, int index)
{
    const std::string name = luaL_checkstring(state, index);
    for (int32_t set = 0; set < kFlagSets; ++set)
    {
        const FlagSet flags = FlagNames(set);
        for (const std::string& full : {name, flags.prefix + name})
        {
            const int32_t found =
                WorldChallenges_FindSortedName(static_cast<int32_t>(flags.count) - 1, flags.names + 1, full.c_str());
            if (found != -1)
                return {set, static_cast<uint32_t>(found) + 1};
        }
    }
    luaL_error(state, "the game has no flag '%s'; denut.save.flags() lists them", name.c_str());
    return {};
}

int32_t CheckCounter(lua_State* state, int index)
{
    const std::string name = luaL_checkstring(state, index);
    int32_t counter = WorldChallenges_FindGameCounter(name.c_str());
    if (!counter)
        counter = WorldChallenges_FindGameCounter((kCounterPrefix + name).c_str());
    if (!counter)
        luaL_error(state, "the game has no counter '%s'; denut.save.counters() lists them", name.c_str());
    return counter;
}

int GetFlag(lua_State* state)
{
    const auto [set, flag] = CheckFlag(state, 1);
    const Profile* const player = NeedPlayer(state);
    const ProfileVolatileData* const sets[] = {player->flags, player->globalFlags, player->volatileFlags};
    lua_pushboolean(state, sets[set]->data[flag >> 3] >> (flag & 7) & 1);
    return 1;
}

int SetFlag(lua_State* state)
{
    const auto [set, flag] = CheckFlag(state, 1);
    const bool isSet = lua_isnone(state, 2) || lua_toboolean(state, 2);
    Profile* const player = NeedPlayer(state);
    if (isSet)
        Player_SetFlag(player, set, flag, true);
    else
        Player_ClearProgressBit(player, set, flag);
    return 0;
}

int GetCounter(lua_State* state)
{
    const int32_t counter = CheckCounter(state, 1);
    lua_pushinteger(state, NeedPlayer(state)->counters[counter]);
    return 1;
}

int SetCounter(lua_State* state)
{
    const int32_t counter = CheckCounter(state, 1);
    const auto value = static_cast<int32_t>(std::clamp<lua_Integer>(luaL_checkinteger(state, 2), INT32_MIN, INT32_MAX));
    Profile* const player = NeedPlayer(state);
    player->counters[counter] = value;
    Player_NoteProgressTime(player);
    return 0;
}

int GetNotes(lua_State* state)
{
    constexpr int32_t kNotesCounter = 90;
    if (!g_session.hasFirstPlayer || !g_session.players[0]->counters)
        return 0;
    lua_pushinteger(state, g_session.players[0]->counters[kNotesCounter]);
    return 1;
}

int AddNotes(lua_State* state)
{
    constexpr lua_Integer kMost = 1000000;
    const auto notes = static_cast<int32_t>(std::clamp(luaL_checkinteger(state, 1), -kMost, kMost));
    const bool isQuiet = lua_toboolean(state, 2) != 0;
    // With 0 in the place of a world, only the total changes.
    Player_AddNotes(NeedPlayer(state), notes, 0, isQuiet);
    return 0;
}

int ListFlags(lua_State* state)
{
    lua_newtable(state);
    lua_Integer count = 0;
    for (int32_t set = 0; set < kFlagSets; ++set)
    {
        const FlagSet flags = FlagNames(set);
        for (uint32_t i = 1; i < flags.count; ++i)
        {
            lua_pushstring(state, Flag_Name(set, i));
            lua_rawseti(state, -2, ++count);
        }
    }
    return 1;
}

int ListCounters(lua_State* state)
{
    lua_newtable(state);
    for (int32_t i = 1; i < Counter_Count(); ++i)
    {
        lua_pushstring(state, Counter_Name(i));
        lua_rawseti(state, -2, i);
    }
    return 1;
}

constexpr Property kSaveProperties[] = {{"notes", GetNotes, nullptr}, {}};
constexpr luaL_Reg kSaveFunctions[] = {
    {"flag", GetFlag},           {"set_flag", SetFlag},   {"counter", GetCounter},       {"set_counter", SetCounter},
    {"add_notes", AddNotes},     {"flags", ListFlags},    {"counters", ListCounters},    {nullptr, nullptr},
};

// denut.camera

struct WantedCamera
{
    bool isWanted = false;
    Vec4 position{};
    Vec4 target{};
    float fov = 0.0f; // 0 for the game's own
};
WantedCamera s_wantedCamera;

const Camera* TheCamera()
{
    return UsableWorld() ? g_viewportCameras[0] : nullptr;
}

int CameraPosition(lua_State* state)
{
    const Camera* const camera = TheCamera();
    if (!camera)
        return 0;
    PushVector(state, camera->position);
    return 1;
}

Vec4 CameraForward(const Camera& camera)
{
    if (camera.flags & kCameraFlagUsesAngles)
    {
        const float angles[3] = {camera.pitch, camera.yaw, camera.roll};
        return Quat_Rotate(Quat_FromEuler(angles), {0.0f, 0.0f, -1.0f, 0.0f});
    }
    return Quat_Rotate(camera.rotation, {0.0f, 0.0f, -1.0f, 0.0f});
}

int CameraForwardOf(lua_State* state)
{
    const Camera* const camera = TheCamera();
    if (!camera)
        return 0;
    PushVector(state, CameraForward(*camera));
    return 1;
}

int CameraYaw(lua_State* state)
{
    const Camera* const camera = TheCamera();
    if (!camera)
        return 0;
    const Vec4 forward = CameraForward(*camera);
    lua_pushnumber(state, std::atan2(forward.x, forward.z) * kDegrees);
    return 1;
}

int CameraFov(lua_State* state)
{
    const Camera* const camera = TheCamera();
    if (!camera)
        return 0;
    float fov;
    Camera_FovFromFocalLength(static_cast<int32_t>(camera->aspectMode), &fov, camera->focalLength);
    lua_pushnumber(state, fov);
    return 1;
}

int CameraSet(lua_State* state)
{
    constexpr float kNarrowest = 5.0f;
    constexpr float kWidest = 150.0f;
    WantedCamera wanted;
    wanted.isWanted = true;
    wanted.position = CheckVector(state, 1);
    wanted.target = CheckVector(state, 2);
    if (!lua_isnoneornil(state, 3))
        wanted.fov = std::clamp(CheckFloat(state, 3), kNarrowest, kWidest);
    if (DistanceSquared(wanted.position, wanted.target) > 0.0f)
        s_wantedCamera = wanted;
    return 0;
}

int CameraToScreen(lua_State* state)
{
    const Vec4 point = CheckVector(state, 1);
    float place[2];
    if (!TheCamera() || !Viewport_ProjectToScreen(&point.x, place, nullptr, 0, 0, 1.0f, 1.0f, 0.0f, 0))
        return 0;
    lua_pushnumber(state, place[0]);
    lua_pushnumber(state, place[1]);
    return 2;
}

constexpr Property kCameraProperties[] = {
    {"position", CameraPosition, nullptr},
    {"forward", CameraForwardOf, nullptr},
    {"yaw", CameraYaw, nullptr},
    {"fov", CameraFov, nullptr},
    {},
};
constexpr luaL_Reg kCameraFunctions[] = {{"set", CameraSet}, {"to_screen", CameraToScreen}, {nullptr, nullptr}};

// denut.sound

constexpr const char* kSoundKind = "denut.sound";

uint32_t FindCue(const std::string& name)
{
    static std::map<std::string, uint32_t> s_found; // only what was found, as sound banks come and go
    if (!g_audioSystem || !g_audioSystem->cues)
        return 0;
    const auto& cues = *g_audioSystem->cues;
    if (const auto known = s_found.find(name); known != s_found.end() && cues.contains(known->second))
        return known->second;
    for (const auto& [id, cue] : cues)
    {
        if (cue && (cue->name == name || cue->soundbankCueName == name))
            return s_found[name] = id;
    }
    return 0;
}

int PlaySound(lua_State* state)
{
    const std::string name(CheckText(state, 1));
    const float volume = std::clamp(OptionFloat(state, 2, "volume", 1.0f), 0.0f, 4.0f);
    Vec4 place{};
    const bool hasPlace = PushOption(state, 2, "at");
    if (hasPlace)
    {
        place = CheckVector(state, lua_gettop(state));
        lua_pop(state, 1);
    }
    GameWorld* const world = NeedWorld(state);
    const uint32_t cue = FindCue(name);
    if (!cue)
        return luaL_error(state, "the game has no sound '%s' here", name.c_str());
    void* const handle = World_PlayCue(world, &cue, hasPlace ? &place : nullptr, nullptr, volume);
    if (!handle)
        return 0;
    *static_cast<void**>(lua_newuserdatauv(state, sizeof(void*), 0)) = handle;
    luaL_setmetatable(state, kSoundKind);
    return 1;
}

int StopSound(lua_State* state)
{
    void* const handle = *static_cast<void**>(luaL_checkudata(state, 1, kSoundKind));
    if (AudioEmitter_IsHandlePlaying(handle))
        Audio_StopCue(handle, lua_toboolean(state, 2));
    return 0;
}

int IsSoundPlaying(lua_State* state)
{
    lua_pushboolean(state, AudioEmitter_IsHandlePlaying(*static_cast<void**>(luaL_checkudata(state, 1, kSoundKind))) != 0);
    return 1;
}

int ListSounds(lua_State* state)
{
    lua_newtable(state);
    lua_Integer count = 0;
    if (g_audioSystem && g_audioSystem->cues)
    {
        for (const auto& [id, cue] : *g_audioSystem->cues)
        {
            if (!cue)
                continue;
            PushText(state, cue->name.empty() ? cue->soundbankCueName : cue->name);
            lua_rawseti(state, -2, ++count);
        }
    }
    return 1;
}

constexpr Property kNoProperties[] = {{}};
constexpr luaL_Reg kSoundFunctions[] = {{"play", PlaySound}, {"list", ListSounds}, {nullptr, nullptr}};
constexpr luaL_Reg kPlayingFunctions[] = {{"stop", StopSound}, {"playing", IsSoundPlaying}, {nullptr, nullptr}};
} // namespace

GameWorld* UsableWorld()
{
    const WorldSlot* const slot = g_currentWorldSlot;
    return slot && slot->world && !slot->isUnloading && slot->world->hasLoaded ? slot->world : nullptr;
}

const char* Flag_Name(int32_t set, uint32_t flag)
{
    const FlagSet flags = FlagNames(set);
    return flag < flags.count ? flags.names[flag] + std::string_view(flags.prefix).size() : nullptr;
}

int32_t Counter_Count()
{
    return static_cast<int32_t>(g_gameStateDefinition.counterCount);
}

const char* Counter_Name(int32_t counter)
{
    return g_gameCounterNames[counter] + std::string_view(kCounterPrefix).size();
}

void Camera_Apply()
{
    const WantedCamera wanted = std::exchange(s_wantedCamera, {});
    Camera* const camera = g_viewportCameras[0];
    if (!wanted.isWanted || !UsableWorld() || !camera)
        return;
    camera->position = wanted.position;
    Camera_LookAt(camera, &wanted.target);
    if (wanted.fov > 0.0f)
        camera->focalLength = Camera_FocalLengthFromFov(static_cast<int32_t>(camera->aspectMode), wanted.fov);
    g_viewIsStale = 1;
    g_projectionIsStale = 1;
}

void OpenWorld(lua_State* state)
{
    PushSpace(state, kWorldProperties, kWorldFunctions, "denut.world");
}

void OpenSave(lua_State* state)
{
    PushSpace(state, kSaveProperties, kSaveFunctions, "denut.save");
}

void OpenCamera(lua_State* state)
{
    PushSpace(state, kCameraProperties, kCameraFunctions, "denut.camera");
}

void OpenSound(lua_State* state)
{
    luaL_newmetatable(state, kSoundKind);
    SetProperties(state, kNoProperties, kPlayingFunctions, "a sound");
    lua_pop(state, 1);
    PushSpace(state, kNoProperties, kSoundFunctions, "denut.sound");
}
} // namespace scripting
