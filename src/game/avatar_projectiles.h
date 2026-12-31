#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar_projectile.h"
#include "game/banjoactor_hit.h"
#include "game/body_actions.h"
#include "game/entity.h"
#include "game/worlds.h"

// The projectiles deriving from entityAvatarProjectile, types 81 to 93. The classes whose getter has no init class
// function fill their table in the getter itself.

// entityAvatarProjectileEgg, 3440 bytes on the Xbox: spins as it flies.
struct ProjectileEgg : AvatarProjectile
{
    float radius;       // 0xD40, its radius
    float launchTime;   // 0xD44, the world's time as it was launched
    Vec4 spin;          // 0xD50, the axis it spins about, and in w how fast
    Vec4 startRotation; // 0xD60, its rotation at the start
};
struct ProjectileEggParams : AvatarProjectileParams
{
    float radius; // 0x260
};
static_assert(sizeof(ProjectileEggParams) == 0x264);

// entityAvatarProjectileEmp, 3408 bytes on the Xbox: goes off where it's fired.
struct ProjectileEmp : AvatarProjectile
{
    float empDuration; // 0xD40, what it sends the vehicles it reaches
    AssetId cue;       // 0xD44, its cue
};
struct ProjectileEmpParams : AvatarProjectileParams
{
    float empDuration; // 0x260
    AssetId cue;       // 0x264
};
static_assert(sizeof(ProjectileEmpParams) == 0x268);

// entityAvatarProjectileCitrusSlick, 3408 bytes on the Xbox: takes the grip off what touches it.
struct ProjectileCitrusSlick : AvatarProjectile
{
    int32_t hasReducedGrip; // 0xD40, set once it took any
    float unkD44;           // 0xD44
    float slipTime;         // 0xD48, for how long
    float gripLeft;         // 0xD4C, the grip left
};
struct ProjectileCitrusSlickParams : AvatarProjectileParams
{
    uint8_t unk260[4];
    float unk264;   // 0x264, unkD44
    float slipTime; // 0x268
    float gripLeft; // 0x26C
};
static_assert(sizeof(ProjectileCitrusSlickParams) == 0x270);

// entityAvatarProjectileClockworkKazooie, 3456 bytes on the Xbox: goes up, circles in on its target, stops and dives.
struct ProjectileClockworkKazooie : AvatarProjectile
{
    float unkD40;          // 0xD40
    float riseTime;        // 0xD44, how long it goes up
    float approachSpeed;   // 0xD48, its top speed on the way to the target
    float arrivalDistance; // 0xD4C, how near above the target is there
    float stopTime;        // 0xD50, how long it stops
    float diveSpeed;       // 0xD54, its speed as it dives
    float turnRate;        // 0xD58, how fast it turns on the way
    float unkD5C;          // 0xD5C
    uint8_t unkD60[0x10];
    float phaseTime;   // 0xD70, the time in the phase
    float circleAngle; // 0xD74, the angle it circles by
    int32_t phase;     // 0xD78, the phase, 0 to 3, sent to the other machines
};
struct ProjectileClockworkKazooieParams : AvatarProjectileParams
{
    float flightSettings[6]; // 0x260, unkD40 to diveSpeed
    float turnRate;          // 0x278, in degrees
    float unk27C;            // 0x27C, unkD5C
};
static_assert(sizeof(ProjectileClockworkKazooieParams) == 0x280);

// entityAvatarProjectileFreezeezy, 3408 bytes on the Xbox.
struct ProjectileFreezeezy : AvatarProjectile
{
    Effect* trailEffect; // 0xD40, the effect that follows it
    AssetId trailAsset;  // 0xD44, what that is
    float freezeTime;    // 0xD48, how long it freezes for
    float refreezeDelay; // 0xD4C, how long until that can be frozen again; nothing sets it
};
struct ProjectileFreezeezyParams : AvatarProjectileParams
{
    AssetId trailAsset;  // 0x260
    float freezeTime;    // 0x264
    float refreezeDelay; // 0x268, g_refreezeDelay
};
static_assert(sizeof(ProjectileFreezeezyParams) == 0x26C);

// entityAvatarProjectileMumboBombo, 3408 bytes on the Xbox: goes off on the first thing it touches.
struct ProjectileMumboBombo : AvatarProjectile
{
    int32_t hasGoneOff; // 0xD40, set once it did
};

// entityAvatarProjectileGrenade, 3408 bytes on the Xbox: bounces off the background first.
struct ProjectileGrenade : ProjectileMumboBombo
{
    int32_t maxBounces;  // 0xD44, the bounce it goes off at
    int32_t bounceCount; // 0xD48, how many so far
};
struct ProjectileGrenadeParams : AvatarProjectileParams
{
    int32_t maxBounces; // 0x260
};
static_assert(sizeof(ProjectileGrenadeParams) == 0x264);

// entityAvatarProjectileGruntbotSpawner, 3424 bytes on the Xbox: leaves one of its objects where it runs out of time.
struct ProjectileGruntbotSpawner : AvatarProjectile
{
    InlineArray objectAssets; // 0xD40, the AssetIds it picks from
};
struct ProjectileGruntbotSpawnerParams : AvatarProjectileParams
{
    AssetId objectAssets[10]; // 0x260, 0 for none
};
static_assert(sizeof(ProjectileGruntbotSpawnerParams) == 0x288);

