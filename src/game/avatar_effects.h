#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/state_attack.h"

struct CalloutEffects;
struct Entity;
struct MovingPart;
struct GameWorld;
struct HeatState;

// Explosions, the effects callouts start, and what the avatars share around them.

bool Explosion_Step(Explosion* explosion); // 0x82542750, one step; true once it's over
// Hits everything within the radius of the centre.
void Explosion_HitWithinRadius(Explosion* explosion, const Vec4* centre, float radius,
                                 float strength);             // 0x82542A10
void Explosion_SplashWater(const Explosion* explosion); // 0x82542DE8, its splash once it reaches water
bool RigidBody_PushAtPoint(void* body, const Vec4* point, const Vec4* direction, float scale,
                          float time); // 0x82542860, pushes the body at the point

// The attached effects and emitters callouts started for an entity.
void CalloutEffects_MoveToEntity(Entity* entity, CalloutEffects* effects); // 0x823A7DB0, moves them to the entity
void CalloutEffects_MoveTo(Entity* entity, CalloutEffects* effects, const Vec4* position); // 0x8223C9B0, to the position
void CalloutEffects_PlaceAlong(Entity* entity, CalloutEffects* effects, const Vec4* position,
                          const Vec4* direction); // 0x823A7FB0, moves them there
int32_t CalloutEffects_HasRunning(Entity* entity, const CalloutEffects* effects); // 0x82271610, whether any still runs

void HeatState_Step(HeatState* state, GameWorld* world, const Vec4* position,
                                    Entity* entity); // 0x82548C60, one step
// Whether water covers the probe at the position, or the entity's group counts as covered.
int32_t HeatState_IsInWater(const HeatState* state, GameWorld* world, const Vec4* position,
                                     const Entity* entity); // 0x82549030

// The first movingParts entry whose body has the name, or null; out, when given, gets all of them and it returns null.
MovingPart* avatar_FindPhysicsPartsByName(Entity* entity, const char* name, InlineArray* out); // 0x822ADC78
// Whether a kind 16 entry of the world's 0xB68 record in use has the entity's tag.
int32_t Entity_IsAwaitedByScript(Entity* entity);    // 0x82243EF0
float Entity_GetUnpausedFrameTime(const Entity* entity);           // 0x822BAB60, its frameTime, or 0 while its world holds groups 0 or 1
void Entity_GetSideAxis(const Entity* entity, Vec4* out); // 0x822BA6C0, its x axis without its scale
Entity* Entity_FindBoltHead(Entity* entity);                      // 0x82542E90, the entity of the kind 33 element linkedElementId names
// Whether one of the challenges listed has the level's asset; gives its place and its kind. Null outs are skipped.
int32_t WorldChallenges_FindActOfLevel(const AssetId* level, int32_t* index, uint8_t* kind); // 0x824A2270
