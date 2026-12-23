#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/level_script.h"

struct GameWorld;
struct WorldReverb;
struct ScreenDroplets;
struct InstancedBodySet;
struct ReverbZone;
struct ReverbZoneFollow;

// Debug switches only 82221BF0 reads: zones are tested at all, and from the player's camera in place of the body.
extern int32_t g_reverbZonesEnabled;
extern int32_t g_reverbFollowsCamera;

// State 1's tick: the paths, script conditions and events, the viewports' frustums, the hook, then the rest.
void World_StepState_helper_823927E0(GameWorld* world); // 0x823927E0
// Picks the listener reverb from the first zone the player is in, or the block's defaultReverb outside them all.
void World_StepState_helper_82221BF0(WorldReverb* block); // 0x82221BF0
// Whether the position is in the zone, as it stands, or placed by any of follow's frames.
bool World_StepState_helper_822218C8(const WorldReverb* block, const Vec4* position,
                                     const ReverbZone* zone, const ReverbZoneFollow* follow); // 0x822218C8
// Whether the point is in the cylinder standing on origin along axis, widened by margin all round.
bool World_util_8221C380(const Vec4& point, float margin, float radius, float height, const Vec4& origin,
                         const Vec4& axis); // 0x8221C380
// Runs, fades and frees the trails and splats, and has World_StepState_callback draw them for each viewport.
void World_StepState_helper_821BAFF8(ScreenDroplets* droplets, float dt); // 0x821BAFF8
void World_OnLeaving_helper_823146C8(ScreenDroplets* droplets);           // 0x823146C8, clears it
ScreenDroplets* ScreenDroplets_Create();                                  // 0x82313498
void Level_Destroy_helper_823138C0(ScreenDroplets* droplets);             // 0x823138C0, frees it
void World_StepState_callback(void* droplets, int32_t viewport, float left, float right, float top,
                              float bottom); // 0x82313F50
// Steps the wind the membranes read: a gusting strength and a drifting direction.
void World_StepState_helper_82260460(); // 0x82260460
// Copies each body's transform into its four instance vertices.
void World_StepState_helper_822F9DA0(InstancedBodySet* set); // 0x822F9DA0
// Posts the queued messages whose count runs out, then ages the posted events and drops those that expire.
void World_StepState_helper_821C9910(ScriptEventList* list, GameWorld* world); // 0x821C9910
