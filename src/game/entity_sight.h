#pragma once

#include <cstdint>
#include <map>

struct PitStopGarage;
struct Entity;
struct Profile;

// A g_playerSights value, 16 bytes on the Xbox.
struct PlayerSight
{
    uint8_t isSeen[4];         // 0x00, per player slot, whether that player's entity sees this one
    uint32_t nameTagScenes[2]; // 0x04, scene ids, -1 for none; PlayerSights_Remove closes them
    uint8_t hasName[4];        // 0x0C, per scene, set once PlayerSights_UpdateNameTags gave it the name
};

// The std::map at 0x82E28C18, keyed by entity.
extern std::map<Entity*, PlayerSight> g_playerSights;

void PlayerSights_Add(Entity* entity);  // 0x824DA0F8, opens its name tag for each local player, hidden
void PlayerSights_Remove(Entity* entity); // 0x824DA290, closes its name tags and forgets it
void PlayerSights_Update();                                            // 0x821BCC00
bool PlayerSights_CanSee(Entity* viewer, Entity* target);     // 0x824DA400
struct LevelScript;
bool LevelScript_CanCameraSeeEntity(LevelScript* script, Entity* focus, Entity* target); // 0x82523E08, target in sight
bool Garage_FindIncludedLocalPlayer(Profile** player, PitStopGarage** garage); // 0x824D0E80
