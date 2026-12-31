#pragma once

#include <cstdint>

#include "core/math.h"

struct CollisionContactRecord;
struct CollisionInfo;
struct CollisionSounds;
struct Entity;
struct InlineArray;
struct Object;
struct GameWorld;

// What PhysicsAudio_Update reads of a body in water. On the Xbox it's handed the block these sit in, an entity's
// 0x600 or an MovingPart's 0x180, and reads it at 0x10, 0x14, 0x18 and 0x24.
struct PhysicsWaterState
{
    bool hasBuoyancyAction; // 0x10, whether it has its buoyancy action
    float size;             // 0x14, its size; 4 and up counts as heavy
    float submergedAmount;  // 0x18, how much of it is under water
    int32_t isInWater;      // 0x24, set while it's in water
    const InlineArray* splashPoints; // 0x30, its CollisionSplashPoints, for the effects
};

// The g_physicsSounds entry for a touch at the point: the entity's own, the second one inside its box, or the
// object's answer when it's "findbymsg". -1 for none.
int32_t PhysicsAudio_FindSoundAtPoint(Entity* entity, const CollisionSounds* sounds, Object* part, const Vec4& position,
                           const Vec4& rotation, const Vec4& point); // 0x821C4550

// Whether the sounds are held silent: replay event 59, loading, a cutscene, or just attached.
bool CollisionSounds_IsSilenced(const CollisionSounds* sounds, const Entity* entity); // 0x822A6C38

// Starts the entry's looping cue and sets how many slots of each kind the sounds use.
void CollisionSounds_StartConstantSound(CollisionSounds* sounds, GameWorld* world, int32_t slots,
                          const Vec4& position); // 0x822A66B0

// One step of an entity's collision sounds, from the contacts' records begin to end.
void PhysicsAudio_Update(CollisionSounds* sounds, CollisionInfo* info, Entity* entity, const PhysicsWaterState* water,
                         const CollisionContactRecord* begin, const CollisionContactRecord* end, bool silent,
                         const Vec4& position, const Vec4& rotation, const Vec4& velocity,
                         const Vec4& angularVelocity, const Vec4& soundPosition); // 0x822A6750

// Plays the cue as an impact of the entity's at the point.
void PhysicsObject_TryPlayImpactAudio(Entity* entity, float force, const uint32_t* cue,
                                      const Vec4& point); // 0x822A6A88
void PhysicsObject_PlayWaterSplashAudio(Entity* entity, float size, const Vec4& position); // 0x822A6B48
