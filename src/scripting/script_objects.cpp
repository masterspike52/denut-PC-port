#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

#include "assets/content.h"
#include "game/actor_parts.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/game_callback3.h"
#include "game/level_script.h"
#include "game/objects.h"
#include "game/player_stats.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "scripting/script_game.h"
#include "scripting/script_lua.h"
#include "scripting/script_mod.h"

// Objects as scripts have them. One stays usable after the thing itself is gone: what it was called and where it was
// can still be read, everything else is nil, and changes do nothing.
namespace scripting
{
struct ObjectHandle
{
    Entity* entity;
    int32_t type;
    uint32_t assetId;
    uint16_t elementId;
    Vec4 position;
};

bool g_ignoresDamage;

namespace
{
constexpr const char* kObjectKind = "denut.object";
constexpr float kDegrees = 57.2957795f;

ObjectHandle& Handle(lua_State* state, int index)
{
    return *static_cast<ObjectHandle*>(luaL_checkudata(state, index, kObjectKind));
}

Entity* Self(lua_State* state)
{
    return CheckObject(state, 1);
}

ActorBody* BodyOf(Entity* entity)
{
    return IsKind(entity->type, kActorType) ? entity->body : nullptr;
}

bool IsVehicle(const Entity* entity)
{
    return IsKind(entity->type, kVehicleType);
}

bool IsPlayers(const Entity* entity)
{
    for (const WorldPlayer& player : entity->world->players)
    {
        if (player.entity && (player.entity == entity || player.entity->ride == entity))
            return true;
    }
    return false;
}

// Whoever sits in something moves with it.
Entity* Mover(Entity* entity)
{
    return BodyOf(entity) && entity->ride ? entity->ride : entity;
}

Vec4 Velocity(Entity* entity)
{
    entity = Mover(entity);
    const bool isActor = IsKind(entity->type, kActorType);
    return entity->rigidBody && !isActor ? HavokRigidBody_LinearVelocity(entity->rigidBody) : entity->velocity;
}

// By what it's doing, as on uneven ground its flag for the floor comes and goes.
bool IsOnGround(const ActorBody* body)
{
    constexpr int32_t kModeGround = 2;
    return body->bodyMode == kModeGround;
}

// On the ground a body goes where its walk takes it, whatever its velocity; dropping, it keeps that.
void LeaveGround(ActorBody* body)
{
    constexpr int32_t kStateDrop = 43; // actorBodyStateId_Drop
    if (!body->stateObject || !body->states.states || !actorBody_FindState(&body->states, kStateDrop))
        return;
    actor_state::ClearFlag(body, kActorBodyFlagIsOnTheFloor);
    if (g_isMidStep)
        reinterpret_cast<ActorState*>(body->stateObject)->nextState = kStateDrop;
    else
        actorBody_ChangeState(body, kStateDrop);
}

void SetVelocity(Entity* entity, const Vec4& velocity)
{
    constexpr float kLeastLift = 1.0f;
    entity = Mover(entity);
    if (ActorBody* const body = BodyOf(entity))
    {
        if (velocity.y > kLeastLift && IsOnGround(body))
            LeaveGround(body);
        Actor_SetVelocity(body, &velocity, true);
        return;
    }
    entity->velocity = velocity;
    if (entity->rigidBody)
        hkpRigidBody_setLinearVelocity(entity->rigidBody, &velocity);
}

// What moved keeps its speed.
void Move(Entity* entity, const Vec4* position, const float* angles)
{
    entity = Mover(entity);
    float kept[3];
    if (!angles)
    {
        Entity_GetWorldAngles(entity, kept);
        angles = kept;
    }
    const Vec4 place = position ? *position : entity->position;
    const Vec4 velocity = Velocity(entity);
    const Vec4 turn{};
    LevelScript_RecordTransformWithChild(entity);
    Entity_MoveToPositionWithVelocity(entity, &place, angles, &velocity, &turn, 0);
    LevelScript_RecordTransformWithChild(entity);
}

int PushFloat(lua_State* state, float value)
{
    lua_pushnumber(state, value);
    return 1;
}

int PushVec(lua_State* state, const Vec4& value)
{
    PushVector(state, value);
    return 1;
}

int GetAlive(lua_State* state)
{
    lua_pushboolean(state, Self(state) != nullptr);
    return 1;
}

int GetClass(lua_State* state)
{
    lua_pushstring(state, ObjectType_Name(Handle(state, 1).type));
    return 1;
}

int GetName(lua_State* state)
{
    const uint32_t id = Handle(state, 1).assetId;
    PushText(state, id ? assets::Content_NameOf(id) : std::string());
    return 1;
}

int GetId(lua_State* state)
{
    lua_pushinteger(state, Handle(state, 1).elementId);
    return 1;
}

int GetPosition(lua_State* state)
{
    CheckObject(state, 1); // brings the handle's own up to date
    return PushVec(state, Handle(state, 1).position);
}

int SetPosition(lua_State* state)
{
    const Vec4 position = CheckVector(state, 2);
    if (Entity* const entity = Self(state))
        Move(entity, &position, nullptr);
    return 0;
}

int GetRotation(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    return PushVec(state, {angles[0] * kDegrees, angles[1] * kDegrees, angles[2] * kDegrees, 0.0f});
}

int SetRotation(lua_State* state)
{
    const Vec4 degrees = CheckVector(state, 2);
    const float angles[3] = {degrees.x / kDegrees, degrees.y / kDegrees, degrees.z / kDegrees};
    if (Entity* const entity = Self(state))
        Move(entity, nullptr, angles);
    return 0;
}

int GetYaw(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    return PushFloat(state, angles[1] * kDegrees);
}

int SetYaw(lua_State* state)
{
    const float yaw = CheckFloat(state, 2) / kDegrees;
    if (Entity* const entity = Self(state))
    {
        float angles[3];
        Entity_GetWorldAngles(entity, angles);
        angles[1] = yaw;
        Move(entity, nullptr, angles);
    }
    return 0;
}

int GetVelocity(lua_State* state)
{
    Entity* const entity = Self(state);
    return entity ? PushVec(state, Velocity(entity)) : 0;
}

int SetVelocityOf(lua_State* state)
{
    const Vec4 velocity = CheckVector(state, 2);
    if (Entity* const entity = Self(state))
        SetVelocity(entity, velocity);
    return 0;
}

int GetSpeed(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    const Vec4 v = Velocity(entity);
    return PushFloat(state, std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
}

int GetSpin(lua_State* state)
{
    const Entity* const entity = Self(state);
    if (!entity)
        return 0;
    const bool hasBody = entity->rigidBody && !IsKind(entity->type, kActorType);
    const Vec4 v = hasBody ? HavokRigidBody_AngularVelocity(entity->rigidBody) : entity->angularVelocity;
    return PushVec(state, {v.x * kDegrees, v.y * kDegrees, v.z * kDegrees, 0.0f});
}

int SetSpin(lua_State* state)
{
    const Vec4 v = CheckVector(state, 2);
    const Vec4 turn{v.x / kDegrees, v.y / kDegrees, v.z / kDegrees, 0.0f};
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    entity->angularVelocity = turn;
    if (entity->rigidBody && !IsKind(entity->type, kActorType))
        hkpRigidBody_setAngularVelocity(entity->rigidBody, &turn);
    return 0;
}

template <int kAxis, int kSign>
int GetAxis(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    const float along = static_cast<float>(kSign);
    const Vec4 axis{kAxis == 0 ? along : 0.0f, kAxis == 1 ? along : 0.0f, kAxis == 2 ? along : 0.0f, 0.0f};
    Vec4 way = Quat_Rotate(entity->rotation, axis);
    if (Entity_GetParentKind(entity)) // the rotation is within what it sits in or hangs on
    {
        const Vec4* const m = entity->attachment->parentFrame.r;
        way = {way.x * m[0].x + way.y * m[1].x + way.z * m[2].x, way.x * m[0].y + way.y * m[1].y + way.z * m[2].y,
               way.x * m[0].z + way.y * m[1].z + way.z * m[2].z, 0.0f};
        const float length = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
        if (length > 0.0f)
            way = {way.x / length, way.y / length, way.z / length, 0.0f};
    }
    return PushVec(state, way);
}

int GetOnGround(lua_State* state)
{
    Entity* const entity = Self(state);
    const ActorBody* const body = entity ? BodyOf(entity) : nullptr;
    if (!body || entity->ride)
        return 0;
    lua_pushboolean(state, IsOnGround(body));
    return 1;
}

int GetVisible(lua_State* state)
{
    const Entity* const entity = Self(state);
    if (!entity)
        return 0;
    lua_pushboolean(state, entity->isShownInSlot[0] != 0);
    return 1;
}

int SetVisible(lua_State* state)
{
    const bool isVisible = lua_toboolean(state, 2) != 0;
    Entity* const entity = Self(state);
    if (!entity || isVisible == (entity->isShownInSlot[0] != 0))
        return 0;
    if (isVisible)
        avatar_Show(entity, entity->world);
    else
        avatar_Hide(entity, 1);
    return 0;
}

int GetScale(lua_State* state)
{
    const Entity* const entity = Self(state);
    return entity ? PushFloat(state, entity->modelScale) : 0;
}

int SetScale(lua_State* state)
{
    constexpr float kSmallest = 0.01f;
    constexpr float kLargest = 100.0f;
    const float scale = std::clamp(CheckFloat(state, 2), kSmallest, kLargest);
    if (Entity* const entity = Self(state))
    {
        entity->modelScale = scale;
        entity->hasTransform = 0;
    }
    return 0;
}

int GetMass(lua_State* state)
{
    const Entity* const entity = Self(state);
    if (!entity || !entity->rigidBody)
        return 0;
    const float inverse = HavokRigidBody_InverseInertiaAndMass(entity->rigidBody).w;
    return PushFloat(state, inverse > 0.0f ? 1.0f / inverse : 0.0f);
}

int SetMass(lua_State* state)
{
    constexpr float kLeast = 0.001f;
    const float mass = CheckFloat(state, 2);
    luaL_argcheck(state, mass >= kLeast, 2, "a mass is above 0");
    const Entity* const entity = Self(state);
    if (entity && entity->rigidBody)
        hkpRigidBody_setMass(entity->rigidBody, mass);
    return 0;
}

int GetTimeScale(lua_State* state)
{
    const Entity* const entity = Self(state);
    return entity ? PushFloat(state, entity->timeScale) : 0;
}

int SetTimeScale(lua_State* state)
{
    constexpr float kFastest = 10.0f;
    const float scale = std::clamp(CheckFloat(state, 2), 0.0f, kFastest);
    if (Entity* const entity = Self(state))
        entity->timeScale = scale;
    return 0;
}

int GetAge(lua_State* state)
{
    const Entity* const entity = Self(state);
    return entity ? PushFloat(state, entity->age) : 0;
}

int GetHealth(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    if (IsVehicle(entity))
        return PushFloat(state, entity->health);
    const ActorBody* const body = BodyOf(entity);
    return body ? PushFloat(state, body->health) : 0;
}

int GetMaxHealth(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    if (IsVehicle(entity))
        return PushFloat(state, entity->maxHealth);
    const ActorBody* const body = BodyOf(entity);
    return body ? PushFloat(state, body->maxHealth) : 0;
}

void Damage(Entity* entity, float amount)
{
    constexpr uint32_t kProtected = 0x10; // as all are in the town, and new ones for a moment elsewhere
    if (amount <= 0.0f)
        return;
    const bool wasIgnored = std::exchange(g_ignoresDamage, true);
    if (IsVehicle(entity))
    {
        const uint32_t protection = entity->vehicleFlags & kProtected;
        entity->vehicleFlags &= ~kProtected;
        Vehicle_ApplyDamage(entity, amount, nullptr, false);
        entity->vehicleFlags |= protection;
    }
    else if (ActorBody* const body = BodyOf(entity))
    {
        actorBody_LoseHealth(body, amount);
    }
    g_ignoresDamage = wasIgnored;
}

int SetHealth(lua_State* state)
{
    const float wanted = std::max(CheckFloat(state, 2), 0.0f);
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    ActorBody* const body = BodyOf(entity);
    if (IsVehicle(entity))
    {
        const float health = std::min(wanted, entity->maxHealth);
        if (health > 0.0f && entity->health <= 0.0f)
            Vehicle_RestoreFullHealth(entity); // a wreck is mended first
        Vehicle_SetHealth(entity, health);
    }
    else if (body && wanted < body->health)
    {
        Damage(entity, body->health - wanted);
    }
    else if (body && wanted >= body->maxHealth)
    {
        actorBody_SetFullHealth(body, body->maxHealth);
    }
    else if (body)
    {
        body->health = wanted;
    }
    return 0;
}

int SetMaxHealth(lua_State* state)
{
    constexpr float kLeast = 0.01f;
    const float most = std::max(CheckFloat(state, 2), kLeast);
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    if (IsVehicle(entity))
    {
        entity->maxHealth = most;
        entity->health = std::min(entity->health, most);
    }
    else if (ActorBody* const body = BodyOf(entity))
    {
        body->maxHealth = most;
        body->health = std::min(body->health, most);
    }
    return 0;
}

int GetVehicle(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity || !BodyOf(entity))
        return 0;
    PushObject(state, entity->ride);
    return 1;
}

int GetDriver(lua_State* state)
{
    const Entity* const entity = Self(state);
    if (!entity || !IsVehicle(entity))
        return 0;
    PushObject(state, Vehicle_GetDriver(entity));
    return 1;
}

int GetMph(lua_State* state)
{
    const Entity* const entity = Self(state);
    return entity && IsVehicle(entity) ? PushFloat(state, entity->vehicleParts.speedMph) : 0;
}

float* ResourceCapacity(Entity* vehicle, int resource)
{
    return resource == 0 ? &vehicle->fuelCapacity : &vehicle->ammoCapacity;
}

template <int kResource>
int GetResource(lua_State* state)
{
    const Entity* const entity = Self(state);
    return entity && IsVehicle(entity) ? PushFloat(state, entity->resourcesLeft[kResource]) : 0;
}

template <int kResource>
int SetResource(lua_State* state)
{
    const float amount = CheckFloat(state, 2);
    Entity* const entity = Self(state);
    if (entity && IsVehicle(entity))
        entity->resourcesLeft[kResource] = std::max(std::min(amount, *ResourceCapacity(entity, kResource)), 0.0f);
    return 0;
}

template <int kResource>
int GetCapacity(lua_State* state)
{
    Entity* const entity = Self(state);
    return entity && IsVehicle(entity) ? PushFloat(state, *ResourceCapacity(entity, kResource)) : 0;
}

template <int kResource>
int SetCapacity(lua_State* state)
{
    const float most = std::max(CheckFloat(state, 2), 0.0f);
    Entity* const entity = Self(state);
    if (entity && IsVehicle(entity))
    {
        *ResourceCapacity(entity, kResource) = most;
        entity->resourcesLeft[kResource] = std::min(entity->resourcesLeft[kResource], most);
    }
    return 0;
}

template <int kResource>
int GetEndless(lua_State* state)
{
    const Entity* const entity = Self(state);
    if (!entity || !IsVehicle(entity))
        return 0;
    lua_pushboolean(state, entity->hasUnlimitedResource[kResource] != 0);
    return 1;
}

template <int kResource>
int SetEndless(lua_State* state)
{
    Entity* const entity = Self(state);
    if (entity && IsVehicle(entity))
        entity->hasUnlimitedResource[kResource] = lua_toboolean(state, 2);
    return 0;
}

int Is(lua_State* state)
{
    const int32_t type = ObjectTypes_Find(luaL_checkstring(state, 2));
    lua_pushboolean(state, type && IsKind(Handle(state, 1).type, type));
    return 1;
}

int Remove(lua_State* state)
{
    Entity* const entity = Self(state);
    const bool canGo = entity && !IsPlayers(entity);
    if (canGo)
        Entity_RemoveWithChildren(entity, 0);
    lua_pushboolean(state, canGo);
    return 1;
}

int DamageIt(lua_State* state)
{
    const float amount = CheckFloat(state, 2);
    if (Entity* const entity = Self(state))
        Damage(entity, amount);
    return 0;
}

int Repair(lua_State* state)
{
    Entity* const entity = Self(state);
    if (!entity)
        return 0;
    if (IsVehicle(entity))
        Vehicle_RestoreFullHealth(entity);
    else if (ActorBody* const body = BodyOf(entity))
        actorBody_SetFullHealth(body, body->maxHealth);
    return 0;
}

int Push(lua_State* state)
{
    const Vec4 push = CheckVector(state, 2);
    if (Entity* const entity = Self(state))
    {
        const Vec4 v = Velocity(entity);
        SetVelocity(entity, {v.x + push.x, v.y + push.y, v.z + push.z, 0.0f});
    }
    return 0;
}

int Distance(lua_State* state)
{
    CheckObject(state, 1);
    const Vec4 from = Handle(state, 1).position;
    Vec4 to;
    if (luaL_testudata(state, 2, kObjectKind))
    {
        CheckObject(state, 2);
        to = Handle(state, 2).position;
    }
    else
    {
        to = CheckVector(state, 2);
    }
    const Vec4 way{to.x - from.x, to.y - from.y, to.z - from.z, 0.0f};
    return PushFloat(state, std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z));
}

int Tint(lua_State* state)
{
    const bool isCleared = lua_isnoneornil(state, 2);
    const uint32_t colour = isCleared ? 0 : CheckColour(state, 2);
    const float strength = isCleared ? 0.0f : std::clamp(static_cast<float>(luaL_optnumber(state, 3, 1.0)), 0.0f, 1.0f);
    const auto part = [&](int shift) { return static_cast<float>(colour >> shift & 0xFF) / 255.0f; };
    const Vec4 parts{part(24), part(16), part(8), 1.0f};
    if (Entity* const entity = Self(state))
        avatar_SetTintColor(entity, &parts, strength, 0);
    return 0;
}

int Collect(lua_State* state)
{
    auto& objects = ScriptMod::Of(state).objects;
    ObjectHandle& handle = Handle(state, 1);
    const auto found = objects.find(handle.entity);
    if (found != objects.end() && found->second == &handle)
        objects.erase(found);
    return 0;
}

int ToText(lua_State* state)
{
    const ObjectHandle& handle = Handle(state, 1);
    const std::string name = handle.assetId ? assets::Content_NameOf(handle.assetId) : std::string();
    lua_pushfstring(state, "%s '%s'%s", ObjectType_Name(handle.type), name.c_str(), Self(state) ? "" : " (gone)");
    return 1;
}

constexpr Property kProperties[] = {
    {"alive", GetAlive, nullptr},
    {"class", GetClass, nullptr},
    {"name", GetName, nullptr},
    {"id", GetId, nullptr},
    {"position", GetPosition, SetPosition},
    {"rotation", GetRotation, SetRotation},
    {"yaw", GetYaw, SetYaw},
    {"velocity", GetVelocity, SetVelocityOf},
    {"speed", GetSpeed, nullptr},
    {"spin", GetSpin, SetSpin},
    {"on_ground", GetOnGround, nullptr},
    {"right", GetAxis<0, -1>, nullptr},
    {"up", GetAxis<1, 1>, nullptr},
    {"forward", GetAxis<2, 1>, nullptr},
    {"visible", GetVisible, SetVisible},
    {"scale", GetScale, SetScale},
    {"mass", GetMass, SetMass},
    {"time_scale", GetTimeScale, SetTimeScale},
    {"age", GetAge, nullptr},
    {"health", GetHealth, SetHealth},
    {"max_health", GetMaxHealth, SetMaxHealth},
    {"vehicle", GetVehicle, nullptr},
    {"driver", GetDriver, nullptr},
    {"mph", GetMph, nullptr},
    {"fuel", GetResource<0>, SetResource<0>},
    {"max_fuel", GetCapacity<0>, SetCapacity<0>},
    {"endless_fuel", GetEndless<0>, SetEndless<0>},
    {"ammo", GetResource<1>, SetResource<1>},
    {"max_ammo", GetCapacity<1>, SetCapacity<1>},
    {"endless_ammo", GetEndless<1>, SetEndless<1>},
    {},
};

constexpr luaL_Reg kFunctions[] = {
    {"is", Is},
    {"remove", Remove},
    {"damage", DamageIt},
    {"repair", Repair},
    {"push", Push},
    {"distance", Distance},
    {"tint", Tint},
    {nullptr, nullptr},
};
} // namespace

