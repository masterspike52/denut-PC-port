#pragma once

#include <cstdint>
#include <map>

struct Challenges;
struct Entity;
struct Profile;

// A g_playerSights value, 16 bytes on the Xbox.
struct PlayerSight
{
    uint8_t isSeen[4];         // 0x00, per player slot, whether that player's entity sees this one
    uint32_t nameTagScenes[2]; // 0x04, scene ids, -1 for none; banjoactor_Destroy_helper closes them
    uint8_t hasName[4];        // 0x0C, per scene, set once ReplaySaving_Update_helper_8226CCE0 gave it the name
};

// The std::map at 0x82E28C18, keyed by entity.
extern std::map<Entity*, PlayerSight> g_playerSights;

void banjoactor_util_824DA0F8(Entity* entity);  // 0x824DA0F8, opens its name tag for each local player, hidden
void banjoactor_Destroy_helper(Entity* entity); // 0x824DA290, closes its name tags and forgets it
void WorldHook7_helper();                                            // 0x821BCC00
bool WorldHook7_helper_824DA400(Entity* viewer, Entity* target);     // 0x824DA400
struct LevelScript;
bool WorldHook7_helper_82523E08(LevelScript* script, Entity* focus, Entity* target); // 0x82523E08, target in sight
bool Common_util_824D0E80(Profile** player, Challenges** challenges); // 0x824D0E80
