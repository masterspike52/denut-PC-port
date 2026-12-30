#pragma once

#include <cstdint>
#include <string_view>

struct Entity;
struct Object;
struct Profile;

namespace assets
{
struct Mod;
}

// Mods' Lua scripts, from the folder "scripts" in a mod's own; modding/README.md is the guide to writing them. The game
// tells them of things through these, which cost it one test while no mod has scripts.
namespace scripting
{
extern bool g_hasScripts;

void Start(); // once the mods are known
void SetOn(const assets::Mod& mod, bool isOn); // from the next update on
bool HasFailed(std::string_view mod);
bool HaveRun(); // any, since the game started; on any thread

namespace detail
{
void Update();
void Draw();
void ObjectCreated(Object* object);
void ObjectDestroyed(Object* object);
float Damaged(Entity* entity, float amount);
void Wrecked(Entity* vehicle);
void Defeated(Entity* actor);
void FlagChanged(const Profile* player, int32_t set, uint32_t flag, bool isSet);
} // namespace detail

inline void Update() // at the end of the game's own
{
    if (g_hasScripts)
        detail::Update();
}
inline void Draw() // over the whole picture
{
    if (g_hasScripts)
        detail::Draw();
}
inline void ObjectCreated(Object* object)
{
    if (g_hasScripts)
        detail::ObjectCreated(object);
}
inline void ObjectDestroyed(Object* object)
{
    if (g_hasScripts)
        detail::ObjectDestroyed(object);
}
inline float Damaged(Entity* entity, float amount) // gives what the scripts make of it
{
    return g_hasScripts ? detail::Damaged(entity, amount) : amount;
}
inline void Wrecked(Entity* vehicle)
{
    if (g_hasScripts)
        detail::Wrecked(vehicle);
}
inline void Defeated(Entity* actor)
{
    if (g_hasScripts)
        detail::Defeated(actor);
}
inline void FlagChanged(const Profile* player, int32_t set, uint32_t flag, bool isSet)
{
    if (g_hasScripts)
        detail::FlagChanged(player, set, flag, isSet);
}
} // namespace scripting