bool IsKind(int32_t type, int32_t ancestor)
{
    for (; type; type = ObjectType_Parent(type))
    {
        if (type == ancestor)
            return true;
    }
    return false;
}

void OpenObjects(lua_State* state)
{
    luaL_newmetatable(state, kObjectKind);
    SetProperties(state, kProperties, kFunctions, "an object");
    lua_pushcfunction(state, Collect);
    lua_setfield(state, -2, "__gc");
    lua_pushcfunction(state, ToText);
    lua_setfield(state, -2, "__tostring");
    lua_pop(state, 1);

    lua_newtable(state); // the values scripts have for the objects, by their addresses
    lua_newtable(state);
    lua_pushstring(state, "v");
    lua_setfield(state, -2, "__mode");
    lua_setmetatable(state, -2);
    lua_setfield(state, LUA_REGISTRYINDEX, "denut.objects");
}

void PushObject(lua_State* state, Entity* entity, bool evenLeaving)
{
    if (!entity || (entity->removalLink.prev && !evenLeaving))
    {
        lua_pushnil(state);
        return;
    }
    auto& objects = ScriptMod::Of(state).objects;
    lua_getfield(state, LUA_REGISTRYINDEX, "denut.objects");
    if (objects.contains(entity)) // or what's at the address is from an object that was there before
    {
        if (lua_rawgetp(state, -1, entity) != LUA_TNIL)
        {
            lua_remove(state, -2);
            return;
        }
        lua_pop(state, 1);
    }
    auto* const handle = static_cast<ObjectHandle*>(lua_newuserdatauv(state, sizeof(ObjectHandle), 0));
    const auto* const object = reinterpret_cast<const Object*>(entity);
    *handle = {entity, entity->type, object->assetId, entity->elementId, entity->position};
    luaL_setmetatable(state, kObjectKind);
    objects[entity] = handle;
    lua_pushvalue(state, -1);
    lua_rawsetp(state, -3, entity);
    lua_remove(state, -2);
}

Entity* CheckObject(lua_State* state, int index)
{
    ObjectHandle& handle = Handle(state, index);
    Entity* const entity = handle.entity;
    if (!entity || !entity->world || entity->removalLink.prev)
        return nullptr;
    handle.position = entity->position;
    return entity;
}

void ForgetObject(ScriptMod& mod, Entity* entity)
{
    const auto found = mod.objects.find(entity);
    if (found == mod.objects.end())
        return;
    found->second->entity = nullptr;
    mod.objects.erase(found);
}
} // namespace scripting
