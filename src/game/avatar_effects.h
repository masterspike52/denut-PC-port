#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/state_attack.h"

struct CalloutEffects;
struct Entity;
struct Entity_758;
struct GameWorld;
struct HeatState;

// Explosions, the effects callouts start, and what the avatars share around them.

bool Common_util_82542750(Explosion* explosion); // 0x82542750, one step; true once it's over
// Hits everything within the radius of the centre.
void Common_util_helper_82542A10(Explosion* explosion, const Vec4* centre, float radius,
                                 float strength);             // 0x82542A10
void Common_util_helper_82542DE8(const Explosion* explosion); // 0x82542DE8, its splash once it reaches water
bool Common_util_82542860(void* body, const Vec4* point, const Vec4* direction, float scale,
                          float time); // 0x82542860, pushes the body at the point

// The attached effects and emitters callouts started for an entity.
void Common_util_823A7DB0(Entity* entity, CalloutEffects* effects); // 0x823A7DB0, moves them to the entity
void Common_util_8223C9B0(Entity* entity, CalloutEffects* effects, const Vec4* position); // 0x8223C9B0, to the position
void Common_util_823A7FB0(Entity* entity, CalloutEffects* effects, const Vec4* position,
                          const Vec4* direction); // 0x823A7FB0, moves them there
int32_t Common_util_82271610(Entity* entity, const CalloutEffects* effects); // 0x82271610, whether any still runs

void UsesStr_weldarsbreath_82548C60(HeatState* state, GameWorld* world, const Vec4* position,
                                    Entity* entity); // 0x82548C60, one step
// Whether water covers the probe at the position, or the entity's group counts as covered.
int32_t UsesStr_weldarsbreath_helper(const HeatState* state, GameWorld* world, const Vec4* position,
                                     const Entity* entity); // 0x82549030

// The first movingParts entry whose body has the name, or null; out, when given, gets all of them and it returns null.
Entity_758* avatar_FindPhysicsPartsByName(Entity* entity, const char* name, InlineArray* out); // 0x822ADC78
// Whether a kind 16 entry of the world's 0xB68 record in use has the entity's tag.
int32_t entityStrategyNPC_util_82243EF0(Entity* entity);    // 0x82243EF0
float Common_util_822BAB60(const Entity* entity);           // 0x822BAB60, its frameTime, or 0 while its world holds groups 0 or 1
void Common_util_822BA6C0(const Entity* entity, Vec4* out); // 0x822BA6C0, its x axis without its scale
Entity* Group82542E90(Entity* entity);                      // 0x82542E90, the entity of the kind 33 element linkedElementId names
// Whether one of the challenges listed has the level's asset; gives its place and its kind. Null outs are skipped.
int32_t Common_util_824A2270(const AssetId* level, int32_t* index, uint8_t* kind); // 0x824A2270