// entityAvatarProjectileLaser, 3408 bytes on the Xbox: reaches all it hits in one step.
struct ProjectileLaser : AvatarProjectile
{
    float maxLength;     // 0xD40, how far it reaches
    float reachedLength; // 0xD44, how far it did
    float burnTime;      // 0xD48, how long it burns
};
struct ProjectileLaserParams : AvatarProjectileParams
{
    float maxLength; // 0x260
    float burnTime;  // 0x264
};
static_assert(sizeof(ProjectileLaserParams) == 0x268);

// entityAvatarProjectileRustbin, 3568 bytes on the Xbox: sticks to a vehicle and pulls it.
struct ProjectileRustbin : AvatarProjectile
{
    int32_t isStuck;                        // 0xD40, set once it's stuck
    Entity* stuckTo;                        // 0xD44, to what
    GruntbotConstraint constraint;          // 0xD50, what holds it there
    float breakThreshold;                   // 0xDB0, constraint is made with it, endBreakThreshold and thresholdTime
    float endBreakThreshold;                           // 0xDB4
    float thresholdTime;                           // 0xDB8
    float rustDamageInterval;               // 0xDC0, with rustDamageRow and rustCue what it tells the vehicle
    int32_t rustDamageRow;                  // 0xDC4, a row of the world's 0xEA0 table
    GravityModifierAction* gravityModifier; // 0xDC8, its gravity modifier, active until it sticks
    class GravityGunBeam* beam; // 0xDCC, on the other machines the beam to what it's stuck to
    uint32_t rustCue;              // 0xDD0, a cue
    AudioEmitterHandle stuckSound; // 0xDD4, stuckCue's
    AssetId stuckCue;              // 0xDE0, the cue it plays while it's stuck
    AssetId stickCue;              // 0xDE4, and as it sticks
};
struct ProjectileRustbinParams : AvatarProjectileParams
{
    uint8_t unk260[4];
    float breakThreshold;         // 0x264
    float endBreakThreshold;                 // 0x268
    float thresholdTime;                 // 0x26C
    float rustDamageInterval;     // 0x270
    char rustDamageRowName[0x40]; // 0x274, its name in the world's 0xEA0 table
    float unk2B4;                 // 0x2B4
    uint32_t rustCue;             // 0x2B8
    AssetId stuckCue;             // 0x2BC
    AssetId stickCue;             // 0x2C0
};
static_assert(sizeof(ProjectileRustbinParams) == 0x2C4);

// entityAvatarProjectileTorpedile, 3408 bytes on the Xbox: turns toward its target.
struct ProjectileTorpedile : AvatarProjectile
{
    float turnRate;  // 0xD40, how fast it turns, 0 for it to tumble instead
    float seekRange; // 0xD44, twice how far it looks for a target
    float seekDelay; // 0xD48, the time until it looks
};
struct ProjectileTorpedileParams : AvatarProjectileParams
{
    uint8_t unk260[4];
    float turnRate;  // 0x264, in degrees
    float seekRange; // 0x268
};
static_assert(sizeof(ProjectileTorpedileParams) == 0x26C);

// entityAvatarProjectileWeldarsBreath, 3424 bytes on the Xbox: a growing sphere of fire.
struct ProjectileWeldarsBreath : AvatarProjectile
{
    float startRadius;     // 0xD40, its radius at the start
    float endRadius;       // 0xD44, and at the end
    float currentRadius;   // 0xD48, and now
    float burnTime;        // 0xD4C, how long it burns
    float explosionGrowth; // 0xD50, how far past currentRadius the explosion ends
};
struct ProjectileWeldarsBreathParams : AvatarProjectileParams
{
    float startRadius;     // 0x260
    float endRadius;       // 0x264
    float burnTime;        // 0x268
    float explosionGrowth; // 0x26C
};
static_assert(sizeof(ProjectileWeldarsBreathParams) == 0x270);

// What objMsgId_Actor_FindAttackReaction's 0x08 points to: what the actor was hit with.
using AttackReactionSource = ActorHit;
struct AttackReactionMessage : WorldMessage // objMsgId_Actor_FindAttackReaction, 20 bytes on the Xbox
{
    const Entity* asker; // 0x04, who asks
    const AttackReactionSource* source; // 0x08
    int32_t reaction;                   // 0x0C, the answer
    int32_t isAnswered;                 // 0x10, set with it
};

const AvatarProjectileClass* EntityAvatarProjectileCitrusSlick_GetClass();      // 0x82411DB0
const AvatarProjectileClass* EntityAvatarProjectileClockworkKazooie_GetClass(); // 0x82412268
const AvatarProjectileClass* EntityAvatarProjectileEgg_GetClass();              // 0x82413818
const AvatarProjectileClass* EntityAvatarProjectileEmp_GetClass();              // 0x82414108
const AvatarProjectileClass* EntityAvatarProjectileFreezeezy_GetClass();        // 0x82414468
const AvatarProjectileClass* EntityAvatarProjectileGrenade_GetClass();          // 0x82415420
const AvatarProjectileClass* EntityAvatarProjectileGruntbotSpawner_GetClass();  // 0x82415940
const AvatarProjectileClass* EntityAvatarProjectileLaser_GetClass();            // 0x82415B58
const AvatarProjectileClass* EntityAvatarProjectileLiquidSquirter_GetClass();   // 0x824160D0
const AvatarProjectileClass* EntityAvatarProjectileMumboBombo_GetClass();       // 0x824163E0
const AvatarProjectileClass* EntityAvatarProjectileRustbin_GetClass();          // 0x82418250
const AvatarProjectileClass* EntityAvatarProjectileTorpedile_GetClass();        // 0x82419450
const AvatarProjectileClass* EntityAvatarProjectileWeldarsBreath_GetClass();    // 0x8241A030
