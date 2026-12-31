#pragma once

#include <cstdint>

#include "core/math.h"

struct CollisionContact;
struct CollisionContactRecord;
struct CollisionEffects;
struct CollisionSplashState;
struct CollisionInfo;
struct Effect;
struct Entity;
struct PhysicsWaterState;
struct GameWorld;

// What a collision info's contacts and the water do for its effects each step. On the Xbox the position, rotation,
// low, high and velocity go in vector registers.

// Impacts, scrapes, the break-off smoke and splashes, in that order; held keeps new ones from starting.
void CollisionEffects_Update(CollisionEffects* effects, Entity* entity, const CollisionContactRecord* begin,
                                 const CollisionContactRecord* end, const PhysicsWaterState* water, float mass,
                                 const CollisionInfo* info, bool held, const Vec4& position, const Vec4& rotation,
                                 const Vec4& low, const Vec4& high, const Vec4& velocity); // 0x822A2840
void CollisionEffects_StartImpacts(CollisionEffects* effects, Entity* entity, const CollisionContactRecord* begin,
                                 const CollisionContactRecord* end, const CollisionInfo* info, const Vec4& position,
                                 const Vec4& rotation); // 0x822A2C28, impacts
void CollisionEffects_UpdateScrapes(CollisionEffects* effects, Entity* entity, const CollisionContactRecord* begin,
                                 const CollisionContactRecord* end, bool held, const CollisionInfo* info,
                                 const Vec4& position, const Vec4& rotation); // 0x822A31F0, scrapes
void CollisionEffects_UpdateBreakOffSmoke(CollisionEffects* effects, Entity* entity,
                                            const CollisionContactRecord* begin, const CollisionContactRecord* end,
                                            bool held, const CollisionInfo* info, const Vec4& position,
                                            const Vec4& rotation); // 0x822A3A90
void CollisionSplashState_Update(CollisionSplashState* target, const PhysicsWaterState* water, const Entity* entity,
                                 float mass, const Vec4& position, const Vec4& rotation, const Vec4& velocity,
                                 const Vec4& low, const Vec4& high); // 0x8221E6C0, the wake and the splash going in
void CollisionSplashState_SplashOnEntry(CollisionSplashState* target, GameWorld* world, float strength,
                                 const Vec4& position, const Vec4& velocity, const Vec4& low,
                                 const Vec4& high); // 0x822A4048, that splash, and its drops on near viewports
// Ripples and splashes within the radius of the point, unless it did so less than the delay ago.
void CollisionSplashState_SpawnSplashes(CollisionSplashState* target, GameWorld* world, float radius, float delay,
                                 const Vec4& position, const Vec4& velocity); // 0x822A4B18

// The surface the entity's body has at the contact, a "surface_fx" row; info may be null.
uint8_t Entity_GetSurfaceAtContact(Entity* entity, void* body, uint32_t part, const CollisionContact* contact,
                            const CollisionInfo* info); // 0x822A0B00
// Which of the two surfaces show an effect, by the entity's answer to message 38 or by the surfaces' priorities;
// playOther is only changed when set.
void Entity_ChooseSurfaceEffects(Entity* entity, uint8_t own, uint8_t other, int32_t* playOwn, int32_t* playOther,
                            int32_t scrape, int32_t strong, const CollisionContact* contact); // 0x822A2B10
bool Entity_SpawnImpactEffect(Entity* entity, Effect** slot, uint8_t surface, const CollisionContact* contact,
                                 const Vec4& axis); // 0x822A3128, false when the surface has no impact effect
bool Entity_SpawnScrapeEffect(Entity* entity, Effect** slot, uint8_t surface, int32_t fast, const Vec4* axis,
                                 const CollisionContact* contact); // 0x822A3F70, likewise its scrape effect
