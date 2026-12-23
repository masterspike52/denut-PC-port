#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/caff.h"

class MultiplayerObject;
struct Entity;
struct EntityAC8;
struct EntityAC8_State;
struct EntityAC8_States;
struct Profile;
struct GameWorld;

// A named animation of an entity, 92 bytes on the Xbox, sorted by name.
struct EntityAnimEntry
{
    char name[0x40];     // 0x00, its name; a '?' in a name asked for stands for a number picked at random
    AssetId animation;   // 0x40, the animation
    AssetId events;      // 0x44, its events asset
    float speed;         // 0x48, the speed
    float startTime;     // 0x4C, where it starts
    float playFadeTime;  // 0x50, the mix's playFade
    float layerFadeTime; // 0x54, the fade time
    int8_t playMode;     // 0x58, the mix's wrapMode
    int8_t unk59;        // 0x59, its endMode
    int8_t blendMode;    // 0x5A, the blend
    int8_t slot;         // 0x5B, the slot
};

// What an entity's animSet points to.
struct EntityAnimSet
{
    uint32_t count;                         // 0x00, the count
    CaffPtr<const EntityAnimEntry> entries; // 0x04
};

// 0x82D9DA38: the actorBodyStateId_ names by state; the 161 after Null are sorted.
extern const char* const kActorBodyStateNames[162];

const EntityAC8_State* Common_util_821C5540(const EntityAC8_States* states, int32_t state); // 0x821C5540
// Changes to the state when the entity has an entry for it; 0 when it hasn't.
int32_t Common_util_822495A8(EntityAC8* ac8, int32_t state); // 0x822495A8
// Drops the old state's objects, plays the entry's animation, makes its objects and sends the change when local.
int32_t Common_util_helper_8227C7F8(EntityAC8* ac8, const EntityAC8_State* entry, int32_t state); // 0x8227C7F8
const EntityAnimEntry* Common_util_helper_821C57B0(const EntityAnimSet* set, const char* name); // 0x821C57B0
// The named animation, with "_suffix" when given; a '?' picks one of the numbered ones, not the last pick if it can.
const EntityAnimEntry* Common_util_8229BE40(Entity* entity, const char* name, const char* suffix); // 0x8229BE40
int32_t Common_util_821C5848(Entity* entity, const EntityAnimEntry* entry); // 0x821C5848, plays it in its slot
const EntityAnimEntry* entityStateDriveVehicle_util_82265BD0(Entity* entity, const char* name,
                                                             const char* suffix); // 0x82265BD0, picks and plays
// Hands the player's net object a value for the state, sending it once the value takes the linked object.
void ActorNetObj_util(MultiplayerObject* object, int32_t state); // 0x8227EFD8
// Puts each rider whose body has a state into the state its vf10 gives; 1 when any had one.
int32_t EntityBreakUpEffect_util(Entity* vehicle); // 0x825F6630
// Runs EntityBreakUpEffect_util and Common_util_82384340 on the level's local entities but except, and with a player
// only on that player's; then resets each block count of the local players to its first value.
void Common_util_825424C8(GameWorld* world, Entity* except, const Profile* player); // 0x825424C8
