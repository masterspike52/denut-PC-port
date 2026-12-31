#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

#include "assets/d3d_texture.h"
#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/anim_player.h"
#include "game/collision_info.h"
#include "game/entity_phantom.h"
#include "game/model_instance.h"
#include "game/water_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// Entity, what moves in a world, and the records it's made of: its parts, and what each class keeps in it.

struct Array;
struct Entity;
struct LevelFillers;
struct LevelWaterHit;
struct VehicleBlock;

// One sound point of an entity; 20 bytes on the Xbox.
struct EntityAudioPoint
{
    AudioEmitterHandle sound; // 0x00, laid out as EntitySound, which it overlays
    uint8_t unk0C;
    uint8_t unk0D;
    uint16_t bone;   // 0x0E, 0xFFFF for the entity's own position
    void* modelNode; // 0x10
};
// What ActorBody::flags points to; ActorBody_CanAttack tests its flag bytes.
struct ActorBodyFlags
{
    uint8_t flags0;  // 0x00, the flags run on from here, in the order of kActorBodyFlagNameTable's names
    uint8_t flags8;  // 0x01
    uint8_t flags16; // 0x02
    uint8_t flags24; // 0x03
    uint8_t flags32; // 0x04
    uint8_t flags40; // 0x05
    uint8_t flags48; // 0x06, World_LateStepEntities tests 0x40
    uint8_t flags56; // 0x07, WorldPlayers_UpdateGroundSpeeds sets 0x02 while the vehicle is over a marked texel
    uint8_t flags64; // 0x08
    uint8_t flags72; // 0x09
    uint8_t unk0A;
    uint8_t flags88; // 0x0B, objective kind 1 sets 0x40 at its start and clears it when the player finishes
    uint8_t flags96; // 0x0C
};
// The last 25 vectors kept at ActorBody's 0x4D0; nextIndex is where the next one goes.
struct ActorVelocityHistory
{
    int32_t nextIndex;       // 0x00
    int32_t isFull;          // 0x04, set once all 25 have been written
    float velocities[25][3]; // 0x08
    float moved[3];          // not in the original, like time: what the next one is made from, once a 30th has passed
    float time;
};
// A state's entry, 136 bytes on the Xbox, sorted by name.
struct ActorBodyStateEntry
{
    char name[0x40];          // 0x00, its actorBodyStateId_ name
    AssetId stateParams;      // 0x40, params of an object to make
    AssetId moveParams;       // 0x44, likewise
    char animationName[0x40]; // 0x48, the animation to play, or empty
};
struct ActorBodyStateTable
{
    uint32_t count;                // 0x00, the count
    const ActorBodyStateEntry* states; // 0x04
};
// What holds an entity to a vehicle or another entity, 96 bytes on the Xbox.
struct GruntbotConstraint
{
    struct Entity* heldEntity; // 0x00, the entity held
    void* holder;              // 0x04
    struct Entity* target;     // 0x08, what it's held to
    struct VehicleBlock* targetBlock; // 0x0C, the block of that vehicle it's held to, or null
    int32_t isBreakable;     // 0x10, to thresholdTimeLeft what GruntbotConstraint_Attach is given
    float breakThreshold;    // 0x14
    float endBreakThreshold; // 0x18
    float currentThreshold;  // 0x1C, breakThreshold at first
    float thresholdTime;     // 0x20
    float thresholdTimeLeft; // 0x24, thresholdTime at first
    uint8_t unk28[8];
    Vec4 localPoint; // 0x30, the point it's held at, in target's space from the block
    uint8_t unk40[4];
    HavokReferencedObject* constraint;    // 0x44, the constraint while it holds
    HavokReferencedObject* breakableData; // 0x48, its breakable data, or null
    int32_t isDone;        // 0x4C, a rust ball sets it as it's done
    int32_t needsRemake;   // 0x50, set for the constraint to be made again
    float unbreakableTime; // 0x54, the time it can't break for
    class GravityGunBeam* beam; // 0x58, its beam
    float unk5C;                // 0x5C, the largest float at first
};
// What ActorBody::attackPoints points to: its model's hit points, 40 bytes on the Xbox.
struct ActorAttackPoints
{
    int32_t activeCount; // 0x00, how many are active
    int32_t pointCount;  // 0x04, how many it has
    struct Item          // 24 bytes on the Xbox
    {
        float position[3]; // 0x00, where it is
        uint16_t isActive; // 0x0C, set while it's active
        uint16_t flags;    // 0x0E, 1 unless the event that made it active said otherwise
        float radiusScale; // 0x10, 1 likewise
        const uint8_t* modelEntry; // 0x14, its entry in the model's list
    }* points;               // 0x08
    InlineArray hits;        // 0x0C, the entities hit, with a time each
    int32_t defersRemovals;  // 0x20, set for the ones that go to be kept in deferredRemovals
    Array* deferredRemovals; // 0x24
};
// What ActorBody::mover points to.
struct ActorRigidMover
{
    uint8_t unk00[4];
    int32_t isAtRest;   // 0x04
    int32_t deathState; // 0x08, 89
    uint8_t unk0C[4];
    GruntbotConstraint constraint; // 0x10
    struct Entity* followedEntity; // 0x70, an entity it goes by, moved to constraint's as a vehicle merges or breaks up
    uint8_t unk74[0xC];
    Vec4 followPoint;               // 0x80
    HavokReferencedObject* action; // 0x90, an hkpAction
    int32_t actionHoldCount;       // 0x94
    int32_t deletesAction;         // 0x98
    uint8_t unk9C[4];
    struct HavokActionMouseSpring* positionSpring; // 0xA0, its "Stabiliser MouseSpring"
    float springStrength;                          // 0xA4, from its params, as turnStrength and turnDamping
    uint8_t unkA8[8];
    Vec4 goalPosition;       // 0xB0
    int32_t hasGoalPosition; // 0xC0
    uint8_t unkC4[0xC];
    class HavokActionAngularDashpot* rotationDashpot; // 0xD0, its "Stabiliser AngularDashpot"
    float turnStrength;                               // 0xD4
    float turnDamping;                                // 0xD8
    uint8_t unkDC[4];
    Vec4 goalRotation;       // 0xE0, a rotation quaternion while hasGoalRotation is set
    int32_t hasGoalRotation; // 0xF0
    uint8_t unkF4[0xC];
    float throttle; // 0x100 to 0x110, what the Spec-O-Spy's move asks for: throttle, pitch, yaw, roll and lift
    float pitch;    // 0x104
    float yaw;      // 0x108
    float roll;     // 0x10C
    float lift;     // 0x110
    uint8_t specospyParams[0xB0]; // 0x114, a copy of the asset entityMoveSpecOSpy's params name
    uint8_t unk1C4[0x324 - 0x1C4];
    class SpecospyAction* specospyAction; // 0x324, its Spec-O-Spy action while its body is in a world
    int32_t isPowered; // 0x328, set by actorState's init while ActorBody::bodyMode is 1, 3 or 4
    uint8_t unk32C[4];
    int32_t avoidsObstacles; // 0x330
    uint8_t unk334[0xC];
    Vec4 avoidPush;           // 0x340
    float avoidLift;          // 0x350, actorBody_UpdateAvoidance avoids what's ahead by avoidPush to avoidTurn
    float avoidPitch;         // 0x354
    float avoidTurn;          // 0x358
    int32_t avoidStepsLeft;   // 0x35C, 0 or 1 at random as flying sets avoidsObstacles; the steps until it looks again
    int32_t hasSphere;        // 0x360, from its params
    int32_t usesSphere;       // 0x364
    int32_t sphereUseChanged; // 0x368
    uint8_t unk36C[4];
    Vec4 sphereCentre;  // 0x370, where its body's sphere sits, scaled by its entity's scaleZ
    float sphereRadius; // 0x380, and the sphere's radius
    HavokReferencedObject* modelShape;  // 0x384, its model's shape
    HavokReferencedObject* sphereShape; // 0x388, the sphere, moved to sphereCentre
    HavokReferencedObject* listShape;   // 0x38C, the list of both
    int32_t playsImpactCallout; // 0x390, set while hard contacts play callout 158
    float impactCalloutDelay;   // 0x394, the time to the next
    float impactCalloutChance;  // 0x398, how likely one plays; each makes it less so
    uint8_t unk39C[4];
};
// What an entity's callout started, 104 bytes on the Xbox.
struct CalloutEffects // 0x821B6020
{
    int32_t attachedFxCount;  // 0x00, the AvatarAttachedFx ids in attachedFxIds
    int32_t attachedFxIds[8]; // 0x04
    int32_t effectCount;      // 0x24, the entries in effects
    struct
    {
        struct Effect* effect;                  // 0x00
        const struct ModelNode* point; // 0x04, the point it follows, or null for the entity itself
    } effects[8]; // 0x28
};
// How hot a thing is, stepped from what touches it by HeatState_Step, 96 bytes on the Xbox.
struct HeatState
{
    struct Entity* owner; // 0x00, whose it is
    int32_t isHot;             // 0x04, set while it's hot
    float changeProgress;      // 0x08, how far it is toward changing over, 0 to 1
    int32_t isChanging;        // 0x0C, set by a step that heat or water worked on
    int32_t isInFlames;        // 0x10, set when the probe went through surface 12, lava
    int32_t touchesSwamp;     // 0x14, likewise 11, swamp
    float breathHitTimeLeft;   // 0x18, the time left of a "weldarsbreath" hit
    float freezeTimeLeft;      // 0x1C, the time left at freezeChangeTime's rate
    float liquidHitTimeLeft;   // 0x20, the time left of a liquid's hit
    float probeRadius;         // 0x24, the probe's radius
    float depthShare;          // 0x28, 0.5
    int32_t startsHot;         // 0x2C, isHot at the start
    float breathChangeTime;    // 0x30, seconds to change over by each cause, 0 for none
    float flamesChangeTime;    // 0x34
    float selfHeatTime;        // 0x38
    float liquidHitChangeTime; // 0x3C
    float waterChangeTime;     // 0x40
    float freezeChangeTime;    // 0x44
    float burnOutTime;         // 0x48
    float recoverTime;         // 0x4C
    int32_t wasHitByLiquid;    // 0x50, set by objMsgId_Avatar_HitByLiquid, cleared each step
    int32_t hasChangedOver;    // 0x54, set by the step it changed over in
    int32_t breathDamageRow;   // 0x58, "weldarsbreath" in the world's 0xEA0 table, or -1
    int32_t liquidDamageRow;   // 0x5C, and "liquidsquirter"
};
// What ActorBody::buddy points to, 216 bytes on the Xbox: the animations a banjoactorBody carries things with.
struct BuddyCarryAnimSet
{
    int32_t phase;           // 0x00, 1 at rest, 2 as it starts one, 3 while it holds it, 4 as it ends
    int32_t playedSet;       // 0x04, what it plays: 1 usualAnims, 2 secondStart, 3 carryKind's carry, 4 tightropeStart
    int32_t wantedSet;       // 0x08, the one it's told to play, 0 for none
    int32_t carryKind;       // 0x0C, the carry's kind: 0 to 4
    uint8_t hideValue;       // 0x10, model values that hide what it holds things with
    uint8_t carryHideValue;  // 0x11
    uint8_t isHidden;        // 0x12, what they are to be
    uint8_t isCarryHidden;   // 0x13
    uint8_t holdCount;       // 0x14, a count
    uint8_t heldByFlags;     // 0x15, set while its flags hold holdCount up
    uint8_t heldByObject;    // 0x16, set while a held object does
    uint8_t hidesForCarry;   // 0x17
    uint8_t fadesAfterStart; // 0x18
    char dizzyAnimation[0x40]; // 0x19, the animation a dizzy state has it play
    uint8_t unk59;
    uint16_t usualCount; // 0x5A, how many of usualAnims it has
    uint16_t usualIndex; // 0x5C, which of usualAnims it's at
    uint8_t unk5E[2];
    struct
    {
        const struct EntityAnimEntry* start; // 0x00, how it starts
        const struct EntityAnimEntry* loop;  // 0x04, goes on
        const struct EntityAnimEntry* end;   // 0x08, and ends
    } usualAnims[3]; // 0x60
    const struct EntityAnimEntry* disabledStart;   // 0x84
    const struct EntityAnimEntry* secondStart;     // 0x88
    const struct EntityAnimEntry* carryStart;      // 0x8C, "carry"
    const struct EntityAnimEntry* horizontalStart; // 0x90, "carryhoriz"
    const struct EntityAnimEntry* ledgeStart;      // 0x94, "carryledge"
    const struct EntityAnimEntry* tightropeStart;  // 0x98, "tightrope"
    const struct EntityAnimEntry* carryLoop;       // 0x9C, those it goes on with
    const struct EntityAnimEntry* horizontalLoop;  // 0xA0
    const struct EntityAnimEntry* ledgeLoop;       // 0xA4
    const struct EntityAnimEntry* swimLoop;        // 0xA8, "carryswimsurface"
    int32_t walkIndex;       // 0xAC, which of walkLoops it plays
    int32_t wantedWalkIndex; // 0xB0, and which it's to play
    int32_t walkCount;       // 0xB4, how many it has
    const struct EntityAnimEntry* walkLoops[5]; // 0xB8, "carrywalk"
    const struct EntityAnimEntry* secondEnd; // 0xCC, the one it plays with playedSet at 2
    const struct EntityAnimEntry* carryEnd;  // 0xD0, and with it at 3
    const struct EntityAnimEntry* ledgeEnd;  // 0xD4, and with carryKind at 2 too
};
struct ActorHitAnimation // in ActorHitReactions's asset
{
    float angle;            // 0x00, the angle, in degrees
    uint32_t animationName; // 0x04, the animation's name's address
};
// What ActorBody::hitReactions points to.
struct ActorHitReactions
{
    int32_t hitAnimationCount; // 0x00, the animations it has for being hit from an angle
    uint32_t hitAnimations;    // 0x04, their ActorHitAnimation entries' address
    int32_t deathWallAction; // 0x08, what it does as it's knocked into a wall while it dies; 1 and 2 take it out
    float deathWallChance;   // 0x0C, how likely that is
    uint8_t unk10[8];
    float particleScale;   // 0x18, scales the particles of being hit
    uint8_t unk1C[4];
    uint8_t turnsToAttacker; // 0x20, set, a hit turns it to who hit it
    uint8_t rousesWhenHit;   // 0x21, clear, a drone isn't roused by its entity being hit
    uint8_t staysWhenDead;   // 0x22, set, its entity stays in the world once it has died
    uint8_t unk23;
    float throwScale;         // 0x24, scales how fast a hit of kind 1 throws it
    uint8_t usesBoxDirection; // 0x28, set, the way it's hit from goes by its grid box
};
// What an entity's body points to: its actorBody object.
struct ActorBody : Object
{
    struct Entity* entity; // 0x30, the entity it belongs to
    uint8_t ignoresRootMotion;  // 0x34, while set its animation's root doesn't move it
    uint8_t hasAnimationSuffix; // 0x35, set while animationSuffix names a suffix for its state animations
    char animationSuffix[0x1A]; // 0x36
    Vec4 facedPosition;               // 0x50
    AssetId eventParticles;           // 0x60, those actorBody_SpawnEventParticles plays while the world's flags have bit 0
    AssetId underwaterEventParticles; // 0x64, and those it plays with flag 91 set and 17 clear
    uint8_t unk68[4];
    uint8_t knockedDownCount; // 0x6C
    uint8_t attackingCount;   // 0x6D
    uint8_t stunnedCount;     // 0x6E
    uint8_t unk6F;
    int32_t targetFlags;  // 0x70, the kind of its grid box
    int32_t hasTargetBox; // 0x74, set: it has a grid box
    float noAttackTime; // 0x78, how long it won't attack for
    uint8_t unk7C[4];
    float reachPastRadius; // 0x80, how far it reaches past its radius, scaled by its entity's scaleZ
    float unk84;           // 0x84
    float unk88;           // 0x88
    int32_t attackDamageRow; // 0x8C
    const char* currentAttack; // 0x90, the attack state's name for its attack; cleared on a state change
    uint8_t unk94[0xC];
    int32_t cameraMode;         // 0xA0, a state's params' cameraMode while it lasts
    int32_t previousCameraMode; // 0xA4, cameraMode before that
    int32_t cameraModeOverride; // 0xA8
    int32_t placesCamera;       // 0xAC, while set an objective that lets go of it sets cameraJumps and releasesCamera
    Vec4 cameraPosition;        // 0xB0, a position ActorBody_SetCameraPlacement hands it with placesCamera
    Vec4 cameraRotation;        // 0xC0, and a rotation
    int32_t cameraJumps;        // 0xD0
    int32_t releasesCamera;     // 0xD4
    int32_t firstPersonCamera;  // 0xD8, set, cameraModeOverride is 10 while the player edits nothing
    uint8_t unkDC[4];
    AssetId dizzyEffectTexture; // 0xE0, the texture dizzyEffect is made with
    class CirclingSpritesEffect* dizzyEffect; // 0xE4, the effect it shows while flag 31 is set
    int32_t unkE8; // 0xE8
    float health;    // 0xEC
    float maxHealth; // 0xF0
    int32_t regeneratesHealth; // 0xF4
    float regenerationDelay; // 0xF8
    float regenerationTime;  // 0xFC, how long health takes to refill; 1.5 when not positive, 4 while isRecovering
    int32_t isRecovering;      // 0x100, set, state 13 holds the player's playerScores entry's finishWait at 1
    int32_t holdsRegeneration; // 0x104
    int32_t regeneratesFaster; // 0x108, set: health refills 2.5 times as fast until it's full
    uint8_t unk10C[4];
    int32_t flagCount;     // 0x110, how many flags it has, and in how many bytes
    int32_t flagByteCount; // 0x114
    ActorBodyFlags* flags;    // 0x118, points to flagBytes
    ActorBodyFlags flagBytes; // 0x11C
    uint8_t unk129[3];
    float lastFloorPosition[3]; // 0x12C, where it was when flag 63 was last set
    float slideTime;            // 0x138
    uint8_t unk13C[4];
    CastHit contacts[4]; // 0x140, what it touches; with 0 the ground and 2 the water's surface
    Vec4 knockDownVelocity;    // 0x340, the velocity it was last knocked down with
    int32_t medium;            // 0x350, set by a state whose params' noGravity and setsWaterMedium are
    uint16_t knockDownCount;   // 0x354, counts knock-downs, as does knockDownsInARow
    uint16_t knockDownsInARow; // 0x356
    int32_t recentHitCount;    // 0x358, cleared once recentHitTime runs out
    float recentHitTime;       // 0x35C
    int32_t unk360;            // 0x360
    float dizzyTime;           // 0x364, how long its dizziness lasts
    uint8_t unk368[4];
    float lieTime;   // 0x36C, a knock-down sets it to 1
    Vec4 ledgePoint;    // 0x370, the ledge actorState_ChangeOnReachingLedge found: three vectors
    Vec4 ledgeNormal;   // 0x380
    Vec4 ledgeEdge;     // 0x390
    int32_t ledgeFound; // 0x3A0, set once they are
    void* ledgeBody;    // 0x3A4, found with them: what the ledge is on
    uint8_t unk3A8[8];
    int32_t impactSurface;    // 0x3B0, the surface it was knocked onto, picking its impact callout
    int32_t noCollisionCount; // 0x3B4, a count; while set the human body skips its collision
    uint8_t unk3B8[8];
    Vec4 unk3C0;    // 0x3C0, a mind stuck on a wall gives up on a point close by while it isn't zero
    uint8_t unk3D0; // 0x3D0
    uint8_t unk3D1;
    uint8_t unk3D2; // 0x3D2
    uint8_t unk3D3[0xD];
    uint8_t checksDeepWater; // 0x3E0, with waterWatchCount set actorBody_UpdateIsUnderwater keeps isUnderwater
    uint8_t waterWatchCount; // 0x3E1
    uint8_t isUnderwater;    // 0x3E2, set while it's far enough under the water of contacts[2]
    uint8_t unk3E3;
    float deepWaterDepth; // 0x3E4, how deep that is
    float floatDepth;     // 0x3E8, how far under the water's surface it floats
    int32_t damageEffectsShown; // 0x3EC, set while its "damaged" locators' effects play
    int32_t wantsDamageEffects; // 0x3F0, what damageEffectsShown is to become
    float freezeTimeLeft; // 0x3F4, the time left of freezing
    float frozenTimeLeft; // 0x3F8, and of being frozen
    float thawSpeed;      // 0x3FC, how fast frozenTimeLeft runs down, 1 after each step
    float thawTimeLeft;   // 0x400, the time left of thawing
    int32_t buddyRestartsAfterThaw; // 0x404
    class FxEffectFrozen* frozenEffect; // 0x408
    int32_t freezePhase; // 0x40C, at 3 a frozen effect on the entity shatters its crystals
    float animationSpeedBefore; // 0x410, its animations' speed before it froze, -1 for none
    uint8_t unk414[0xC];
    float invulnerableReleaseDelay; // 0x420, once it runs out actorBody_RemoveInvulnerability steps all of invulnerableCounts
    uint8_t invulnerableCounts[6]; // 0x424, counters actorBody_RemoveInvulnerability and 8227B178 step
    uint8_t unk42A[6];
    Vec4 hitPush;                       // 0x430, the way it was last hit, as hard as it was
    struct ActorHitReactions* hitReactions; // 0x440
    struct Entity* attacker;       // 0x444, the avatar that last hit it
    struct Entity* attackingActor; // 0x448
    struct Entity* blamedEntity;   // 0x44C
    struct Entity* flipper;        // 0x450
    uint8_t hasRecoveredFromHit;    // 0x454
    uint8_t dyingSent; // 0x455, set once objMsgId_Actor_Dying has gone out for it
    uint8_t unk456[2];
    int32_t hitKind;     // 0x458, the kind of that hit
    int32_t damageTaken; // 0x45C, and what it took
    struct ActorAttackPoints* attackPoints; // 0x460, its model's hit points, or null when it has none
    int32_t attackPointHits;    // 0x464
    uint8_t leftStickByCamera;  // 0x468
    uint8_t rightStickByCamera; // 0x469
    uint8_t noInputCount;       // 0x46A
    uint8_t noInputThisStep;    // 0x46B
    float targetVelocity[3]; // 0x46C, the velocity its moves head for
    float groundVelocity[3]; // 0x478, added to its velocity as a jump starts
    struct Object* move; // 0x484, the object its state entry's moveParams makes
    float gravityScale;          // 0x488, scales the world's gravity
    float minVelocityY;          // 0x48C, the lowest its velocity's y goes
    float baseRunSpeed;          // 0x490, Boggy's speed upgrades set it and runSpeed from stat 1 on
    float runSpeed;              // 0x494
    float speedScale;            // 0x498, with speedLimitScale a scale on its speeds
    float speedLimitScale;       // 0x49C
    float carrySpeedScale;       // 0x4A0, its speed in mode 2, times runSpeed too
    float flySpeed;              // 0x4A4, and in mode 1
    float swimSpeed;             // 0x4A8, and this from stat 9 on
    float surfaceSwimSpeed;      // 0x4AC, and this from stat 5 on
    float velocityGainBefore;    // 0x4B0, velocityGain and maxAcceleration before a state changed them
    float maxAccelerationBefore; // 0x4B4
    float velocityGain;          // 0x4B8, how sharply its velocity closes on targetVelocity
    float maxAcceleration;       // 0x4BC, the most it accelerates
    int32_t accelerationPushCount; // 0x4C0
    float rootMotionAngles[3]; // 0x4C4, angles its animation's root motion is turned by
    ActorVelocityHistory velocityHistory; // 0x4D0
    float lastMovement[3]; // 0x604, how far its last step took it
    int32_t stoodStill;    // 0x610, set when the step before didn't move it
    float turnRecords[6][3];  // 0x614, turn records: the slowest and fastest step and the gain
    uint16_t turnRecordIndex; // 0x65C, its pitch's record; its yaw's and roll's are 2 and 4 on
    uint16_t turnsByRecords;  // 0x65E, set while it turns by them
    ActorBodyStateTable states; // 0x660
    const ActorBodyStateEntry* stateEntry; // 0x668, the current state's entry
    struct Object* stateObject;   // 0x66C, the object its stateParams makes
    int32_t state;            // 0x670, a state; WorldPlayers_UpdateGroundSpeeds singles out 150-153 and 156-161
    int32_t insertState;      // 0x674, the state to change to once it's in a world
    int32_t startState;       // 0x678, the three states its params name; insertState gets the first, as does a reset
    int32_t airStartState;    // 0x67C
    int32_t waterStartState;  // 0x680
    int32_t bodyMode;         // 0x684, its mode, from its state's params
    int32_t previousBodyMode; // 0x688, the mode before
    int32_t wantedBasis;      // 0x68C, picks which of three states the SetStateForWantedBasis goals change to
    uint8_t isTilted;         // 0x690, from its state's params
    uint8_t awaitsSafeChange; // 0x691, set while a goal waits for a state change to be safe
    uint8_t isChangingState;  // 0x692, set while a state change runs
    uint8_t unk693;
    uint8_t holdsCounters;    // 0x694, while set and counterHoldCount clear counterHoldTimeLeft counts down
    uint8_t counterHoldCount; // 0x695
    uint8_t unk696[2];
    float counterHoldTimeLeft; // 0x698
    float counterHoldTime;     // 0x69C
    int32_t floorSurface; // 0x6A0, the surface it's on, picking its footstep callouts
    int32_t floorFlags;   // 0x6A4
    int32_t unk6A8;       // 0x6A8
    int32_t fxObjectType; // 0x6AC, an object type
    uint8_t unk6B0[8];
    int32_t timersRun; // 0x6B8, set while any of the timers from abilityDelays to noInputTime run
    float abilityDelays[8]; // 0x6BC
    float noInputTime; // 0x6DC
    float spinAxis[3]; // 0x6E0, the axis bone spinBone spins about
    int32_t spinBone; // 0x6EC, 255 for none
    float spinSpeed; // 0x6F0, its speed
    float spinAngle; // 0x6F4, and its angle
    struct ActorCapsule* capsule; // 0x6F8
    int32_t isUnpushed;  // 0x6FC, while it or wasUnpushed is set nothing pushes its capsule
    int32_t wasUnpushed; // 0x700
    ActorRigidMover* mover; // 0x704
    uint8_t physicsKind; // 0x708, set when the entity's own rigidBody is its body rather than capsule's
    uint8_t sizeKind;    // 0x709
    uint8_t unk70A[2];
    float height;            // 0x70C, scaled by its entity's modelScale and scaleY
    float radius;            // 0x710, scaled by its entity's modelScale and scaleZ
    float scaleVariation;    // 0x714, how much its scale may vary by at random
    float effectRadiusScale; // 0x718, a scale on its entity's radiusScale
    int32_t unk71C; // 0x71C
    int32_t unk720; // 0x720
    uint8_t unk724[0xC];
    int32_t noSlideCount;   // 0x730
    int32_t slideRestarted; // 0x734, set as slideAmount starts over
    int32_t isInAttackState;         // 0x738
    float slideAmount;      // 0x73C, from 0 to 0.5 actorBody_ApplySlideAmount scales its speedLimitScale by it
    void* climbPole;        // 0x740, the climb pole actorState_ChangeOnReachingClimbPole found
    float climbPoleHeight;  // 0x744, found with it
    float climbPoleReachUp; // 0x748, how far over its position it looked
    CalloutEffects slideEffects; // 0x74C, what callout 64 started as it slid
    int32_t slideEffectsRun;     // 0x7B4, set while that runs
    float slideCalloutDelay;     // 0x7B8, the time to its next callout 66
    struct LevelTube* tightrope; // 0x7BC, the tightrope actorState_ChangeOnTouchingTightrope found
    float alongTightrope;        // 0x7C0, how far along it that is, 0 to 1
    int32_t jumpedOntoTightrope; // 0x7C4, set when it jumped onto it
    int32_t tracksFallStart;     // 0x7C8, set while fallStartPosition is there
    float fallStartPosition[3];  // 0x7CC, where the fall started
    float contactHitDelay;       // 0x7D8, while it runs only a kind of hit over lastContactHitKind gets to it
    int32_t ignoresContactHits;  // 0x7DC, while set what it touches doesn't hit it
    int32_t lastContactHitKind;  // 0x7E0, the kind of its last hit by touch
    int32_t hasJumpGoal;         // 0x7E4, set while a jump heads for jumpGoal
    float jumpGoal[3];           // 0x7E8
    uint8_t pickUpPhase;   // 0x7F4, 1 as it asks to hold pickUpEntity over the network, 2 once it may, else 0
    uint8_t mayPickUp;     // 0x7F5
    uint8_t askedToPickUp; // 0x7F6, set once it has asked
    uint8_t unk7F7;
    void* pickUpBody;   // 0x7F8, what actorState_PickUpOrLetGo found to use
    struct Entity* pickUpEntity; // 0x7FC, the entity of pickUpBody
    struct BuddyCarryAnimSet* buddy; // 0x800
    AssetId rideAsset;          // 0x804, the vehicle it rides, made as it goes into a world
    struct Entity* rideVehicle; // 0x808, that vehicle
    uint8_t unk80C[0x10];
    int32_t rideDamageRowBefore; // 0x81C, rideVehicle's collision row from before it was hidden
    struct Object* rideObject; // 0x820, rideVehicle, or its block when it's a single one
    int32_t gymLevels[3]; // 0x824, the speed, stamina and strength levels bought at Boggy's gym, 0 to 3
    int32_t canBeSuckedUp;       // 0x830, from its params: set, it can be sucked up
    int32_t leapsWithoutTurning; // 0x834, from them too
    int32_t damageColumn;        // 0x838, its column in the world's 0xEA0 table's damage values, -1 for none
};
// Havok's character rigid body (vtable 0x82115C30), 48 bytes on the Xbox.
// The Xbox's +0x1A0 of its rigidBody, an hkpRigidBody, is read through HavokRigidBody_LinearVelocity.
struct HavokCharacterRigidBody final : HavokObject // game/character_body.cpp
{
    explicit HavokCharacterRigidBody(const struct HavokCharacterRigidBodyCinfo* info); // 0x82344080
    ~HavokCharacterRigidBody() override;                                              // 0x82344288
    static void operator delete(void* p, size_t size);

    void* rigidBody;                // 0x08, an hkpRigidBody
    struct HavokCharacterRigidBodyListener* contactListener; // 0x0C, its listener
    Vec4 up;              // 0x10, up
    float maxSlopeCosine; // 0x20, the cosine of the steepest slope
    int32_t unk24;        // 0x24, its maker's unk60 to unk58
    float unk28;          // 0x28
    float unk2C;          // 0x2C
};
// Its listener (vtable 0x82115C10, the listener's 0x82115C1C at 0x08), 80 bytes on the Xbox.
struct HavokCharacterRigidBodyListener final : HavokObject, HavokCollisionListener
{
    static void operator delete(void* p, size_t size);
    void contactPointAddedCallback(HavokContactPointAddedEvent* event) override; // 0x82343D28
    void contactPointConfirmedCallback(void*) override {}                            // DoNothing on the Xbox
    void contactPointRemovedCallback(void*) override {}                            // DoNothing on the Xbox
    void contactProcessCallback(void* event) override;                        // 0x82343DB8

    Vec4 up;                      // 0x10, up
    Vec4 acceleration;            // 0x20, set by hkpCharacterRigidBody_setLinearVelocity
    float maxForce;               // 0x30, the most force it pushes with
    float maxSlopeCosine;         // 0x34, the cosine of the steepest slope
    int32_t gripsLeaningContacts; // 0x38, its flags bit 4: contacts leaning from gripLeanFrom to gripLeanTo grip most
    void* heldBody;               // 0x3C, the body the capsule holds
    void* lightlyPushedBody;      // 0x40, another it hardly pushes
    float gripLeanFrom;           // 0x44
    float gripLeanTo;             // 0x48
};
// What ActorBody::capsule points to.
struct ActorCapsule
{
    ActorBody* body;           // 0x00
    struct Entity* entity;     // 0x04, its entity
    GameWorld* world;          // 0x08, the world it's in
    uint32_t flags;            // 0x0C, flags; with bit 1 characterBody's body position stands for shape's point
    Matrix44 inverseTransform; // 0x10, its body's first transform inverted, with flag 0x20
    const HavokReferencedObject* shape; // 0x50, its shape
    HavokCharacterRigidBody* characterBody; // 0x54
    float height;                    // 0x58, its height, recorded with event 23
    float radius;                    // 0x5C, its radius, likewise
    float stepHeight;                // 0x60, how high a step it climbs, 0 for none
    float shapeMargin;               // 0x64, its shape's margin or radius
    float maxPushForce;              // 0x68, the most force it pushes with
    float pushForceScale;            // 0x6C, a scale on that
    Vec4 turn;                       // 0x70, a turn before its entity's, closing on targetTurn
    Vec4 targetTurn;                 // 0x80
    Vec4 offset;                     // 0x90, its place in its entity's space, closing on targetOffset
    Vec4 targetOffset;               // 0xA0
    CastHit ground; // 0xB0, the ground under it, with flag 4
    Vec4 groundVelocity;           // 0x130, the ground's velocity there
    Vec4 floorNormal;              // 0x140, the floor's normal while it's on one
    Vec4 stepPush;                 // 0x150, velocity added for one step
    Vec4 decayingPush;             // 0x160, and until pushDecay wears it out
    struct Entity* stepPusher;     // 0x170, what last gave it stepPush, and decayingPush
    struct Entity* decayingPusher; // 0x174
    float pushDecay;               // 0x178, how much of decayingPush goes each step
    uint8_t unk17C[4];
    struct ActorWrenchCarry* carry; // 0x180
    int32_t hasSteppedUp;       // 0x184, set once it stepped up
    float stepUpFrom;           // 0x188, the height it stepped up from
    int32_t slidesWithoutFloor; // 0x18C, set, it may slide without a floor
    float airTime;              // 0x190
    float maxSlope;             // 0x194, an angle
    float trigger;              // 0x198, its pad's right trigger
    uint8_t unk19C[4];
};
// What ActorCapsule::carry points to, 320 bytes on the Xbox: the object a player holds with the wrench.
struct ActorWrenchCarry
{
    Vec4 holdPosition;    // 0x00, where it's held
    struct HavokActionMouseSpring* spring; // 0x10, the spring holding it, or null
    void* heldBody;     // 0x14, the body held
    float holdHeight;   // 0x18, how high it's held
    float holdDistance; // 0x1C, how far in front, or 0 for its size and 2 more
    float easeTimeLeft; // 0x20, the time left of easeTime
    float easeTime;     // 0x24, how long it takes to reach full strength
    float bobAngle;     // 0x28, the angle it bobs by
    class GravityGunBeam* beam; // 0x2C, its beam
    int32_t flipStepsLeft; // 0x30, steps left; at 1 it sends objMsgId_Avatar_Flip
    float turnDelay;       // 0x34, the time left before it may turn again
    struct Entity* heldEntity; // 0x38, the entity held
    uint8_t letsGo;      // 0x3C, set to let go
    uint8_t flipsUpright;       // 0x3D
    uint8_t holdsBehind; // 0x3E, set to hold it behind
    uint8_t unk3F;
    float fullStrengthMass;  // 0x40, Boggy's strength upgrades set it from stat 18 on
    float leastStrengthMass; // 0x44, and this from stat 19 on
    uint32_t flags; // 0x48, flags: 1 goes to targetPosition, 2 turns to heldRotation or targetRotation, 0x200 rests
    struct Entity* ontoVehicle; // 0x4C, the vehicle it can go back on
    Vec4 heldRotation;        // 0x50, rotations
    Vec4 targetRotation;      // 0x60
    Vec4 vehicleRotation;     // 0x70, the turn that puts it on ontoVehicle
    Vec4 targetPosition;      // 0x80, a position
    Vec4 vehiclePosition;     // 0x90, and where it would be then
    Vec4 vehicleOrigin;       // 0xA0, ontoVehicle's own position
    Vec4 vehicleBodyPosition; // 0xB0, a vehicle's body's
    CastHit ground; // 0xC0, the ground under it
};

// A vehicle block object, as EntityNode_UpdateTreeModelLights reads it.
// An entry of a block's 0x34 range, 112 bytes on the Xbox.
struct VehicleBlockPoint
{
    Vec4 position;      // 0x00, a point on the block
    Vec4 facing;        // 0x10, the way it faces
    Vec4 localPosition; // 0x20, position before the block's turn and transform
    Vec4 localFacing;   // 0x30, facing before the turn; a single block's editor cursor takes the first entry's
    int32_t meetsOther; // 0x40, set while it meets another vehicle's point
    int32_t modelValue; // 0x44, the model value vehicleBlock_SetModelValue sets from joinCount, -1 for none
    int32_t joinCount;  // 0x48, how many joins it has
    void* queuedEffect;           // 0x4C, a heap block, freed with the block
    struct Effect* effect; // 0x50, Effect_Deactivate runs on it as the point joins, 821DDB40 as it unjoins
    struct VehicleBlock* joinedBlock; // 0x54, the block it's joined to, or null
    int32_t isMatched; // 0x58, set once matchedBlock is found
    struct VehicleBlock* matchedBlock; // 0x5C, the joined block whose point lies on this one
    int32_t matchedPoint; // 0x60, that point's index
    uint32_t matchedTurn; // 0x64, the block's turn when they were matched
    uint8_t unk68[8];
};

// An entry of a block's shapes, 560 bytes on the Xbox: a shape vehicleBlock_EnterWorld hands the vehicle's probe.
struct VehicleBlockShape
{
    uint32_t kind; // 0x00, the shape's kind
    float density; // 0x04, its materials' densities times 0.125, averaged
    float underwaterWeight;    // 0x08
    float unk0C;   // 0x0C
    uint32_t cell; // 0x10, its packed cell, before the block's turn
    uint8_t unk14[0xC];
    Vec4 rotation;          // 0x20, its own turn
    Vec4 unk30;             // 0x30, w 0
    int32_t usesProbeShift; // 0x40, set, it's in the shift the block took from the vehicle's probe
    uint8_t unk44[0xC];
    Vec4 faceDirections[6];       // 0x50, its faces' directions
    Vec4 secondFaceDirections[6]; // 0xB0, the same again
    ProbeFaceParams faces[6]; // 0x110
};

// A vehicle block, 1152 bytes on the Xbox; game/vehicle_block_class.h has its class and those deriving from it.
struct VehicleBlock : Object
{
    int32_t joinedPointCount; // 0x30, how many of its points are joined, as vehicleBlock_PlacePoints counts
    union
    {
        InlineArray pointList; // 0x34
        struct
        {
            VehicleBlockPoint* points;    // 0x34
            VehicleBlockPoint* pointsEnd; // 0x38, its end
        };
    };
    Matrix44 localTransform; // 0x50, its transform on its vehicle; its lights are placed from r[3]
    Matrix44 transform;      // 0x90, its transform
    Vec4 boxCentre;          // 0xD0, the middle of its box
    uint32_t boxMin;         // 0xE0, a packed grid position: its box's min before turn turns it
    uint32_t boxMax;         // 0xE4, and max
    float boxReach;          // 0xE8, how far its box reaches from its origin
    uint32_t cell;           // 0xEC, its packed grid position
    uint32_t turn;           // 0xF0, its kBlockTurns entry
    union
    {
        InlineArray cellList; // 0xF4; VehicleBlockGrid_UpdateBounds adds the counts up
        struct
        {
            uint32_t* cells;    // 0xF4, the packed grid cells it fills, before turn turns them
            uint32_t* cellsEnd; // 0xF8, their end
        };
    };
    int32_t mirrorTurnX; // 0x110, the vehicle editor mirrors it across its own x while set, turned by this kind
    int32_t mirrorTurnY; // 0x114, likewise across its y
    int32_t mirrorTurnZ; // 0x118, and its z
    uint8_t unk11C[4];
    HavokReferencedObject* shape;       // 0x120, its collision shape
    HavokReferencedObject* unk124;      // 0x124, a reference it drops as it's destroyed
    int32_t shapeKind;                  // 0x128, the loader that made shape
    void* meshVertices;                  // 0x12C, heap room for a kind 3 shape's vertices
    void* meshIndices;                       // 0x130
    HavokMassProperties massProperties; // 0x140, before turn turns it; the mass weighs it in the grid's centre
    Matrix44 shapeTransform;            // 0x190, localTransform as its shape was added
    HavokAsset* shapeAsset;             // 0x1D0, what shape came from
    int32_t firstShapeIndex;            // 0x1D4, its first shape in the vehicle's newShapes
    ModelObjectValues shapeModelValues;  // 0x1D8, its model's values as its shapes were added
    int32_t shapesAreHeld;     // 0x220, set while its shapes mustn't follow its model; shapeModelValues stays old
    int32_t usesFoldedPhantom; // 0x224, set while its folded shapes' phantom counts
    HavokReferencedObject* foldedPhantom; // 0x228, that hkpSimpleShapePhantom
    uint8_t unk22C[4];
    uint8_t editorFlags[2]; // 0x230, per local player: the vehicle editor's flags 0x20, 0x40 and 0x80
    uint8_t unk232[2];
    int32_t carriedCount; // 0x234
    int32_t isChecked;    // 0x238
    int32_t ignoresTurn;  // 0x23C, while set the garage spawns it at a random turn, and its shape is only moved
    uint32_t setting;     // 0x240, from its blueprint entry
    uint8_t unk244[0xC];
    Vec4 leftVehicleAt;          // 0x250, where it was as it left its vehicle
    int32_t collisionSoundIndex; // 0x260, its collision sounds' index
    int32_t group;               // 0x264, its group from Vehicle_BuildBlockGroups, -1 for none yet
    float baseHealth;  // 0x268, each join adds or takes a quarter of it from maxHealth
    float maxHealth;   // 0x26C
    float health;      // 0x270, maxHealth times healthShare; set from maxHealth as it leaves its vehicle
    float healthShare; // 0x274, the scale health takes
    float healDelay;   // 0x278, cleared as it leaves its vehicle
    float flashTime;   // 0x27C, likewise
    int32_t healthChanged; // 0x280, set as it leaves its vehicle
    uint32_t damageStage;  // 0x284, its vehicleBlockDamageLevels stage, 3 past them; recorded with event 28
    int32_t damageColumn;  // 0x288, its column in the world's 0xEA0 table's damage values
    int32_t ownDamageType; // 0x28C, and its damage type there, which objMsgId_Avatar_FindDamageType gives
    int32_t animState; // 0x290, a state; recorded with event 36
    class AnimPlayer* animPlayer; // 0x294, its anim player, made from model
    class Animation* animation; // 0x298, its animation, when it has one
    int32_t poseCopiesLeft; // 0x29C, the updates its last pose is still copied to the other bone slot for
    float animStateTimeLeft; // 0x2A0, without animation, states 1 and 3 to 9 take their time from it, 2..0 as 0..1
    int32_t ownsAnimPlayer;  // 0x2A4, animPlayer is deleted when the animation stops while set
    int32_t closesBackwards; // 0x2A8, state 2 plays its animation backwards while set
    int32_t animMode;        // 0x2AC, recorded with event 37
    int32_t holdsAnimState;  // 0x2B0
    int32_t keepsAnimAsset;  // 0x2B4, animAsset is kept while set
    void* animAsset;         // 0x2B8, the asset stateAnimations's entry for the state holds
    uint8_t unk2BC[4];
    struct
    {
        AssetId animation; // 0x00, the animation
        AssetId heldAsset; // 0x04, an asset held while it plays
    } stateAnimations[10]; // 0x2C0, per state
    float weight;          // 0x310, added to the vehicle's blockWeight, which shares its mass among them
    int32_t usesProbeShift; // 0x314, set, it takes a shift from the vehicle's probe
    int32_t probeShift;     // 0x318, that shift
    InlineArray shapes; // 0x31C, VehicleBlockShape entries
    struct Array* soundSlots; // 0x330, its sound slots, VehicleBlockSoundSlot each
    int32_t isDriverSeat; // 0x334, objective kind 3's message needs it and firstPoint set
    int32_t ejectsRider;  // 0x338, objective kinds 23 and 32 set it to put the one in it out
    float unk33C;         // 0x33C
    // Three 16-byte places from 0x340: its model's point for it, its kind, who's in it, and a claim on it.
    const struct ModelNode* firstPoint; // 0x340
    int32_t firstKind; // 0x344
    struct Entity* firstRider; // 0x348, who's in it
    int32_t firstClaims; // 0x34C
    const struct ModelNode* secondPoint; // 0x350, the second place's
    int32_t secondKind; // 0x354
    struct Entity* secondRider; // 0x358, who's in its second place
    int32_t secondClaims; // 0x35C
    const struct ModelNode* thirdPoint; // 0x360, the third place's
    int32_t thirdKind; // 0x364
    struct Entity* thirdRider; // 0x368, and its third
    int32_t thirdClaims; // 0x36C
    struct Entity* arrivingRider; // 0x370, who is about to get in it
    uint8_t unk374[0xC];
    ModelInstance* model; // 0x380
    uint8_t drawFlags; // 0x384, bit 0x80 set while colour differs from assetColour
    uint8_t unk385[3];
    uint32_t colour;         // 0x388, its colour, recorded with event 31
    uint32_t assetColour;    // 0x38C, its asset's colour
    float unpackedColour[4]; // 0x390, colour unpacked
    AssetId modelAsset;      // 0x3A0, its model
    uint8_t unk3A4[0xC];
    struct Effect* attachedEffect; // 0x3B0, an effect it ends as it leaves its vehicle
    struct Effect* empSmoke;       // 0x3B4, vehicleBlock_SpawnEMPSmoke gives it, while vehicleFlags has bit 0
    int32_t hasButton; // 0x3B8, Vehicle_GiveBlockButtons hands out its vehicle's asset bits only while set
    uint32_t lastButtons;      // 0x3BC, its driver's buttons last step
    uint32_t buttonEntryCount; // 0x3C0, how many buttonEntries entries it has
    struct
    {
        uint32_t isFired;        // 0x00, set while the entry is fired
        uint32_t defaultButtons; // 0x04, the vehicle asset bits it falls back on
        uint32_t buttons;        // 0x08, the vehicle asset bits it answers to
    } buttonEntries[2]; // 0x3C4
    uint32_t asset;     // 0x3DC, recorded with event 30; also the asset the vehicle's buttonAssets are matched with
    AssetId icon;        // 0x3E0, its icon, when it has one
    char16_t name[0x40]; // 0x3E4, its name
    uint16_t kind; // 0x464, its blueprint entry's kindPlusOne less 1
    uint8_t looseId; // 0x466, from its blueprint entry
    uint8_t unk467;
    int32_t id; // 0x468, the id a probe entry names it by
    struct Entity* vehicle;     // 0x46C, its vehicle; its world's frameIndex picks the bone slot
    struct Entity* lastVehicle; // 0x470, the one it last left, while that one's pendingBlocks holds it
    uint32_t flags;     // 0x474, flags; Seat_GetRole reads 1 and 0x800
    uint32_t blockBits; // 0x478, bits a blueprint's blockBits gathers from its blocks
    // A weapon block's own, on the Xbox at the end of its class's part.
    alignas(16) Vec4 aimOrigin; // 0x650, the point its pitch is measured from
    float aimPitch;             // 0x668, its pitch, kept from minPitchDegrees to maxPitchDegrees, in radians
    float aimYaw;               // 0x670, its yaw
    float yawSpeed;             // 0x674, how fast that turns
    float pitchSpeed;           // 0x678, and aimPitch
    float minPitchDegrees;      // 0x690, in degrees
    float maxPitchDegrees;      // 0x694
    int32_t firePoint;          // 0x6B8, the point of its model it fires from, 19 to 22
    class FlameParticlesEffect* flames;   // 0x6F8, the flames its entityAvatarProjectileWeldarsBreath shots start
    int32_t hasRemoteProjectiles;         // 0x6FC, set as a remote projectile joins remoteProjectiles
    struct Entity* remoteProjectiles[30]; // 0x700, the remote projectiles it fired
};

// A vehicle's 0xAC0 to 0xBEC, over an entity's strategy to hasTouchedTarget; its classes: game/vehicle_physics.h.
class VehicleCar;
class VehicleSpringArray;
struct EntityAvatarVehicleState
{
    uint32_t carCount;            // 0x00, the car count
    VehicleCar* cars[64]; // 0x04, a car per wheel group
    float gripScale;              // 0x104, 1 but while an EMP or a freeze lowers it
    float suspensionShare;        // 0x108, 1 at first
    float airTimeLeft;            // 0x10C
    float flyingGripLoss;                 // 0x110, 0 at first
    float speedMph;               // 0x114, its speed in mph, as of its last step
    int32_t touchCounts[5];       // 0x118, -1 each at first; 0 counts the wheels touching, 1 is that a step ago
    VehicleSpringArray* springs; // 0x12C, its springs, null for none
};

// What a warp pad's blur points to; only the byte SetWarpTargetMode sets.
struct EntityAvatarWarpPadBlur
{
    uint8_t unk00[0x64];
    uint8_t isWarping; // 0x64, set as the pad warps
};

// A Showdown Town warp pad's 0xAC0 to 0xB5C, over an entity's strategy on; the Xbox offsets are in the comments.
struct EntityAvatarWarpPadState
{
    int32_t state;              // 0x00, 0xAC0, its state, 0 to 5
    uint32_t warpMode;          // 0x04, 0xAC4, its warp mode, 0 to 2
    int32_t padId;              // 0x08, 0xAC8, the pad it is, from its params' 0x1C0
    uint8_t targetPad;          // 0x0C, 0xACC, the pad to warp to; 6 for none
    uint8_t holdsGroupsLowered; // 0x0D, 0xACD, set while it has the world's groups lowered
    uint8_t rebuildsPhantom;    // 0x0E, 0xACE, set for its phantom's box to be rebuilt
    uint8_t isPhantomEnlarged;  // 0x0F, 0xACF, set while that box is three times the size
    struct Entity* player;      // 0x10, 0xAD0, the player using it
    InlineArray entitiesOnPad;  // 0x14, 0xAD4, the entities in its phantom, as Entity*
    InlineArray warpedEntities; // 0x28, 0xAE8, the entities it warps, as Entity*
    void* phantom;              // 0x3C, 0xAFC, its hkpAabbPhantom
    float phantomHeight;        // 0x40, 0xB00, from its params' 0x1C8
    float phantomHalfWidth;     // 0x44, 0xB04, from its params' 0x1CC
    EntityAvatarWarpPadBlur* blur; // 0xB08
    uint32_t dialogs[3];         // 0x4C, 0xB0C, dialogs from its params' 0x1D0 to 0x1D8
    float dialogWait;            // 0x58, 0xB18
    int32_t unlockDialogId;      // 0x5C, 0xB1C, the dialog Unlock queued, or -1
    int32_t hasLeavePlace;       // 0x60, 0xB20, set once leavePosition and leaveRotation say where the player leaves
    int32_t bodyHoldsLeavePlace; // 0x64, 0xB24, set while the player's body holds them
    uint8_t unk68[8];
    Vec4 leavePosition;  // 0x70, 0xB30, a position
    Vec4 leaveRotation;  // 0x80, 0xB40, a rotation quaternion
    float rampValues[3]; // 0x90, 0xB50, its "ramp1" emitter's values while turned off
};

// A collectable's 0xAC0 to 0xB28, over an entity's strategy on; the Xbox offsets are in the comments.
struct EntityAvatarCollectableState
{
    InlineArray items;             // 0x00, 0xAC0, CollectableItems (game/collectable.h)
    uint8_t usesItems;             // 0x14, 0xAD4, set when those stand for it; clear for kind 3, which has its own body
    uint8_t kind;                  // 0x15, 0xAD5, its kind: 1 a note, 3 not in the profile's notes and never queued
    uint16_t index;                // 0x16, 0xAD6, its index in the world
    uint16_t noteCount;            // 0x18, 0xAD8, the notes it's worth
    int32_t levelCount;            // 0x1C, 0xADC, how many of levelModels it has
    ModelInstance* levelModels[6]; // 0x20, 0xAE0, its model again, per level of detail past the first
    float levelDistances[6];       // 0x38, 0xAF8, the squared distances they start at
    float spinAngle;               // 0x50, 0xB10, how far its spinning bone has turned
    int32_t wantsDialog;           // 0x54, 0xB14, set until firstDialog can play
    AssetId firstDialog;           // 0x58, 0xB18, the dialog the first one plays
    uint32_t dialogFlag;           // 0x5C, 0xB1C, the profile flag that keeps it from playing again, 0 for none
    AssetId nearEffect;            // 0x60, 0xB20, the effect at each one near the camera
    AssetId collectedEffect;       // 0x64, 0xB24, the effect when one is collected
};

// The Showdown Town crane's 0xAC0 to 0xB90, over an entity's strategy on; the Xbox offsets are in the comments.
struct EntityAvatarCraneState
{
    int32_t state;        // 0x00, 0xAC0, its state, 0 to 4
    float animationShare; // 0x04, 0xAC4, how far its animation is, 0 to 1
    uint32_t doneFlag;    // 0x08, 0xAC8, the flag set once its last cutscene is over
    uint32_t holdingFlag; // 0x0C, 0xACC, the flag set while it holds something
    float soundSpeed;     // 0x10, 0xAD0, its sounds' "crane_speed"
    uint8_t unk14[0xC];
    struct Effect* magnetLocator;  // 0x20, 0xAE0, its "MagnetLocator"
    uint8_t unk24[0xC];
    Vec4 magnetPosition; // 0x30, 0xAF0, where that is
    Vec4 cargoOffset;    // 0x40, 0xB00, what it holds, from there
    int32_t isPulling;   // 0x50, 0xB10, set while magnetAction pulls it
    class HavokActionMagnetic* magnetAction; // 0x54, 0xB14, the magnet's action
    float reachHalfWidth; // 0x58, 0xB18, half the width of reachPhantom's box
    float reachDepth;     // 0x5C, 0xB1C, and how far down it goes
    HavokAabbPhantom* reachPhantom; // 0x60, 0xB20, what the magnet can pick up
    uint8_t unk64[0xC];
    AssetId parentAsset;     // 0x70, 0xB30, the model of the world's that has it as an attachment
    AssetId attachmentAsset; // 0x74, 0xB34, that attachment's model
    struct ModelInstanceAttachment* attachment; // 0x78, 0xB38, the attachment
    float animationSpeed; // 0x7C, 0xB3C, how fast animationShare moves
    float goingBackTime;  // 0x80, 0xB40, how long it has been going back
    float unturnedTime;   // 0x84, 0xB44, how long it hasn't been turned
    AssetId cargoAsset;   // 0x88, 0xB48, what it picks up
    int32_t cargoType;    // 0x8C, 0xB4C, the object tag of that
    struct Entity* cargo; // 0x90, 0xB50, what it holds
    uint8_t unk94[4];
    int32_t replacementType;    // 0x98, 0xB58, the tag of replacement
    struct Entity* replacement; // 0x9C, 0xB5C, the object that takes the place of cargo
    int32_t hidesReplacement;   // 0xA0, 0xB60, set while it hides replacement
    uint8_t unkA4;              // 0xB64
    uint8_t maxTurns;           // 0xA5, 0xB65, the turns of the bolt head from end to end
    uint8_t unkA6[2];
    int32_t isBoltHeadHeld;     // 0xA8, 0xB68, set while something is on the bolt head
    float turnedAmount;         // 0xAC, 0xB6C, how far the bolt head has turned
    float turnStep;             // 0xB0, 0xB70, how far it did this step
    int32_t showsReleaseButton; // 0xB4, 0xB74, set while the button menu shows
    Profile* buttonProfile;     // 0xB8, 0xB78, to whom
    AssetId moveCutscene;       // 0xBC, 0xB7C, the cutscene its animation follows
    AssetId releaseCutscene;    // 0xC0, 0xB80, the cutscene as it lets go
    struct Cutscene* playingMoveCutscene;    // 0xC4, 0xB84
    struct Cutscene* playingReleaseCutscene; // 0xC8, 0xB88
    int32_t holdsGroupsRaised;         // 0xCC, 0xB8C, set while it has the world's groups raised
};

// The small crane's 0xAC0 to 0xB64, likewise.
struct EntityAvatarCraneSmallState
{
    int32_t state;        // 0x00, 0xAC0, its state, 0 to 4
    float animationShare; // 0x04, 0xAC4, how far its animation is, 0 to 1
    float soundSpeed;     // 0x08, 0xAC8, its sounds' "crane_speed"
    uint8_t unk0C;
    uint8_t maxTurns;       // 0x0D, 0xACD, the turns of the bolt head from end to end
    uint8_t isBoltHeadHeld; // 0x0E, 0xACE, set while something is on the bolt head
    uint8_t unk0F;
    float turnedAmount;      // 0x10, 0xAD0, how far the bolt head has turned
    float turnStep;          // 0x14, 0xAD4, how far it did this step
    AssetId moveCutscene;    // 0x18, 0xAD8, the cutscene its animation follows
    AssetId releaseCutscene; // 0x1C, 0xADC, the cutscene as it lets go
    struct Cutscene* playingMoveCutscene;    // 0x20, 0xAE0
    struct Cutscene* playingReleaseCutscene; // 0x24, 0xAE4
    uint8_t unk28[8];
    AssetId attachmentAsset;   // 0x30, 0xAF0, the attachment's model
    char attachmentName[0x20]; // 0x34, 0xAF4, and its name
    struct ModelInstanceAttachment* attachment; // 0x54, 0xB14, the crane itself, an attachment of the world's model
    struct Effect* crateLocator;  // 0x58, 0xB18, its "CrateLocator"
    uint8_t unk5C[4];
    Vec4 cratePosition;   // 0x60, 0xB20, where that is
    float crateAngles[3]; // 0x70, 0xB30, and how it's turned
    uint8_t unk7C[4];
    struct Entity* crate; // 0x80, 0xB40, the crate
    int32_t crateType;    // 0x84, 0xB44, the crate's object tag
    uint8_t hidesCrate;   // 0x88, 0xB48, set while it hides the crate
    uint8_t unk89[3];
    float animationSpeed;       // 0x8C, 0xB4C, how fast animationShare moves
    float goingBackTime;        // 0x90, 0xB50, how long it has been going back
    float unturnedTime;         // 0x94, 0xB54, how long it hasn't been turned
    int32_t showsReleaseButton; // 0x98, 0xB58, set while the button menu shows
    Profile* buttonProfile;     // 0x9C, 0xB5C, to whom
    int32_t blocksAvatar;       // 0xA0, 0xB60, set while it has the avatar's body's noInputCount up
};

// A crated ghost character's 0xAC0 to 0xAE4, likewise.
struct EntityAvatarGhostCharacterState
{
    Vec4 seatOffset;     // 0x00, 0xAC0, where it sits, from the top of seat
    AssetId leaveScript; // 0x10, 0xAD0, the script as it leaves
    int32_t isLeaving;   // 0x14, 0xAD4, set once it's leaving
    uint32_t leftFlag;   // 0x18, 0xAD8, the flag set then, which keeps it from being made again
    struct Entity* seat; // 0x1C, 0xADC, what it sits on
    HavokAabbPhantom* pushPhantom; // 0x20, 0xAE0, the bodies it pushes away
};

// A digit of the count a jiggy bank shows, 128 bytes on the Xbox.
struct EntityAvatarJiggyBankDigit
{
    uint8_t unk00[0x10];
    float angles[3];  // 0x10, its angles
    uint8_t unk1C[4];
    Vec4 offset;        // 0x20, where it is among the digits
    Matrix44 transform; // 0x30, its transform
    uint8_t digit;      // 0x70, the digit, 0 to 9
    uint8_t unk71[3];
    float scale;     // 0x74, its scale
    uint8_t unk78[8];
};

// The jiggy bank's 0xAC0 to 0xF88, likewise.
struct EntityAvatarJiggyBankState
{
    int32_t bankedType; // 0x00, 0xAC0, the object tag of what it banks
    float reachRadius;  // 0x04, 0xAC4, the radius it takes that in
    float reachDepth;   // 0x08, 0xAC8, and how far down
    uint8_t unk0C[4];
    Vec4 reachMiddle;              // 0x10, 0xAD0, the middle of that, from the entity
    Vec4 reachTop;                 // 0x20, 0xAE0, its top, from the entity: the model's point 0x13
    Vec4 indicatorOffset;          // 0x30, 0xAF0, the model's point 0x14, where its indicator goes
    Vec4 jiggyPosition;            // 0x40, 0xB00, jiggyOffset in the world
    Vec4 jiggyOffset;              // 0x50, 0xB10, the model's point 0x10, where the jiggies go
    float bankDistance;            // 0x60, 0xB20, how near that one is banked
    uint32_t maxShownJiggies;      // 0x64, 0xB24, the most jiggies it shows, 0 for any number
    int32_t bankedCount;           // 0x68, 0xB28, how many it has banked
    uint32_t shownCount;           // 0x6C, 0xB2C, the count it shows
    int32_t areDigitsPlaced;       // 0x70, 0xB30, set once digits is placed
    InlineArray pulledJiggies;     // 0x74, 0xB34, JiggyBankPulled entries (game/avatars_showdown_town.h)
    int32_t insideCount;           // 0x88, 0xB48, jiggies banked less those taken out for maxShownJiggies
    int32_t hasVisitor;            // 0x8C, 0xB4C, set while something is in reachPhantom
    CalloutEffects visitorEffects; // 0x90, 0xB50, its effects while something is
    AssetId jiggyAsset;            // 0xF8, 0xBB8, the jiggies' params
    EntityPhantom reachPhantom; // 0x100, 0xBC0, the cylinder it takes jiggies in
    ModelInstance* digitModels[10]; // 0x1D0, 0xC90, the digits' models
    EntityAvatarJiggyBankDigit digits[4]; // 0x200, 0xCC0, the units first
    float digitTime;         // 0x400, 0xEC0, the time the digits bob by
    class HavokActionJiggyBank* insideAction; // 0x404, 0xEC4, the action holding the jiggies inside
    class HavokActionMagnetic* magnetAction;  // 0x408, 0xEC8, the action pulling them in
    struct EntityPresenceTracker* jiggyTracker; // 0x40C, 0xECC, the jiggies in reachPhantom
    InlineArray insideJiggies;   // 0x410, 0xED0, JiggyBankBody entries, the jiggies inside
    ModelInstance* jiggyModel; // 0x424, 0xEE4, the jiggies' model
    HavokAsset* jiggyHavokAsset;   // 0x428, 0xEE8, and Havok asset
    struct
    {
        uint8_t boltHeadId;   // 0x00, the id of a bolt head, 0 for none
        uint32_t jiggyFlag;   // 0x04, the flag of its jiggy
    } boltHeadJiggies[6];     // 0x42C, 0xEEC
    int32_t bankingJiggy;     // 0x45C, 0xF1C, 1 more than the place in boltHeadJiggies of the jiggy to bank, or 0
    AssetId boltHeadCutscene; // 0x460, 0xF20, the cutscene a bolt head starts
    struct Cutscene* playingCutscene; // 0x464, 0xF24
    AssetId boltHeadLockedScript; // 0x468, 0xF28, a bolt head's script without boltHeadFlag
    uint32_t boltHeadFlag;        // 0x46C, 0xF2C, the flag the bolt heads need
    AssetId boltHeadScript;       // 0x470, 0xF30, their script with it
    int32_t groupHoldCount;      // 0x474, 0xF34, how often it has the world's groups held
    int32_t stepCount;            // 0x478, 0xF38, the frames it has stepped
    uint8_t unk47C[4];
    Vec4 indicatorPosition;    // 0x480, 0xF40, its indicator's place
    float timeSinceCallout;    // 0x490, 0xF50, the time since its last callout 238
    float removalDelayLeft;    // 0x494, 0xF54, the time left before it takes out a jiggy past maxShownJiggies
    int32_t isIndicatorShown;  // 0x498, 0xF58, set while its indicator shows
    float endingTime;          // 0x49C, 0xF5C, the time into a demo's ending, below 0 before
    float savedEnvironment[5]; // 0x4A0, 0xF60, the environment record's bloomValues before that
    uint8_t unk4B4[8];
    TextureAsset* demoLogo; // 0x4BC, 0xF7C, "demo_logo_texture"
    AssetId endingCutscene; // 0x4C0, 0xF80, the ending's cutscene
    int32_t unk4C4;         // 0xF84
};

// The jiggy tamperer's 0xAC0, likewise.
struct EntityAvatarJiggyTampererState
{
    uint32_t offFlag; // 0x00, 0xAC0, the flag that turns it off
};

// The laser gate's 0xAC0 to 0xAD0, likewise; its flag is the tamperer's, whose Init they share.
struct EntityAvatarLaserGateState
{
    uint32_t goneFlag;    // 0x00, 0xAC0, the flag that keeps it out of the world
    int32_t isGoingOut;   // 0x04, 0xAC4, set once it's going out
    float goneTimeLeft;   // 0x08, 0xAC8, the time left until it's gone
    int32_t isBlinkedOut; // 0x0C, 0xACC, set while it's blinked out
};

// A lockup's 0xAC0 to 0xAD4, likewise.
struct EntityAvatarLockupState
{
    int32_t state;             // 0x00, 0xAC0, its state: 0 a minjo, 1 a jinjo, 2 opened, 3 empty
    int32_t jinjoId;           // 0x04, 0xAC4, the id of its jinjo in the world's actors
    int32_t isBoltHeadActive;  // 0x08, 0xAC8, set while its bolt head is active
    AssetId minjoDialog;       // 0x0C, 0xACC, the dialog as a minjo is locked up
    int32_t wasBoltHeadTurned; // 0x10, 0xAD0, set once the bolt head was turned, until it lets go
};

// The Jig-O-Vend's 0xAC0 to 0xC74, likewise.
struct EntityAvatarJigOVendState
{
    uint8_t unk00[4];
    int32_t counter;        // 0x04, 0xAC4, the player's counter it turns out
    AssetId jiggyAsset;     // 0x08, 0xAC8, the jiggies' params
    InlineArray jiggiesOut; // 0x0C, 0xACC, those out, JigOVendJiggy entries (game/avatars_showdown_town.h)
    float jiggyLifetime;    // 0x20, 0xAE0, how long one lasts
    AssetId readyCutscene;  // 0x24, 0xAE4, the cutscene once there's something to turn out
    struct Cutscene* playingCutscene; // 0x28, 0xAE8
    uint32_t readyFlag;        // 0x2C, 0xAEC, the flag set after it
    AssetId heldScript;        // 0x30, 0xAF0, the script the first time its bolt head is held
    uint32_t heldFlag;         // 0x34, 0xAF4, that one's flag
    AssetId nearScript;        // 0x38, 0xAF8, the script the first time the player's near
    uint32_t nearFlag;         // 0x3C, 0xAFC, that one's flag
    float nearDistanceSquared; // 0x40, 0xB00, how near that is, squared
    int32_t isBoltHeadActive;  // 0x44, 0xB04, set while its bolt head is active
    const struct ModelNode* digitPoint; // 0x48, 0xB08, the model's point 0x10, where the digits go
    struct Effect* spawnLocator; // 0x4C, 0xB0C, its "jiggySpawnLocator"
    float jiggySpeed;            // 0x50, 0xB10, how fast one comes out
    int32_t isIndicatorShown;    // 0x54, 0xB14, set while its indicator shows
    uint8_t unk58[4];
    ModelInstance* digitModels[10]; // 0x5C, 0xB1C, the digits' models
    uint8_t unk84[0xC];
    EntityAvatarJiggyBankDigit digits[2]; // 0x90, 0xB50, the tens, then the units
    float digitTime;         // 0x190, 0xC50, the time the digits bob by
    class HologramEffect* countHologram; // 0x194, 0xC54, the hologram of how many it has
    int32_t hologramCount;         // 0x198, 0xC58, that many
    int32_t awaitsIndicatorChange; // 0x19C, 0xC5C, set while flag 1722 isn't
    uint32_t squaresEndCue;        // 0x1A0, 0xC60, the cue as squares ends
    class FallingSquaresEffect* squares; // 0x1A4, 0xC64, the squares over it
    int32_t haveSquaresEnded;   // 0x1A8, 0xC68, set for the step they end
    float squaresTime;          // 0x1AC, 0xC6C, how long they have been up
    TextureAsset* modelTexture; // 0x1B0, 0xC70, the texture on its model
};

// What an actor shows as its drone action begins, 28 bytes.
struct ActorSpawnEffects
{
    AssetId particles[3]; // 0x00, particles
    uint32_t soundCue;    // 0x0C, a sound cue
    int32_t gridKind;     // 0x10, 1 shows it as a grid of squares, spread and window from the next two
    float gridSpread;     // 0x14
    float gridWindow;     // 0x18
};
static_assert(sizeof(ActorSpawnEffects) == 0x1C);

// An actor generator's 0xAC0 to 0xC90, likewise; a police spawner's goes on from it.
struct EntityAvatarActorGeneratorState
{
    uint32_t maxActors;           // 0x00, 0xAC0, how many actors it makes, 0 for no end, 32 at the most
    int32_t replacesGone;         // 0x04, 0xAC4, set to make another for one gone
    uint32_t actorTypeBits;               // 0xAC8, the last argument it spawns them with
    float timeToNext;             // 0x0C, 0xACC, the time to the next
    float spawnInterval;          // 0x10, 0xAD0, that after one is made
    float spawnIntervalVariation; // 0x14, 0xAD4, and the most a random part adds to it
    uint8_t unk18[8];
    Vec4 push;               // 0x20, 0xAE0, the push each gets, zero for none
    float maxPushTurn;       // 0x30, 0xAF0, the most it's turned from there
    float pushVariation;     // 0x34, 0xAF4, how much its strength varies
    int32_t waitsForObject;  // 0x38, 0xAF8, set to wait for an object of type awaitedType
    int32_t awaitedType;     // 0x3C, 0xAFC
    float awaitedDistance;   // 0x40, 0xB00, how near that has to be
    int32_t stepsSinceLook;  // 0x44, 0xB04, the steps since it was last looked for
    int32_t hasMadeActor;    // 0x48, 0xB08, set once an actor has been made
    int32_t awaitsOnlyFirst; // 0x4C, 0xB0C, set to look for it only until then
    const struct LevelShape* awaitedShape; // 0x50, 0xB10, the shape it has to be in, or null
    int32_t waitsForCounter; // 0x54, 0xB14, set to wait for the player's counter to reach counterTarget
    int32_t counter;         // 0x58, 0xB18
    float counterTarget;     // 0x5C, 0xB1C
    int32_t madeCount;       // 0x60, 0xB20, how many it has made
    InlineArray actorsOut; // 0x64, 0xB24, those out, as Entity*
    int32_t pointCount;  // 0x78, 0xB38, how many of points are used
    uint8_t unk7C[4];
    struct
    {
        Vec4 position;   // 0x00, where the drone action goes
        float angles[3]; // 0x10, and the angles
        uint8_t unk1C[4];
    } points[8];         // 0x80, 0xB40, past the first, which is its own place
    int32_t picksFromList;   // 0x180, 0xC40, set to pick from actorListAsset
    AssetId actorListAsset;  // 0x184, 0xC44, a list of actors' params
    AssetId actorAsset;      // 0x188, 0xC48, else the one it makes
    AssetId actorExtraAsset; // 0x18C, 0xC4C, what that is spawned with, 0 for none
    int32_t droneAction;     // 0x190, 0xC50, the drone action they start with
    ActorSpawnEffects appearance; // 0x194, 0xC54, how they come and go
    float blockerHeight;      // 0x1B0, 0xC70, how far up blockerPhantom is
    float blockerRadius;      // 0x1B4, 0xC74, its radius, 0 for none
    float minBlockerInterval; // 0x1B8, 0xC78, the least time between looks at it
    float maxBlockerInterval; // 0x1BC, 0xC7C, and the most
    float blockerCheckDelay;  // 0x1C0, 0xC80, the time to the next
    int32_t isBlocked;        // 0x1C4, 0xC84, set while something's in it, which holds the next back
    HavokReferencedObject* blockerPhantom; // 0x1C8, 0xC88, an hkpSimpleShapePhantom, a sphere
};

// A Showdown Town police spawner's, to 0xCA0.
struct EntityAvatarPoliceSpawnerState : EntityAvatarActorGeneratorState
{
    int32_t isOfficerSergeant;      // 0xC90, whether its officer's body has flag 0x10 of flags64 set
    int32_t isWorking;   // 0x1D4, 0xC94, set while it works
    uint16_t timesOfDay; // 0x1D8, 0xC98, a bit for each time of day it works in
    struct WorldPath* officerPath; // 0x1DC, 0xC9C, the path its officer goes on
};

// A Showdown Town safe house's 0xAC0 to 0xB00, likewise.
struct EntityAvatarSafeHouseState
{
    int32_t isOpen;        // 0x00, 0xAC0, set once its doors are open
    void* firstHinge;      // 0x04, 0xAC4, the hinge of firstDoorBody
    void* secondHinge;     // 0x08, 0xAC8, and of secondDoorBody
    void* firstDoorBody;   // 0x0C, 0xACC, a door's body
    void* secondDoorBody;  // 0x10, 0xAD0, the other's
    uint32_t openFlag;     // 0x14, 0xAD4, the flag set as they open
    uint32_t unlockFlag;   // 0x18, 0xAD8, the flag that has its bolt head turn
    uint32_t progressBit;  // 0x1C, 0xADC, its bit in progress flag set 4
    int32_t numberCounter; // 0x20, 0xAE0, the player's counter holding its number, 1000 to 9998
    AssetId openCutscene;  // 0x24, 0xAE4, the cutscene as they open
    AssetId lockedDialog;  // 0x28, 0xAE8, the dialog without unlockFlag
    AssetId numberDialog;  // 0x2C, 0xAEC, and with it, given the number
    struct Cutscene* playingCutscene; // 0x30, 0xAF0
    int32_t queuedDialogId;  // 0x34, 0xAF4, the dialog queued, or -1
};

// LOG's palace's 0xAC0 to 0xB80, likewise.
struct EntityAvatarLOGsPalaceState
{
    Vec4 leftPosition;      // 0x00, 0xAC0, where its object was left, from the world's pending task
    Vec4 leftRotation;      // 0x10, 0xAD0, and how it was turned
    uint8_t hasLeftPlace;   // 0x20, 0xAE0, set until those are used
    uint8_t wasObjectWoken; // 0x21, 0xAE1, set once the object's body is woken
    uint8_t stage;          // 0x22, 0xAE2, its place in stages, 5 once all are done
    uint8_t isGlobeOnMagnet;          // 0xAE3, set by objMsgId_Banjo_ShowdownTown_CraneGlobeIsOnMagnet
    struct
    {
        uint32_t gameFlag;           // 0x00, the flag set once it's done
        AssetId objectAsset;         // 0x04, its object's params
        AssetId enoughJiggiesDialog; // 0x08, the dialog as the jiggies banked reach requiredJiggies
        uint32_t requiredJiggies;    // 0x0C, the jiggies it takes
    } stages[5];                    // 0x24, 0xAE4
    struct Entity* stageObject;     // 0x74, 0xB34, the object
    int32_t isObjectIndicatorShown; // 0x78, 0xB38, set while the object's indicator shows
    int32_t isDockIndicatorShown;   // 0x7C, 0xB3C, set while sphereDock's does
    struct Object* sphereDock;      // 0x80, 0xB40, the sphere dock the object belongs on
    D3DTexture portraitTexture;     // 0x84, 0xB44, what portrait draws into, bound by its model
    class PalaceLogPortrait* portrait; // 0xB8, 0xB78
    int32_t isBoltHeadActive;         // 0xBC, 0xB7C, set while its bolt head is active
};

// A prop's 0xAC0 to 0xBC0, over an entity's strategy on; props_Init (0x8236FC30) copies most of it from its params,
// whose offsets are in the comments after the entity's own. The classes deriving from props go on from its end.
struct EntityAvatarPropsState
{
    int32_t wakesOnInsert;         // 0x00, 0xAC0, set, its body is woken as it joins a world
    int32_t hasTargetBox;          // 0x04, 0xAC4, from 0x1C7
    int32_t targetBoxFlags;        // 0x08, 0xAC8, from 0x1C8
    int32_t unk0C;                 // 0xACC
    int32_t canBeSuckedUp;         // 0x10, 0xAD0, from 0x1C2
    int32_t takesDamage;           // 0x14, 0xAD4, from 0x1D0
    int32_t unk18;                 // 0xAD8, from 0x1D1
    int32_t staysWhenDestroyed;    // 0x1C, 0xADC
    int32_t reddensWhenDamaged;    // 0x20, 0xAE0, from 0x1D2
    int32_t destroyingRow;         // 0x24, 0xAE4
    int32_t damageColumn;          // 0x28, 0xAE8, its row in the world's 0xEA0 table, or -1
    int32_t startsAttached;        // 0x2C, 0xAEC, from 0x1D4
    int32_t holdsTargetBox;        // 0x30, 0xAF0, set, its grid box's removedCount is held while wantsAttached is clear
    int32_t isAttached;            // 0x34, 0xAF4, clear at first
    int32_t wantsAttached;         // 0x38, 0xAF8, from 0x1D4
    int32_t impulseDetaches;       // 0x3C, 0xAFC, from 0x1D5
    float detachImpulse;           // 0x40, 0xB00, from 0x1D8
    int32_t damageDetaches;        // 0x44, 0xB04, from 0x1D6
    float detachDamage;            // 0x48, 0xB08, from 0x1DC
    int32_t totalDamageDetaches;   // 0x4C, 0xB0C, from 0x1D7
    float detachTotalDamage;       // 0x50, 0xB10, from 0x1E0; its health is totalDamage over it
    float totalDamageDecay;        // 0x54, 0xB14, from 0x1E4
    float totalDamage;             // 0x58, 0xB18
    float strength;                // 0x5C, 0xB1C, from 0x1EC
    float minDamage;               // 0x60, 0xB20, from 0x1E8
    float lastDamage;              // 0x64, 0xB24, how hard props_Step took it to be hit
    float health;                  // 0x68, 0xB28, 1 at first
    uint32_t attachedPlaceId;      // 0x6C, 0xB2C, the same as usedPlaceId once it's attached
    uint32_t usedPlaceId;          // 0x70, 0xB30, what a level's places entry's placeId matches
    float initialMass;                   // 0xB34, mass at first
    int32_t unk78;                 // 0xB38, from 0x1D3
    float destroyedStayTime;       // 0x7C, 0xB3C, from 0x270
    uint8_t dropsBody[4];          // 0x80, 0xB40, the first is clear at first
    int32_t leftObjectCount;       // 0x84, 0xB44, from 0x274
    int32_t madeObjectCount;       // 0x88, 0xB48, how many of the objects it leaves it has made
    uint8_t leftObjectKinds[4];    // 0x8C, 0xB4C, the first two from 0x275 and 0x276
    uint32_t leftObjectAsset;      // 0x90, 0xB50, from 0x278
    uint32_t leftObjectExtraAsset; // 0x94, 0xB54, from 0x27C
    uint8_t unk98[8];
    uint32_t ownPointTag; // 0xA0, 0xB60, from 0x28C
    uint32_t attachTag;   // 0xA4, 0xB64, from 0x290
    float attachDistance; // 0xA8, 0xB68, from 0x294
    uint8_t unkAC[4];
    Vec4 attachedPosition;         // 0xB0, 0xB70, where its body is held, and how it's turned
    Vec4 attachedRotation;         // 0xC0, 0xB80
    float drag[3];                 // 0xD0, 0xB90, from 0x280: its drag, the most speed that's for, its drag in water
    int32_t setsModelValues;       // 0xDC, 0xB9C, from 0x2A0
    uint8_t modelValues[8];        // 0xE0, 0xBA0, the first six from 0x2A1 on
    uint32_t locatorChallengeBits; // 0xE8, 0xBA8, from 0x2A8
    int32_t isBeingSuckedUp;       // 0xEC, 0xBAC
    int32_t queryMaskBefore;                 // 0xBB0
    uint8_t unkF4[4];
    float lifetime;     // 0xF8, 0xBB8, from 0x298
    float calloutDelay; // 0xFC, 0xBBC, 5 to 15 at random
};

// A background's fields (game/background.h), likewise.
struct EntityAvatarBackgroundState
{
    int32_t skipsColourClear; // 0x00, 0xAC0, set while it holds g_backgroundSkipsColourClear up
    float boundsBelow;        // 0x04, 0xAC4, from its params: how far the world's bounds reach below its own
    float boundsAbove;        // 0x08, 0xAC8, and above them
    uint8_t unk0C[8];
    int32_t fixesBodies; // 0x14, 0xAD4, set: its bodies are made fixed after its next step
};

// The World of Sport avatars' fields (game/avatars_world_of_sport.h), likewise.
struct EntityAvatarBallState
{
    int32_t makesNoBody;          // 0x00, 0xAC0, set, it has no body of its own making
    int32_t usesModelRadius;      // 0x04, 0xAC4, set, radius comes from its model
    float radius;                 // 0x08, 0xAC8, its radius
    float angularDamping;         // 0x0C, 0xACC, its body's +0x188
    int32_t isInObjectGrid;       // 0x10, 0xAD0, set to be in the world's object grid
    int32_t isBodyCentred;        // 0x14, 0xAD4, set, its body is centred on it rather than resting on it
    int32_t hoversUntilTouched;   // 0x18, 0xAD8, set until something touches it: it hovers at startPosition
    int32_t wasTouched;           // 0x1C, 0xADC, set by that touch
    int32_t isHoverActionInWorld; // 0x20, 0xAE0, set while hoverAction is in the world
    float restLinearDamping;      // 0x24, 0xAE4, its body's +0x184 at rest, once it has been slow for 2 seconds
    float dampedSpeed;            // 0x28, 0xAE8, the speed that falls to 0 at
    float waterDrag;              // 0x2C, 0xAEC, how much water slows it
    float slowTime;               // 0x30, 0xAF0, how long it has been that slow
    Vec4 startPosition;           // 0x40, 0xB00, where it started
    Vec4 startRotation;           // 0x50, 0xB10, and its rotation
    class BasketballHoopAction* hoverAction; // 0x60, 0xB20
    int32_t floatsAtHeight; // 0x64, 0xB24, set to have floatAction
    float floatHeight;      // 0x68, 0xB28, floatAction's height
    float floatDistance;    // 0x6C, 0xB2C, the distance it's measured in
    float floatSpeed;       // 0x70, 0xB30, the speed at that distance
    float floatTime;        // 0x74, 0xB34, how long it takes to reach it
    class HavokActionFloatAtHeight* floatAction; // 0x78, 0xB38
};
struct EntityAvatarWorldOfSportBallCoverState
{
    AssetId bounceCue;           // 0x00, 0xAC0, the cue as something bounces off it
    float bounceInterval;        // 0x04, 0xAC4, how long until the next can
    float bounceDelayLeft;       // 0x08, 0xAC8, how much of that is left
    float unk0C;                 // 0xACC
    float ownScale;              // 0x10, 0xAD0, its own scale
    float currentScale;          // 0x14, 0xAD4, the scale it has now
    float wobbleFactor;          // 0x18, 0xAD8, the wobble's factor
    float wobbleAngle;           // 0x1C, 0xADC, and its angle
    float wobbleTimeLeft;        // 0x20, 0xAE0, how long it still wobbles
    InlineArray bouncedEntities; // 0x24, 0xAE4, WorldOfSportBallCoverEntries
};
struct EntityAvatarWorldOfSportDartboardPlatformState
{
    float moveTime;     // 0x00, 0xAC0, how long a move takes
    float fullMoveTime; // 0x04, 0xAC4, the same from its params
    float moveTimeLeft; // 0x08, 0xAC8, how much of it is left
    Vec4 platformRise;  // 0x10, 0xAD0, how far up "Top" and "group1" go in state 2
    Vec4 wreathRise;    // 0x20, 0xAE0, "group3" and "wreathblock" in state 3
    Vec4 fullRise;      // 0x30, 0xAF0, and all of them in state 4
    Vec4 bottomRise;    // 0x40, 0xB00, a third of platformRise
    Vec4 middleRise;    // 0x50, 0xB10, two thirds
    struct WorldOfSportDartboardPart* platformPart; // 0x60, 0xB20, the last of "group1"
    HavokReferencedObject* unk64; // 0xB24
    InlineArray parts;             // 0x68, 0xB28, WorldOfSportDartboardParts
    Vec4 platformRotation;         // 0x80, 0xB40, the platform's rotation
    EntityPhantom standersPhantom; // 0x90, 0xB50, who is on it
    AssetId standInAsset;          // 0x160, 0xC20, set, a fixed avatar stands in for its bodies
    AssetId raisedAsset;           // 0x164, 0xC24, the avatar state 4 raises
    struct Entity* raisedAvatar; // 0x168, 0xC28, that avatar
    int32_t isAvatarRaised;           // 0x16C, 0xC2C, set while it's raised
    int32_t state;                    // 0x170, 0xC30, its state, 1 to 4
    int32_t wantedState;              // 0x174, 0xC34, the one it's asked for
    int32_t nextState;                // 0x178, 0xC38, and the one it's going to
    uint32_t platformChallengeGroups; // 0x17C, 0xC3C, the challenge groups that ask for state 2
    uint32_t wreathChallengeGroups;   // 0x180, 0xC40, for 3
    uint32_t fullChallengeGroups;     // 0x184, 0xC44, and for 4
    Vec4 upAxis;                      // 0x190, 0xC50, its up axis
    Matrix44 platformTurn;            // 0x1A0, 0xC60, the platform's turn since the start
    float maxTip;                     // 0x1E0, 0xCA0, how far it tips under 100 of weight
    int32_t staysStill;               // 0x1E4, 0xCA4, set while it keeps still
    int32_t sways;                    // 0x1E8, 0xCA8, set without maxTip: it sways by itself
    int32_t hasParts;                 // 0x1EC, 0xCAC, set once parts is made
    AssetId regionTexture;            // 0x1F0, 0xCB0, "regiontexture"
    class RegionWalls* regionWalls; // 0x1F4, 0xCB4
};
struct EntityAvatarWorldOfSportDominoState
{
    int32_t state;        // 0x00, 0xAC0, 0 standing, 1 moving, 2 toppled
    Vec4 startPosition;   // 0x10, 0xAD0, where it started
    float startAngles[3]; // 0x20, 0xAE0, and its angles
};
struct EntityAvatarWorldOfSportHoopState
{
    int32_t score;          // 0x00, 0xAC0, its score
    int32_t state;          // 0x04, 0xAC4, its state, 0 to 7
    float stateTime;        // 0x08, 0xAC8, how long it has been in it
    float maxRise;          // 0x0C, 0xACC, how far up it may go
    float risePerPoint;     // 0x10, 0xAD0, how far each point takes it
    float riseDelay;        // 0x14, 0xAD4, how long after a point it does
    float riseDelayLeft;    // 0x18, 0xAD8, how much of that is left
    float moveTime;         // 0x1C, 0xADC, how long a move takes
    float moveDownTime;     // 0x20, 0xAE0, and the one back down
    Vec4 moveStart;         // 0x30, 0xAF0
    Vec4 moveTarget;        // 0x40, 0xB00, where it's going
    float moveTimeLeft;     // 0x50, 0xB10, how much of the move is left
    float moveDuration;     // 0x54, 0xB14
    float unk58;            // 0xB18
    Vec4 startPosition;     // 0x60, 0xB20, where it started
    Vec4 startRotation;     // 0x70, 0xB30, and its rotation
    Vec4 restPosition;      // 0x80, 0xB40, where it rests
    Vec4 unk90;             // 0xB50
    int32_t wantsNextState; // 0xA0, 0xB60, asks states 5 and 6 for the next one
    EntityPhantom scorePhantom; // 0xB0, 0xB70, the cylinder that scores
    int32_t needsNewTarget;    // 0xC40
    float scoreRadius; // 0x184, 0xC44, the cylinder's radius
    float scoreLength; // 0x188, 0xC48, and length
    InlineArray scoredBalls; // 0x18C, 0xC4C, WorldOfSportHoopEntries
    int32_t ballType; // 0x1A0, 0xC60, the object type that scores
    class BasketballHoopAction* hoverAction; // 0x1A4, 0xC64
    InlineArray hoverSounds; // 0x1A8, 0xC68, WorldOfSportHoopSounds
    AssetId hoverCue; // 0x1BC, 0xC7C, their cue as it hovers
    AssetId riseCue;  // 0x1C0, 0xC80, and as it rises
};
struct EntityAvatarWorldOfSportHurdleState
{
    int32_t state;       // 0x00, 0xAC0, 0 down, 1 up, 2 rising, 3 going down
    float stateTime;     // 0x04, 0xAC4, how long it has been that
    float riseHeight;    // 0x08, 0xAC8, its height when up
    float riseTime;      // 0x0C, 0xACC, how long it takes to rise
    float sinkTime;      // 0x10, 0xAD0, and to go down
    Vec4 moveStart;      // 0x20, 0xAE0, where its move started
    Vec4 moveTarget;     // 0x30, 0xAF0, where it ends
    float moveTimeLeft;  // 0x40, 0xB00, how much time of it is left
    float moveDuration;  // 0x44, 0xB04, out of this
    Vec4 downPosition;   // 0x50, 0xB10, where it is when down
    Vec4 startRotation;  // 0x60, 0xB20, its rotation
    Vec4 upPosition;     // 0x70, 0xB30, where it is when up
    int32_t wantsChange; // 0x80, 0xB40, asks it to change over
    InlineArray dusts; // 0x84, 0xB44, WorldOfSportHurdleDusts
};
struct EntityAvatarWorldOfSportPizzaStallState
{
    uint8_t unk00[4];
    AssetId pizzaAsset;          // 0x04, 0xAC4, what it makes
    uint32_t maxPizzas;          // 0x08, 0xAC8, how many it can have out
    InlineArray pizzas;          // 0x0C, 0xACC, WorldOfSportPizzaStallEntries
    Vec4 startPosition;          // 0x20, 0xAE0, where it started
    float startAngles[3];        // 0x30, 0xAF0, and its angles
    int32_t wasBoltHeadTurnable; // 0x3C, 0xAFC, whether its bolt head was last told it can turn
    int32_t unk40;               // 0xB00
    struct Effect* spawnLocator; // 0x44, 0xB04, its "pizzaSpawnLocator"
    float pizzaSpeed;     // 0x48, 0xB08, how fast they leave it
    float timeSincePizza; // 0x4C, 0xB0C, the time since the last
};
struct EntityAvatarWorldOfSportRostrumState
{
    EntityPhantom standersPhantom; // 0x00, 0xAC0, the box round it
    int32_t placedCount;           // 0xD0, 0xB90, how many stand on a place of theirs
    int32_t standerType;           // 0xD4, 0xB94, their object type
    Vec4 placeOffsets[3];          // 0xE0, 0xBA0, its places, in its own space
    int32_t arePlacesTaken[3];     // 0x110, 0xBD0, set while taken
    struct HudIndicatorSet* indicators; // 0x11C, 0xBDC
    struct Entity* standers[3]; // 0x120, 0xBE0, who is to stand on them
    int32_t havePlaceIndicators[3];   // 0x12C, 0xBEC, set while the place has its indicator
    int32_t haveStanderIndicators[3]; // 0x138, 0xBF8, and while who is to stand there has
    float maxStandSpeed;              // 0x144, 0xC04, the speed that's too fast to stand
    float placeRange;                 // 0x148, 0xC08, how far off in x or z a place still counts
    float placeHeightRange;           // 0x14C, 0xC0C, and in height
    float placeHeight;                // 0x150, 0xC10, how high over it they are
    Vec4 boxSize;                     // 0x160, 0xC20, the box's size
};
struct EntityAvatarWorldOfSportSumoBlockState
{
    AssetId impactCue;     // 0x00, 0xAC0, its impact cue
    float impactInterval;  // 0x04, 0xAC4, how long until it can play again
    float impactDelayLeft; // 0x08, 0xAC8, how much of that is left
    float minImpulse;      // 0x0C, 0xACC, the impulse it takes
};
struct EntityAvatarTestTrackHurdleState
{
    int32_t isBroken; // 0x00, 0xAC0, set once a part of it has come off
};

// The Banjoland classes' fields (game/avatars_banjoland.h), likewise; the ones deriving from props after a prop's.
struct EntityAvatarBanjolandCactusState
{
    int32_t state;             // 0x00, 0xAC0, its state, 0 to 3
    struct Entity* lastHitter; // 0x04, 0xAC4, who hit it last
    float upTime;              // 0x08, 0xAC8, how long it stays up
    float upTimeLeft;          // 0x0C, 0xACC, how much of that is left
    float maxImpact;           // 0x10, 0xAD0, the impact that sends it off fastest
    uint8_t unk14[4];
    float minImpact;    // 0x18, 0xAD8, the least impact that moves it
    float speed;        // 0x1C, 0xADC, its speed
    float height;       // 0x20, 0xAE0, how high it is
    float maxSpeed;     // 0x24, 0xAE4, the speed the hardest hit gives
    float acceleration; // 0x28, 0xAE8, and what slows it
    uint32_t fallCue;   // 0x2C, 0xAEC, the cue as it comes down
    uint32_t riseCue;   // 0x30, 0xAF0, as it goes up
    uint32_t topCue;    // 0x34, 0xAF4, and at the top
    AudioEmitterHandle cueEmitter; // 0x38, 0xAF8
    RenderGraphEffects* modelEffects; // 0x44, 0xB04
};
struct EntityAvatarBanjolandCactusPlatformState
{
    int32_t hasToldCactus;        // 0x00, 0xAC0, 1 once it has told the cactus, until nothing touches it
    float hardestImpact;          // 0x04, 0xAC4, the hardest impact so far
    float impactTimeLeft;         // 0x08, 0xAC8, how long it still adds impacts up
    int32_t isMeasuring;          // 0x0C, 0xACC, set while it does
    struct Entity* hardestHitter; // 0x10, 0xAD0, whose the hardest was
};
struct EntityAvatarBanjolandChristmasTreeLightState : EntityAvatarPropsState
{
    RenderGraphEffects* modelEffects; // 0x100, 0xBC0
    float startOffset;                // 0x104, 0xBC4, the U offset it starts at
    int32_t needsStartOffset;         // 0x108, 0xBC8, set until it's there
    float runOnTime;                  // 0x10C, 0xBCC, how long it runs on once isAttached is clear
    int32_t needsNewSpeed;            // 0x110, 0xBD0, set to pick currentSpeed again
    uint8_t unk114[4];
    float currentSpeed; // 0x118, 0xBD8, its speed now
    float minSpeed;     // 0x11C, 0xBDC, the speeds it's picked from
    float maxSpeed;     // 0x120, 0xBE0
    float normalSpeed;  // 0x124, 0xBE4, the speed while isAttached is set
};
struct EntityAvatarBanjolandInfoPointState : EntityAvatarPropsState
{
    int32_t wantsFlash; // 0x100, 0xBC0, set to flash for a step
};
struct EntityAvatarBanjolandLoggoState
{
    EntityPhantom reachPhantom; // 0x00, 0xAC0, the cylinder it opens for
    uint8_t unkD0[0xD0];
    float reachLength;   // 0x1A0, 0xC60, the cylinder's length
    float reachRadius;   // 0x1A4, 0xC64, and radius
    int32_t openForType; // 0x1A8, 0xC68, the object type it opens for
    int32_t state;       // 0x1AC, 0xC6C, 0 open, 1 closed, 2 opening, 3 closing
    float doorTime;      // 0x1B0, 0xC70, how long the doors take
    float doorTimeLeft;  // 0x1B4, 0xC74, how much of that is left
    float doorSpeed;     // 0x1B8, 0xC78, the doors' speed
    void* doorBodies[6]; // 0x1BC, 0xC7C, their bodies
};
// A place on an entity, or of its own: the entity, then the place's position, direction and rotation there.
struct BanjolandMansionFrame
{
    struct Entity* entity; // 0x00
    Vec4 position;         // 0x10
    Vec4 direction;        // 0x20
    Vec4 rotation;         // 0x30
};
// One of a mansion piece's two joins, 144 bytes on the Xbox.
struct BanjolandMansionJoin
{
    BanjolandMansionFrame ownFrame;   // 0x00, its own side
    BanjolandMansionFrame otherFrame; // 0x40, the other piece's
    int32_t otherPiece;               // 0x80, the piece that goes there
    int32_t isJoined;                 // 0x84, set once otherFrame is
};
struct EntityAvatarBanjolandMansionPieceState
{
    int32_t piece; // 0x00, 0xAC0, the piece it is, 1 to 4
    BanjolandMansionJoin joins[2];    // 0x10, 0xAD0
    BanjolandMansionFrame placeFrame; // 0x130, 0xBF0, where it goes, on the world's background
    int32_t joinedCount;              // 0x170, 0xC30, how many pieces have joined it
    int32_t isNearPlace;              // 0x174, 0xC34, set once it's near enough to go there
    Vec4 nearMiddle;                  // 0x180, 0xC40, its middle then
    Vec4 nearRotation;                // 0x190, 0xC50, and its rotation
    float placingTime;                // 0x1A0, 0xC60, clear until it has been put there, then -1
    int32_t isInPlace;                // 0x1A4, 0xC64, set once it's in place
    int32_t hasQueuedDialog;          // 0x1A8, 0xC68, set once its dialog has been queued
    struct Entity* blockingPiece;     // 0x1AC, 0xC6C, a piece that goes with neither of its joins
    EntityPhantom placePhantom;       // 0x1B0, 0xC70, the box where it goes
    Vec4 placeMiddle;                 // 0x280, 0xD40, that place's middle
    float placeAngles[3];             // 0x290, 0xD50, and its angles
    AssetId blockedDialog;            // 0x29C, 0xD5C, the dialog when something is in the way
};
struct EntityAvatarBanjolandTargetzanState
{
    int32_t state;      // 0x00, 0xAC0, its state: 0 down, 1 rising, 2 going down, 3 about to spit, 4 spitting
    float stateTime;    // 0x04, 0xAC4, how long it has been in it
    float riseHeight;   // 0x08, 0xAC8, how high it rises
    float riseTime;     // 0x0C, 0xACC, how long states 1 to 4 last
    float sinkTime;     // 0x10, 0xAD0
    float aimTime;      // 0x14, 0xAD4
    float spitTime;     // 0x18, 0xAD8
    Vec4 moveStart;     // 0x20, 0xAE0, where it's moving from
    Vec4 moveTarget;    // 0x30, 0xAF0, and to
    float moveTimeLeft; // 0x40, 0xB00, how much is left of that
    float moveDuration; // 0x44, 0xB04, how long it takes
    Vec4 downPosition;  // 0x50, 0xB10, its place when down
    Vec4 startRotation; // 0x60, 0xB20, its rotation
    Vec4 upPosition;    // 0x70, 0xB30, its place when up
    struct Effect* mouthLocator; // 0x80, 0xB40, its "mouthLocator"
    AssetId spitAsset; // 0x84, 0xB44, what it spits
    int32_t wantsRise; // 0x88, 0xB48, set to rise
    float spatScale;   // 0x8C, 0xB4C, the scale growingSpat had
    float spatRadius;  // 0x90, 0xB50, growingSpat's radius, 0 once it has grown
    float spitSpeed;   // 0x94, 0xB54, how fast that flies
    float flightTime;  // 0x98, 0xB58, how long it flies, 20 over spitSpeed
    struct Entity* growingSpat; // 0x9C, 0xB5C, what it spat last, until it has grown
    int32_t hasSaidOut;           // 0xA0, 0xB60, set once it has said it's out of them
    uint32_t maxSpitCount;        // 0xA4, 0xB64, the most it has out at once
    uint8_t unkA8;                // 0xB68
    int32_t isSwitchedOn;         // 0xAC, 0xB6C, set by its switch: it keeps on
    int32_t wasLookedAt;          // 0xB0, 0xB70, set once the camera has looked at it
    int32_t isLookedAt;           // 0xB4, 0xB74, set while it does
    int32_t awaitsChallengeStart; // 0xB8, 0xB78, set from objMsgId_Banjo_Challenge_FullyInitialised to its start
    InlineArray dusts;        // 0xBC, 0xB7C, BanjolandTargetzanDust entries
    InlineArray spatEntities; // 0xD0, 0xB90, what it has out, Entity pointers
};
struct EntityAvatarBanjolandClankerEyeState : EntityAvatarPropsState
{
    float blinkDelay;             // 0x100, 0xBC0, the time until it blinks
    int32_t isFirstEye;           // 0x104, 0xBC4, set on the first eye in the world
    float turnAngle;              // 0x108, 0xBC8, how far it's turned
    float targetAngle;            // 0x10C, 0xBCC, and where to
    int32_t hasReleasedTargetBox; // 0x110, 0xBD0, set while it has let go of its grid box
    AssetId defeatedDialog;       // 0x114, 0xBD4, its dialogs: when it's done for,
    AssetId targetGoneDialog;     // 0x118, 0xBD8, when what it watches is gone,
    AssetId hitDialog;            // 0x11C, 0xBDC, when it's hit
    AssetId targetSeenDialog;     // 0x120, 0xBE0, and when it sees that near
    const AssetId* lastDialog;    // 0x124, 0xBE4, the last one queued
    int32_t lastDialogId;         // 0x128, 0xBE8, its id, or -1
    float timeSinceDialog;        // 0x12C, 0xBEC, how long ago that was
    float quietTimeLeft;          // 0x130, 0xBF0, how long it still keeps quiet
    float minQuietTime;           // 0x134, 0xBF4, picked from this
    float maxQuietTime;           // 0x138, 0xBF8, to this
    int32_t hasSaidDefeated;      // 0x13C, 0xBFC, set once defeatedDialog has been queued
    int32_t isChallengeRunning;   // 0x140, 0xC00, set while its challenge runs
    int32_t watchedType;          // 0x144, 0xC04, the object type it watches
    float minHitDamage;           // 0x148, 0xC08, the least damage it minds
};
struct EntityAvatarBanjolandSecurityCameraState : EntityAvatarPropsState
{
    int32_t state;   // 0x100, 0xBC0, its state: 0 off, 1 standing, 2 going off, 3 going on
    float stateTime; // 0x104, 0xBC4, how long it has been in it
    uint8_t unk108[4];
    float unk10C;                // 0xBCC, an angle
    float unk110;                // 0xBD0
    float unk114[6];             // 0xBD4, angles
    float unk12C;                // 0xBEC
    float turnOnBlinkTime;       // 0x130, 0xBF0, how long its light blinks at in state 3
    float onBlinkTime;           // 0x134, 0xBF4, and in state 1
    int32_t isBoltHeadActive;    // 0x138, 0xBF8, set while its bolt head is active
    int32_t lastIndicatorStatus; // 0x13C, 0xBFC, the last objMsgId_Avatar_SetIndicatorActiveStatus passed on, or -1
    int32_t hasBegun;            // 0x140, 0xC00, set once its scene has begun with a body
    AssetId placedAsset;         // 0x144, 0xC04, what it puts where it is
    float timeSinceBlink;        // 0x148, 0xC08, the time since its light changed
    float boltHeadWaitTime;      // 0x14C, 0xC0C, what it registers with its bolt head
    AssetId unk150;              // 0xC10
    void* unk154;                // 0xC14, unk150's asset
    float unk158;                // 0xC18
    uint8_t unk15C[8];
    int32_t unk164;  // 0xC24
    struct Entity* placedAvatar; // 0x168, 0xC28, what it put there
};

// The fields of the avatars no level owns (game/avatar_contact_detector.h, game/avatars_gates.h), likewise.
struct EntityAvatarContactDetectorState
{
    int32_t unk00;                  // 0xAC0, from its params' 0x20C
    float inactiveDelay;            // 0x04, 0xAC4, how long without a contact sets isInactive
    float timeSinceContact;         // 0x08, 0xAC8, how long it has been
    int32_t isInactive;             // 0x0C, 0xACC
    int32_t hasFirstContact;        // 0x10, 0xAD0, set once firstEntity and firstPart hold its first contact
    int32_t wasHitHard;             // 0x14, 0xAD4, set by one hard enough, for kind 1
    struct Entity* firstEntity;     // 0x18, 0xAD8, whom that was with
    uint32_t firstPart;             // 0x1C, 0xADC, and the part of it
    int32_t driverType;             // 0x20, 0xAE0, the object tag its contacts' drivers need, 0 for any
    float reportInterval;           // 0x24, 0xAE4, least time between objMsgId_Banjo_Challenge_ContactedObject, or 0
    float reportDelayLeft;          // 0x28, 0xAE8, what's left of it
    int32_t reportCount;            // 0x2C, 0xAEC, how many it has sent
    struct Entity* contactEntity;   // 0x30, 0xAF0, whom this step's contact is with
    struct Entity* stickyBallOwner; // 0x34, 0xAF4, whose sticky ball holds it
    struct Entity* flippedBy;       // 0x38, 0xAF8, who flipped it
    int32_t snapsToLevelShape;      // 0x3C, 0xAFC, set, it goes to the level shape it's put down in
    uint32_t contactKind;           // 0x40, 0xB00, which contacts count, 0 to 5
    uint32_t contactCue;            // 0x44, 0xB04, the cue a contact plays
    AudioEmitterHandle cueEmitter; // 0x48, 0xB08
    float cueInterval;  // 0x54, 0xB14, the least time between two of it
    float cueImpulse;   // 0x58, 0xB18, the impulse that plays it
    float cueDelayLeft; // 0x5C, 0xB1C, what's left of cueInterval
};
struct EntityAvatarAirGatePlayerLook // 24 bytes on the Xbox
{
    float trailAngle;    // 0x00, how far its trails have turned
    uint32_t colour;     // 0x04, its colour, 0xRRGGBBAA
    int32_t isShown;     // 0x08, set while it shows
    int32_t isFadingOut; // 0x0C, set while it fades out
    float opacity;       // 0x10, its opacity then
    int32_t state;       // 0x14, its state, 0 to 5
};
struct EntityAvatarAirGateState
{
    InlineArray trails;                  // 0x00, 0xAC0, its trails, as AirGateTrail
    int32_t isRectangle;                 // 0x14, 0xAD4, set for a rectangle, else it's a circle
    float radius;                        // 0x18, 0xAD8, its radius or half width
    float halfHeight;                    // 0x1C, 0xADC, its half height
    float trailSize;                     // 0x20, 0xAE0, a trail's size
    float time;                          // 0x24, 0xAE4, its time
    float trailSpeed;                    // 0x28, 0xAE8, how fast the trails go, in radians
    class AirGateEffect* gateEffect;     // 0x2C, 0xAEC, its middle and trails
    EntityAvatarAirGatePlayerLook playerLooks[2]; // 0x30, 0xAF0, per player slot
};
struct EntityAvatarTimedGateState
{
    uint8_t levelShape;              // 0x00, 0xAC0, the level shape its phantom has the size of
    HavokReferencedObject* phantom; // 0x04, 0xAC4, that phantom, an hkpAabbPhantom
    AssetId unk08;                     // 0xAC8, from its params' 0x1C4
    AssetId openScript;                // 0x0C, 0xACC, the script as it opens
    AssetId waterBackScript;           // 0x10, 0xAD0, the script once the water is back
    AssetId waterDropScript;           // 0x14, 0xAD4, the script as the water goes
    AssetId shutDialog;                // 0x18, 0xAD8, what a player it stays shut to is told
    struct Entity* visitor;            // 0x1C, 0xADC, the player or vehicle in its phantom
    int32_t state;                     // 0x20, 0xAE0, 2 once it's open
    uint32_t openFlag;                 // 0x24, 0xAE4, the flag that opens it
    uint32_t startOpenFlag;            // 0x28, 0xAE8, the flag that has it open from the start
    uint32_t requests;                 // 0x2C, 0xAEC, flags: 1 starts it opening
    class HavokActionLift* liftAction; // 0x30, 0xAF0, what moves it
    uint8_t unk34[4];
    float gateRise;          // 0x38, 0xAF8, how far it goes up
    int32_t isRising;        // 0x3C, 0xAFC, set until it's up
    int32_t waterId;         // 0x40, 0xB00, the level's water its bolt head lets out
    int32_t waterBody;       // 0x44, 0xB04, that one's body, or -1
    float waterDrop;         // 0x48, 0xB08, how far down that goes
    float waterDropTime;     // 0x4C, 0xB0C, how long it takes
    float waterDownTime;     // 0x50, 0xB10, how long it stays down
    float waterDownTimeLeft; // 0x54, 0xB14, what's left of it
    int32_t isWaterDown;     // 0x58, 0xB18, set while it's down
    float dialogDelay;       // 0x5C, 0xB1C, the time until it tells the player again
};
struct EntityAvatarWaterDetectorState
{
    float unk00;            // 0xAC0, 0.01 from the start
    int32_t hasBeenInWater; // 0x04, 0xAC4, set once it has been in water
    int32_t hasSetCurrent;  // 0x08, 0xAC8, set once it has given the level's water a current
    float currentTime;      // 0x0C, 0xACC, that current's length of time
    float currentRadius;    // 0x10, 0xAD0, its radius
    float currentStrength;  // 0x14, 0xAD4, and its strength
};
struct EntityAvatarCPUBrightnessControlUnitState
{
    int32_t isTurnedDown;      // 0x00, 0xAC0, set while its bolt head has the light turned down
    float brightnessChange;  // 0x04, 0xAC4, by how much
    uint32_t initialColour;  // 0x08, 0xAC8, its colour until then
    struct Entity* boltHead; // 0x0C, 0xACC, the bolt head that turns it
};
struct EntityAvatarCPUBugZapperSlot // 20 bytes on the Xbox
{
    class ZapperEffect* bolts; // 0x00, the bolts to what it zaps
    int32_t isZapping;         // 0x04, set while it zaps
    struct Entity* target;     // 0x08, that
    struct Entity* lastZapped; // 0x0C, the last one done
    float zapTimeLeft;         // 0x10, what's left of the time it takes
};
struct EntityAvatarCPUBugZapperState
{
    EntityPhantom boxPhantom;           // 0x00, 0xAC0, its box
    int32_t zappedType;                 // 0xD0, 0xB90, the object tag it zaps
    CalloutEffects switchEffects;       // 0xD4, 0xB94, what's started as it's turned on or off
    int32_t state;                      // 0x13C, 0xBFC, 0 while it's on
    float zapTime;                      // 0x140, 0xC00, how long a zap takes
    EntityAvatarCPUBugZapperSlot* slots; // 0x144, 0xC04, what it can zap at once
    int32_t slotCount;                  // 0x148, 0xC08, how many
    float boxSizeX;                     // 0x14C, 0xC0C, its box's sizes
    float boxSizeY;                     // 0x150, 0xC10
    float boxSizeZ;                     // 0x154, 0xC14
    Vec4 zapPoint;                      // 0x160, 0xC20, its "zapped" locator, where they're drawn to
};
struct EntityAvatarCPUConsoleAccessHatchState
{
    uint8_t unk00[0x10];
    Vec4 startPosition;     // 0x10, 0xAD0, where it is from the start
    Vec4 movedPosition;     // 0x20, 0xAE0, where it goes for its challenges
    uint32_t challengeBits; // 0x30, 0xAF0, those challenges' bits
};
struct EntityAvatarCPUFlubberFallState
{
    Vec4 bounds[2];                 // 0x00, 0xAC0, its box, min and max
    HavokReferencedObject* phantom; // 0x20, 0xAE0, the hkpAabbPhantom over that
    Vec4 halfExtents;               // 0x30, 0xAF0, half its size
};
struct EntityAvatarCPUFlubberSpongeState
{
    Vec4 ropeAnchorOnSponge; // 0x00, 0xAC0, where the rope is on the sponge
    Vec4 ropeAnchorOnMount;  // 0x10, 0xAD0, and on what it hangs from
    uint8_t unk20[0x14];
    float ropeLength;          // 0x34, 0xAF4, the rope's length
    float challengeRopeLength; // 0x38, 0xAF8, that in its challenges
    float normalRopeLength;    // 0x3C, 0xAFC, and out of them
    float respawnDepth;        // 0x40, 0xB00, how far below itself it puts the sponge back
    float unk44;               // 0xB04
    float calloutRange;        // 0x48, 0xB08, how near a player gets for its callout
    float releaseForce;        // 0x4C, 0xB0C, how hard the rope pulls before it lets go of a sponge on a sticky ball
    AssetId ropeAsset;         // 0x50, 0xB10, the rope's asset
    struct Entity* rope;       // 0x54, 0xB14, the rope
    AssetId mountAsset;        // 0x58, 0xB18, what the sponge hangs from
    AssetId spongeAsset;       // 0x5C, 0xB1C, the sponge
    struct Entity* mount;      // 0x60, 0xB20, the first of those two
    struct Entity* sponge;     // 0x64, 0xB24, and the second
    uint8_t unk68[4];
    int32_t unk6C;                // 0xB2C
    float unk70;                  // 0xB30
    float unk74;                  // 0xB34
    int32_t unk78;                // 0xB38
    int32_t hasRope;              // 0x7C, 0xB3C, set once the rope is made
    int32_t areBothInWorld;       // 0x80, 0xB40, set once both are in a world
    uint32_t challengeBits;       // 0x84, 0xB44, its challenges' bits
    int32_t isSpongeHeld;         // 0x88, 0xB48, set while the rope holds the sponge
    CalloutEffects spongeEffects; // 0x8C, 0xB4C, what callout 62 started, which goes with the sponge
};
struct EntityAvatarCPUFlubberSpongeSpongeState
{
    float fillTimeLeft;       // 0x00, 0xAC0, how much it can still soak up, in seconds
    float fillTime;           // 0x04, 0xAC4, that from the start
    int32_t isInEnclosedArea; // 0x08, 0xAC8, set while it's in an enclosed area
    int32_t isInFlubber;      // 0x0C, 0xACC, set by flubber until the next step
    int32_t isStuckToBall;    // 0x10, 0xAD0, set while a sticky ball holds it
    int32_t isInChallenge;    // 0x14, 0xAD4, set in its challenges
    uint32_t fullColour;      // 0x18, 0xAD8, its colour once full
};
struct EntityAvatarCPUFlubberUnitState
{
    uint32_t tabletState;         // 0x00, 0xAC0, 0 with its tablet held, 1 while it's to be held and 2 without one
    int32_t startsWithTablet;     // 0x04, 0xAC4, set to have a tablet from the start
    struct Effect* tabletLocator; // 0x08, 0xAC8, its "tabletLocator"
    void* tabletBody;             // 0x0C, 0xACC, the tablet's body
    struct Entity* tablet;        // 0x10, 0xAD0, the tablet
    AssetId tabletAsset;          // 0x14, 0xAD4, and its asset
    uint8_t unk18[8];
    Vec4 tabletPosition; // 0x20, 0xAE0, where it's held
    Vec4 tabletRotation; // 0x30, 0xAF0, and how it's turned
};
struct EntityAvatarCPUGamePlayCreatorLocatorState
{
    int32_t isHologramShown;      // 0x00, 0xAC0, set while its hologram shows
    uint32_t challengeBits;       // 0x04, 0xAC4, its challenges' bits
    uint32_t unk08;               // 0xAC8
    AssetId blueprint;            // 0x0C, 0xACC, the blueprint it wants
    struct Entity* wantedVehicle; // 0x10, 0xAD0, a see-through vehicle made from it
    Vec4 shapeCentre;             // 0x20, 0xAE0, where its shape is
    Vec4 wantedRotation;          // 0x30, 0xAF0, how the see-through one is turned
    struct Entity* lastVisitor;   // 0x40, 0xB00, the last one its phantom held
    uint8_t unk44[4];
    int32_t isHoldDone;                  // 0x48, 0xB08, set once the vehicle has been held long enough
    float holdTimeLeft;                  // 0x4C, 0xB0C, what's left of that time
    float holdTime;                      // 0x50, 0xB10, and all of it
    int32_t levelShape;                  // 0x54, 0xB14, its level shape
    float pulseSpeed;                    // 0x58, 0xB18, how fast the see-through one pulses, in radians
    float pulseAngle;                    // 0x5C, 0xB1C, how far along it is
    class HologramEffect* hologram;         // 0xB20, a hologram nothing sets
    HavokReferencedObject* shapePhantom; // 0x64, 0xB24, the hkpAabbPhantom over its shape
    uint8_t unk68[8];
    class HavokActionFloaty* rockAction; // 0x70, 0xB30, what rocks the vehicle it holds
    Vec4 holdPosition;                   // 0x80, 0xB40, where that's drawn to
    Vec4 holdRotation;                   // 0x90, 0xB50, and how it's turned
    struct Entity* heldVehicle;          // 0xA0, 0xB60, that vehicle
    uint8_t unkA4[0xC];
    uint32_t state;               // 0xB0, 0xB70, 0 off, 1 on, 2 off and 3 on but looking for a vehicle, 4 with one
};
struct EntityAvatarCPULiftState
{
    int32_t state;                     // 0x00, 0xAC0, its action's state: 0 down, 1 up, 2 at the top, 3 at the bottom
    float waitTime;                    // 0x04, 0xAC4, how long it waits at an end
    float travel;                      // 0x08, 0xAC8, how far it goes, down when negative
    float speed;                       // 0x0C, 0xACC, its speed
    float motorStrength;               // 0x10, 0xAD0, its motor's strength
    float motorDamping;                // 0x14, 0xAD4, and damping
    Vec4 bodyPosition;                 // 0x20, 0xAE0, where its body is
    class HavokActionLift* liftAction; // 0x30, 0xAF0, what moves it
    void* body;                        // 0x34, 0xAF4, its body
    uint32_t moveCue;                  // 0x38, 0xAF8, the cue as it moves
    uint32_t stopCue;                  // 0x3C, 0xAFC, and as it stops
    AudioEmitterHandle cueEmitter;     // 0x40, 0xB00, that sound
    int32_t cueState;                  // 0x4C, 0xB0C, the state it's for
    AssetId animation;                 // 0x50, 0xB10, its animation
    float animationShare;              // 0x54, 0xB14, how far through that it is
    uint8_t unk58[8];
    Vec4 previousPosition; // 0x60, 0xB20, where it was a step ago
    Vec4 animationTravel;  // 0x70, 0xB30, how far it goes in a loop of the animation: 20 up
};
struct EntityAvatarCPUSpinningDiskState
{
    float actSpeeds[7];            // 0x00, 0xAC0, its speeds, by the act the level's played in; a replay takes the last
    float currentSpeed;            // 0x1C, 0xADC, the one it has
    struct MovingPart* diskPart;   // 0x20, 0xAE0, its "LargeDisk"
    AudioEmitterHandle cueEmitter; // 0x24, 0xAE4
    uint32_t cue;                  // 0x30, 0xAF0, the cue it plays there
};
// The avatars that only look like something (game/avatars_fx.h).
struct EntityAvatarFxAnimEmitterState
{
    struct Emitter
    {
        int32_t emitterHandle; // 0x00, its handle in the world's particle block, or -1
        int32_t bone;          // 0x04, the bone it follows
    } emitters[4]; // 0x00, 0xAC0
    int32_t emitterCount; // 0x20, 0xAE0, how many it has
};
struct EntityAvatarFxExplodePartsState
{
    struct Entity* entity; // 0x00, 0xAC0, itself
    void* ownedBlock;      // 0x04, 0xAC4, a heap block it owns
    int32_t state;         // 0x08, 0xAC8, 1 or 2 once it's going
    float unk10;           // 0xAD0
    float fadeDelay;       // 0x14, 0xAD4, how long until it fades
    float fadeTimeLeft;    // 0x18, 0xAD8, how much of the fading is left
    float fadeTime;        // 0x1C, 0xADC, how long that takes
    int32_t neverFades;    // 0x20, 0xAE0, set, it never fades
    int32_t startCallout;  // 0x24, 0xAE4, the callout it begins with
};
struct EntityAvatarFxMotionBlurState
{
    float timeLeft;       // 0x00, 0xAC0, how long it has left
    float duration;       // 0x04, 0xAC4, and lasts
    int32_t opacity;      // 0x08, 0xAC8, its opacity
    int32_t startOpacity; // 0x0C, 0xACC, that at first
    Vec4 scale;           // 0x10, 0xAD0, its scale
    Vec4 targetScale;     // 0x20, 0xAE0, the one it goes to
    void* heldAsset;      // 0x30, 0xAF0, an asset it holds
    uint32_t unk34;       // 0xAF4
};
struct EntityAvatarMiscAnimDeleteState
{
    float blurDuration; // 0x00, 0xAC0, how long the motion blur it leaves lasts, 0 for none
};
// The Terrorium avatars (game/avatars_terrorium.h).
struct EntityAvatarTerroriumButtonState
{
    AssetId spawnedAsset;     // 0x00, 0xAC0, what it makes where it is
    struct Entity* spawned;   // 0x04, 0xAC4, that once it has
    uint8_t switchId;         // 0x08, 0xAC8, the switch it works
    float stayInTime;         // 0x0C, 0xACC, how long it stays in
    float timeIn;             // 0x10, 0xAD0, how long it has
    float requiredPush;       // 0x14, 0xAD4, the push that presses it
    Vec4 pushAxis;            // 0x20, 0xAE0, the way it goes in
    float travel;             // 0x30, 0xAF0, how far
    float pressedShare;       // 0x34, 0xAF4, how far in it is, 0 to 1
    float wantedShare;        // 0x38, 0xAF8, and is to be
    Vec4 outPosition;         // 0x40, 0xB00, its place when out
    int32_t tellsOnlySpawned; // 0x50, 0xB10, set, it only tells what it made
    int32_t isHeldIn;         // 0x54, 0xB14, set while its challenge holds it in
};
struct EntityAvatarTerroriumFloatberrySeedState
{
    HeatState heat; // 0x00, 0xAC0, how hot it is
    int32_t state;              // 0x60, 0xB20, 0 to 2, 1 while it can change
    int32_t unk64;              // 0xB24
    int32_t unk68;              // 0xB28
    float unk6C;                // 0xB2C
    int32_t unk70;              // 0xB30
    float unk74;                // 0xB34
    float timeSinceChange;      // 0x78, 0xB38, how long since it changed over
    float burnOutTime;          // 0x7C, 0xB3C
    float selfHeatTime;         // 0x80, 0xB40
    float unk84;                // 0xB44
    int32_t endsWhenCold;       // 0x88, 0xB48, set, it goes once it's cold again
    int32_t isDoneWhenHot;      // 0x8C, 0xB4C, set, it's done once it's hot
    int32_t staysOnceCollected; // 0x90, 0xB50, set, nothing works on it once it's collected
    int32_t wasCollected;       // 0x94, 0xB54, set once it's collected
    float tintWeight;           // 0x9C, 0xB5C, 0 to 1
    float floatHeight;          // 0xA0, 0xB60, how high it floats, 0 for not at all
    float floatHeightRange;     // 0xA4, 0xB64, how much higher it may be
    float coldScale;            // 0xA8, 0xB68, its scale when cold
    float hotScale;             // 0xAC, 0xB6C, and hot
    float baseRadius;           // 0xB0, 0xB70, its radius at scale 1
    Vec4 bodyCentre;            // 0xC0, 0xB80, its body's +0x160 at first
    float currentRadius;        // 0xD0, 0xB90, its radius now
    float freeingDamage;        // 0xD4, 0xB94, the damage that frees it, 0 once it's free
    int32_t isHeld;             // 0xD8, 0xB98, set while it's held
    class HoverAction* floatAction; // 0xDC, 0xB9C, what it floats by
    CalloutEffects fireEffects;     // 0xE0, 0xBA0, its effects while it's hot
    CalloutEffects changingEffects; // 0x148, 0xC08, and while it's changing over
};
struct EntityAvatarTerroriumFlowerHeadState
{
    int32_t state;         // 0x00, 0xAC0, its state, 0 to 4
    float openDelay;       // 0x04, 0xAC4, how long until it opens
    float openDelayTime;   // 0x08, 0xAC8, how much of that has gone
    float rustleDelay;     // 0x0C, 0xACC, how long until it rustles
    uint8_t awaitsOpening; // 0x10, 0xAD0, set until it's open
};
struct EntityAvatarTerroriumFungusBallState
{
    int32_t isActive;    // 0x00, 0xAC0, set while it's active
    float maxAddedMass;  // 0x04, 0xAC4, the most mass it gains
    float maxMassHeight; // 0x08, 0xAC8, how high it gains that by
    float burstHeight;   // 0x0C, 0xACC, how high it bursts
    float startHeight;   // 0x10, 0xAD0, the height it started at
    float initialMass;   // 0x14, 0xAD4, its body's mass, below 0 until it's known
    int32_t unk18;       // 0xAD8
    float unk1C;         // 0xADC
    CalloutEffects effects; // 0x20, 0xAE0
};
struct EntityAvatarTerroriumLiquidSquirterState
{
    int32_t unk00;                // 0xAC0
    uint8_t switchId;             // 0x04, 0xAC4, the switch that works it
    float onTime;                 // 0x08, 0xAC8, how long it has been on
    int32_t isOn;                 // 0x10, 0xAD0, set while it's on
    int32_t unk14;                // 0xAD4
    struct Effect* liquidLocator; // 0x1C, 0xADC, its "liquidEffect"
    struct Effect* hitsLocator;   // 0x20, 0xAE0, and "waterLocatorHits"
    int32_t unk24;                // 0xAE4
    float unk28[16];              // 0xAE8
};
struct EntityAvatarTerroriumMudMonsterState : EntityAvatarBallState
{
    AssetId landAnimation;  // 0x80, 0xB40, its animation out of water
    AssetId waterAnimation; // 0x84, 0xB44, and in it
    int32_t isInWater;      // 0x88, 0xB48, set while it's in water
};
struct EntityAvatarTerroriumRotatorState
{
    class RotateAction* turnAction; // 0x00, 0xAC0, what turns it
    float turnSpeed;                // 0x04, 0xAC4, how fast
    struct MovingPart* turnedPart;  // 0x08, 0xAC8, its "polySurface1"
};
// The other avatars no level owns, one file each.
struct EntityAvatarWeightSwitchState
{
    int32_t requiredWeight; // 0x00, 0xAC0, the weight it takes
    uint8_t switchId;       // 0x04, 0xAC4, the switch it works
    uint8_t modelValueSlot; // 0x05, 0xAC5, the model value it sets, and what to
    uint8_t modelValue;     // 0x06, 0xAC6
    float unk08;            // 0xAC8
    float unk0C;            // 0xACC
    float sceneTime;        // 0x10, 0xAD0, its time in the scene
    float heavyTime;        // 0x14, 0xAD4, how long the weight has been enough
    int32_t unk18;          // 0xAD8, 2 from the start
    float unk1C;            // 0xADC, counts down to 0
    float currentWeight;    // 0x20, 0xAE0, the weight on it
    int32_t isHeavyEnough;  // 0x24, 0xAE4, set while that's enough
    int32_t isPressed;      // 0x28, 0xAE8, set while it's pressed
    Vec4 placedPosition;    // 0x30, 0xAF0, where it was put
    Vec4 placedRotation;    // 0x40, 0xB00, and its rotation
    float travelDown;       // 0x50, 0xB10, how far down it goes, with startHeight
    float startHeight;      // 0x54, 0xB14, how far above its place it starts
    float unk58;            // 0xB18
    float unk5C;            // 0xB1C
    float unk60;            // 0xB20
    float minDownTime;      // 0x64, 0xB24, how long it takes before it can come up
    float timeSinceChange;  // 0x68, 0xB28, the time since it last changed
    class WeightPlatformAction* springAction; // 0x6C, 0xB2C, its spring
    HavokReferencedObject* slideConstraint;   // 0x70, 0xB30, the constraint it slides by
    HavokReferencedObject* phantom;           // 0x74, 0xB34, the phantom over it
    float springStrength;     // 0x78, 0xB38, the spring's strength
    float springDamping;      // 0x7C, 0xB3C, and its damping
    float changeDelay;        // 0x80, 0xB40, the time before it can change
    int32_t lastContactCount; // 0x84, 0xB44, its contacts last step
    int32_t haveContactsChanged;            // 0xB48, set once their number changes
    AssetId placedAsset;      // 0x8C, 0xB4C, what it makes where it is
    struct Entity* placedEntity; // 0x90, 0xB50, that object
    AssetId badge;              // 0x94, 0xB54, the badge it has while there's some weight on it
    int32_t indicatorType;      // 0x98, 0xB58, its hud indicator's type
    int32_t staysDown;          // 0x9C, 0xB5C, set, it stays down
    int32_t isChallengeRunning; // 0xA0, 0xB60, set while its challenge runs
    int32_t hasBadge;           // 0xA4, 0xB64, set while it has the badge
    int32_t isHeldDown;         // 0xA8, 0xB68, set while it's held down
    Vec4 phantomBounds[2];      // 0xB0, 0xB70, the phantom's box
};
struct EntityAvatarVehicleGeneratorState
{
    struct Place
    {
        Vec4 position;   // 0x00, the position
        float angles[3]; // 0x10, and the angles
    };

    int32_t maxVehicles;         // 0x00, 0xAC0, the most vehicles at once, up to 32
    int32_t vehicleCount;        // 0x04, 0xAC4, how many there are
    struct Entity* vehicles[32]; // 0x08, 0xAC8
    float timeToNext;            // 0x88, 0xB48, the time to the next
    float spawnSpeed;            // 0x8C, 0xB4C, the speed they get
    uint8_t spawnsObject;        // 0x94, 0xB54, set when vehicleAsset is an object's asset instead of a blueprint
    AssetId vehicleAsset;        // 0x98, 0xB58, the vehicle
    AssetId driverAsset;         // 0x9C, 0xB5C, its driver
    AssetId driverStrategy;      // 0xA0, 0xB60, what the driver gets
    float spawnInterval;         // 0xA4, 0xB64, the time between two
    float unkA8[4];              // 0xB68
    int32_t isDisabled;          // 0xBC, 0xB7C, set, it makes none
    InlineArray places;          // 0xC0, 0xB80, the places it makes them at
};
struct EntityAvatarIncidentalButterflyState
{
    struct Butterfly // 64 bytes
    {
        Vec4 position;                 // 0x00, where it is
        Vec4 targetPosition;           // 0x10, and where it's going
        float angles[3];               // 0x20, its angles
        float size;                    // 0x2C, its size
        float stepDistance;            // 0x30, how far it goes in a step
        float targetInterval;          // 0x34, how often it picks another place to go to
        float timeSinceTarget;         // 0x38, the time since it did
        float targetIntervalVariation; // 0x3C, how much that varies by
    };

    int32_t butterflyCount; // 0x00, 0xAC0, how many there are
    float minTurnSpeed;     // 0x04, 0xAC4, the least they turn in a second
    float maxTurnSpeed;     // 0x08, 0xAC8, the most
    float turnShare;        // 0x0C, 0xACC, and the share of the gap they turn by
    Butterfly* butterflies; // 0x10, 0xAD0
    const struct LevelShape* levelShape; // 0x14, 0xAD4, the shape they stay in
};
struct EntityAvatarIncidentalSwarmState
{
    struct Member // 80 bytes
    {
        Vec4 position;       // 0x00, where it is
        Vec4 targetPosition; // 0x10, and where it's going
        Vec4 rotation;       // 0x20, its rotation
        Vec4 size;           // 0x30, its size per axis
        float stepDistance;  // 0x40, how far it goes in a step
    };

    int32_t memberCount;           // 0x00, 0xAC0, how many there are
    float swarmRadius;             // 0x04, 0xAC4, how far from the centre they go
    float minTurnSpeed;            // 0x08, 0xAC8, the least they turn in a second
    float maxTurnSpeed;            // 0x0C, 0xACC, the most
    float turnShare;               // 0x10, 0xAD0, and the share of the gap they turn by
    Member* members;               // 0x14, 0xAD4
    float centreInterval;          // 0x18, 0xAD8, how often the centre moves
    float centreTimeLeft;          // 0x1C, 0xADC, the time left until it does
    float centreIntervalVariation; // 0x20, 0xAE0, how much that varies by
    const struct LevelShape* levelShape; // 0x24, 0xAE4, the shape the centre stays in
    InlineArray centrePoints; // 0x28, 0xAE8, the level's points in it, as Vec4s
    Vec4 centre;              // 0x40, 0xB00, the centre
    float greatestDistance;   // 0x50, 0xB10, how far from their middle they have been
    int32_t staysAboveCentre; // 0x54, 0xB14, set, they stay above the centre; nothing sets it
    float unk58;              // 0xB18
    int32_t isHidden;         // 0x5C, 0xB1C, set while they aren't drawn, and so don't move
};
struct EntityAvatarJiggyFrameState
{
    struct Part // 16 bytes on the Xbox
    {
        struct Entity* entity;  // 0x00, the object once made
        AssetId modelAsset;     // 0x04, its model
        uint32_t gameFlag;      // 0x08, the game flag it stands for
        uint8_t hasGrownBounds; // 0x0C, set once its bounds grew
    };
    struct Place // 80 bytes on the Xbox
    {
        int32_t wonCount;    // 0x00, 1 or 2 with its first or second object won
        int32_t state;       // 0x04, its state, 1 to 5 for the first and 6 to 10 for the second
        Vec4 offset;         // 0x10, where it is on the frame
        float stateTimeLeft; // 0x20, the time left in its state
        Part parts[2];       // 0x24
    };

    Place places[6];          // 0x00, 0xAC0
    float unk1E0;             // 0xCA0
    Vec4 unk1F0;              // 0xCB0
    float squareSpread;       // 0x200, 0xCC0, how the squares spread as an object appears
    float squareTime;         // 0x204, 0xCC4, and how long each takes
    float unk208;             // 0xCC8
    float unk20C;             // 0xCCC
    uint32_t firstPlacedCue;  // 0x210, 0xCD0, the cue as the first object is in place
    uint32_t secondPlacedCue; // 0x214, 0xCD4, and the second
    uint32_t firstAppearCue;  // 0x218, 0xCD8, the cue as the first object appears
    uint32_t secondAppearCue; // 0x21C, 0xCDC, and the second
    AssetId animation;        // 0x220, 0xCE0, the animation they come with
    AssetId animationEvents;  // 0x224, 0xCE4, and its events
};
struct EntityAvatarPitStopState
{
    struct PitStopGarage* garage; // 0x00, 0xAC0, its garage
};
struct EntityAvatarPortalState
{
    struct Digit // 128 bytes on the Xbox
    {
        float angles[3];             // 0x10, its angles
        Vec4 position;               // 0x20, where it is
        Matrix44 transform;          // 0x30
        struct ModelInstance* model; // 0x70
        float modelRadius;           // 0x78, its model's radius
        int32_t digit;               // 0x7C, the digit
    };

    Vec4 frontAxis;              // 0x00, 0xAC0, its z axis
    Vec4 sideAxis;               // 0x10, 0xAD0, its x axis
    Vec4 upAxis;                 // 0x20, 0xAE0, its y axis
    float digitHeight;           // 0x30, 0xAF0, the digits' height
    int32_t state;               // 0x34, 0xAF4, 0 closed, 1 activated, 2 open
    uint8_t isHidden;            // 0x38, 0xAF8, set while it's hidden
    uint8_t hasPlayerEntered;    // 0x39, 0xAF9, set once the player went through
    int32_t indicatorType;       // 0x3C, 0xAFC, its indicator's type
    uint32_t levelInfoScene;     // 0x40, 0xB00, the scene telling of its level, or -1
    int32_t isOpeningAnimated;   // 0x44, 0xB04, set while its opening animation runs
    int32_t awaitsDialog;        // 0x48, 0xB08, set while the player waits for a dialog to go through
    uint32_t gameFlag;           // 0x4C, 0xB0C, the game flag it needs
    uint32_t requiredJiggies;    // 0x50, 0xB10, and how many jiggies
    float actPictureOffset;      // 0x54, 0xB14, its picture's U offset, by the act
    float worldPictureOffset;    // 0x58, 0xB18, and by the world
    int32_t levelWorld;          // 0x5C, 0xB1C, its level's world
    uint8_t levelAct;            // 0x60, 0xB20, and act
    uint8_t isFadedOut;          // 0x61, 0xB21, set while it's faded out
    struct Entity* localPlayer;  // 0x64, 0xB24, the local player
    AssetId level;               // 0x68, 0xB28, its level
    AssetId openingCutscene;     // 0x6C, 0xB2C, the cutscene it opens in
    AssetId fullContainerDialog; // 0x70, 0xB30, the dialog for a vehicle with a full container
    AssetId openedDialog;        // 0x74, 0xB34, the dialog after the cutscene
    struct Entity* visitor;      // 0x78, 0xB38, who is at it
    uint8_t isPromptShown;       // 0x7C, 0xB3C, set while its prompt is up
    uint8_t wasUsed;             // 0x7D, 0xB3D, set once used
    uint8_t isFrontOnly;         // 0x7E, 0xB3E, set if it's only entered from the front
    uint8_t hasAskedForCutscene; // 0x7F, 0xB3F, set once the cutscene was asked for
    HavokReferencedObject* phantom; // 0x80, 0xB40, the phantom over it
    float phantomSize[3];          // 0x84, 0xB44, its size
    Digit digits[2];               // 0x90, 0xB50, the tens and the ones it needs
    float digitTime;               // 0x190, 0xC50, the digits' time
    int32_t hasDigitModels;        // 0x194, 0xC54, set with both digits' models there
    int32_t hasPlayedOpeningCue;   // 0x1A0, 0xC60, set once its opening cue played
    uint32_t openingAndActCues[7]; // 0x1A4, 0xC64, its opening cue, then one for each act
};
struct EntityAvatarSpecospyState
{
    Camera camera;                      // 0x00, 0xAC0, "SpecOSpy"
    struct Entity* launchVehicle;       // 0xD0, 0xB90, the vehicle that launched it
    struct WorldPad* pilotPad;          // 0xD4, 0xB94, the pad flying it
    int32_t state;                      // 0xD8, 0xB98, 1 while it flies
    uint8_t isCameraInUse;              // 0xDC, 0xB9C, set while its camera is in use
    float size;                         // 0xE0, 0xBA0, 50 across
    float unkE4;                        // 0xBA4, its params, unread
    float unkE8;                        // 0xBA8
    float unkEC;                        // 0xBAC
    float unkF0;                        // 0xBB0
    float unkF4;                        // 0xBB4
    Vec4 halfSize;                      // 0x100, 0xBC0, half of size each way
    Vec4 unk110;                        // 0xBD0
    Vec4 unk120;                        // 0xBE0
    int32_t hasPendingLaunch;           // 0x130, 0xBF0, set by a launch until its action has the next two
    Vec4 startPosition;                 // 0x140, 0xC00, where it starts
    Vec4 startRotation;                 // 0x150, 0xC10, and how it's turned
    float lastYaw;                      // 0x160, 0xC20, its action's, as the next
    float lastPitch;                    // 0x164, 0xC24
    class SpecospyAction* flightAction; // 0x168, 0xC28, its action (game/specospy_action.h)
};
constexpr uint8_t kComboLockReels = 4;
// What the combination lock (game/combo_lock.h) is opened with, 16 bytes on the Xbox: a bolt head's comboLock.
struct ComboLockState
{
    uint8_t digits[kComboLockReels]; // 0x00, the reels' digits, 0 to 9
    int32_t isOpen;                  // 0x04, set while the scene is open
    int32_t wantsClose;              // 0x08, set to close it
    int32_t outcome;                 // 0x0C, cleared on open; 1 when let go of, 2 when solved
};
struct EntityAvatarBoltHeadState
{
    struct Object* turner;      // 0x00, 0xAC0, the state that turns it, or null
    int32_t state;              // 0x04, 0xAC4, 0 can be turned, 1 is held, 2 can't be turned, 3 waits
    int32_t motion;             // 0x08, 0xAC8, 0 at rest, 1 being wound up, 2 going back
    int32_t rotateAnimState;    // 0x0C, 0xACC, 5 once "rotate" plays
    int32_t heldAnimState;      // 0x10, 0xAD0, how far its other slot's animation is, 0 to 3
    int32_t isHeld;             // 0x14, 0xAD4, set while held
    float waitTime;             // 0x18, 0xAD8, how long it waits once turned
    float waitTimeLeft;         // 0x1C, 0xADC, how much of that is left
    int32_t canTurnAgain;       // 0x20, 0xAE0, set if it can be turned again after that
    int32_t kind;               // 0x24, 0xAE4, its kind: 0 turns, 1 is a combination lock
    float proximityRange;       // 0x2C, 0xAEC, how near to it objects are told of it
    int32_t boltHeadId;         // 0x30, 0xAF0, its id
    InlineArray turnedEntities; // 0x34, 0xAF4, what it turns, Entity pointers
    int32_t stepsSinceRelease;  // 0x48, 0xB08, the steps made since it was let go of
    int32_t releasesAfterTurn;  // 0x4C, 0xB0C, set, one turn lets go of it
    int32_t wasLockOnAccepted;  // 0x50, 0xB10, cleared when a lock-on was refused
    float turnsMade;            // 0x54, 0xB14, the turns made
    float wantedTurns;          // 0x58, 0xB18, and those asked for
    float shownTurnShare;       // 0x5C, 0xB1C, the part of a turn shown
    int32_t isReversed;         // 0x60, 0xB20, set while it's turned the other way
    int32_t combination;        // 0x64, 0xB24, the combination, as a number
    int32_t isSilent;           // 0x68, 0xB28, set to turn without a sound
    int32_t areEffectsOff;      // 0x6C, 0xB2C, set while its "wrenchit" effects are off
    ComboLockState comboLock;   // 0x70, 0xB30
    int32_t indicatorType;      // 0x80, 0xB40, its indicator, or 0
};
struct EntityAvatarSphereDockState
{
    int32_t state;               // 0x00, 0xAC0, its state: 0 waits, 1 draws the ball in, 2 moves, 3 is done
    int32_t ballType;            // 0x04, 0xAC4, the ball's object type
    uint32_t gameFlag;           // 0x08, 0xAC8, the game flag it sets
    float ballWaitLeft;          // 0x0C, 0xACC, how long it still waits for the ball
    AssetId cutscene;            // 0x10, 0xAD0, its cutscene
    AssetId doneScript;          // 0x14, 0xAD4, the level script it starts
    int32_t hasStartedScript;    // 0x18, 0xAD8, set once it did
    struct Effect* globeLocator; // 0x20, 0xAE0, its "GameGlobeLocator"
    Vec4 globePosition;          // 0x30, 0xAF0, its place
    Vec4 globeDirection;         // 0x40, 0xB00, and its direction
    int32_t isGlobePlaceKnown;   // 0x50, 0xB10, set with both known
    int32_t refindsGlobePlace;   // 0x54, 0xB14, set to find them again
    class HavokActionMagnetic* magnetAction; // 0x60, 0xB20, what draws the ball in
    uint32_t stepRequests;      // 0x64, 0xB24, what its next step has to do
    InlineArray unk68;          // 0xB28, never filled
    EntityPhantom reachPhantom; // 0x80, 0xB40, where it looks for the ball
    HavokAsset* doneShape;      // 0x150, 0xC10, its shape once done
    HavokAsset* carrierShape;   // 0x160, 0xC20, its second body's shape
    void* carrierBody;          // 0x164, 0xC24, that body, which carries what's on the dock
    float carrierSizeX;         // 0x168, 0xC28, its size along x
    float carrierMoveTimeLeft;  // 0x16C, 0xC2C, how long it still moves
    float carrierStayTimeLeft;  // 0x170, 0xC30, and stays in the world
    Vec4 carrierStart;          // 0x180, 0xC40, where it starts
    Vec4 carrierPosition;                // 0xC50, where it is
    Vec4 carrierTarget;         // 0x1A0, 0xC60, and goes
    int32_t isCarrierMoving;    // 0x1B0, 0xC70, set while it does
    struct Cutscene* playingCutscene; // 0x1C0, 0xC80, its cutscene while that plays
    AssetId ballParams;       // 0x1D0, 0xC90, the ball's params
    struct Entity* ball;           // 0x1D4, 0xC94, the ball
    ModelInstance* shownBallModel; // 0x1D8, 0xC98, the model it shows in its place
    float shownBallRadius;       // 0x1DC, 0xC9C, its radius
    Matrix44 shownBallTransform; // 0x1E0, 0xCA0, and transform
    struct TextureAsset* modelTexture; // 0x220, 0xCE0, its model's texture
};
struct EntityAvatarAchievementUnlockerState
{
    float lookDelay;                // 0x00, 0xAC0, the time to its next look
    HavokReferencedObject* phantom; // 0x04, 0xAC4, the phantom it looks in
    int32_t objectType;             // 0x08, 0xAC8, the object type it looks for
    uint16_t achievement;           // 0x0C, 0xACC, the achievement that gives
    float reach;                    // 0x10, 0xAD0, half the phantom's size
};
struct EntityAvatarBlimpState
{
    Vec4 ropeAttachPoint;          // 0x00, 0xAC0, where its rope is held
    AssetId ropeParams;            // 0x10, 0xAD0, the rope's params
    struct Entity* rope;           // 0x14, 0xAD4, the rope
    float ropeLength;              // 0x1C, 0xADC, its length
    int32_t hasRope;               // 0x20, 0xAE0, set once it's made
    class BlimpAction* liftAction; // 0x24, 0xAE4, what holds it up
};
struct EntityAvatarBlockerState
{
    class EntityAvatarBlockerListener* bodyListener; // 0x00, 0xAC0, on its body
    int32_t passingType;                             // 0x04, 0xAC4, the object type that passes through it
};
struct EntityAvatarComponentCrateState
{
    uint32_t unk00;                 // 0xAC0, its params' 0x1C0
    AssetId hologramTexture;        // 0x04, 0xAC4, its hologram's texture, 0 for none
    uint32_t unlockFlag;            // 0x08, 0xAC8, the flag it unlocks
    class HologramEffect* hologram; // 0x0C, 0xACC, its hologram, which the world owns
    struct VehicleBlock* containerBlock; // 0x10, 0xAD0, the container it's in
    int32_t hasLookedForPlace; // 0x14, 0xAD4, set once placePosition has been looked for
    int32_t hasPlace;          // 0x18, 0xAD8, set if it was found
    Vec4 placePosition;        // 0x20, 0xAE0, where who carries it is to take it
};
struct EntityAvatarSpinbadState
{
    Vec4 targetPosition;   // 0x00, 0xAC0, the place of the nearest object of type 36
    float targetDistance;  // 0x10, 0xAD0, how far that is
    struct Entity* target; // 0x14, 0xAD4, the object
    HavokAsset* bodyAsset; // 0x18, 0xAD8, its body's shape
};
struct EntityAvatarBreakableMonitorState
{
    HavokReferencedObject* regionPhantom;      // 0x04, 0xAC4, the phantom around its region
    uint32_t bodyAsset;                        // 0x08, 0xAC8, the asset the body it watches came from
    int32_t requiredPartCount;                 // 0x0C, 0xACC, how many of that one's parts have to leave the region
    void* watchedBody;                         // 0x10, 0xAD0, that body, once found
    uint32_t regionId;                         // 0x14, 0xAD4, the region's id
    struct LevelShape* region;                 // 0x18, 0xAD8, the region
    class RegionWalls* regionWalls;            // 0x1C, 0xADC, what draws it
    struct EntityPresenceTracker* partTracker; // 0x20, 0xAE0, the parts there now
    InlineArray leftBodies;                    // 0x24, 0xAE4, the bodies of those that have left it
};
// The props no level owns (game/props_misc.h, game/props_cpu.h).
struct EntityAvatarPropsCollectableState : EntityAvatarPropsState
{
    int32_t isCollected;   // 0x100, 0xBC0, set once taken
    float collectDistance; // 0x104, 0xBC4, how near its taker comes
    int32_t collectorType; // 0x108, 0xBC8, and the taker's type
};
struct EntityAvatarPropsJiggyState : EntityAvatarPropsState
{
    int32_t timesOut;                // 0x100, 0xBC0, set, it goes on its own; clear, it has an indicator
    float timeLeft;                  // 0x104, 0xBC4, how long until it does
    struct Entity* containerVehicle; // 0x108, 0xBC8, the vehicle whose container it's in
    int32_t isIndicatorShown;        // 0x10C, 0xBCC, set while the indicator is up
};
struct EntityAvatarPropsRespawnerState : EntityAvatarPropsState
{
    Vec4 spawnPosition;   // 0x100, 0xBC0, where the next one goes
    float spawnAngles[3]; // 0x110, 0xBD0, and its angles
};
struct EntityAvatarPropsTargetState : EntityAvatarPropsState
{
    class HoverAction* hoverAction; // 0x100, 0xBC0, what holds it up and turns it
    float showDistance; // 0x104, 0xBC4, how near the player has to be for it to show, 0 to always
    float unk108;       // 0xBC8, from 0x2C0
    int32_t isShown;    // 0x10C, 0xBCC, set while it shows
    Vec4 spin;          // 0x110, 0xBD0, how it turns
    uint32_t startsHidden; // 0x120, 0xBE0, set, it starts hidden
    CalloutEffects effects; // 0x124, 0xBE4
};
struct EntityAvatarPropsTerroriumGermState : EntityAvatarPropsState
{
    int32_t floats;            // 0x100, 0xBC0, set to get hoverAction
    float horizontalSpeedKept; // 0x104, 0xBC4, these four are hoverAction's
    float verticalSpeedKept;   // 0x108, 0xBC8
    float bobRate;             // 0x10C, 0xBCC
    float bobSize;             // 0x110, 0xBD0
    float hitStrength;         // 0x114, 0xBD4, how hard a hit throws it, by its mass
    int32_t hasDivided;        // 0x118, 0xBD8, set once it has divided
    class HoverAction* hoverAction;              // 0x11C, 0xBDC, what holds it up
    class HavokActionAngularDashpot* turnAction; // 0x120, 0xBE0, what turns it the way it goes
};
struct EntityAvatarPropsHoverState : EntityAvatarPropsState
{
    class HavokActionFloaty* rockAction; // 0x100, 0xBC0, what rocks it
    Vec4 hoverPosition;         // 0x110, 0xBD0, its place
    Vec4 hoverRotation;         // 0x120, 0xBE0, and rotation
    int32_t isHovering;         // 0x130, 0xBF0, set while it hovers
    int32_t isKeptFromHovering; // 0x134, 0xBF4, set by the challenge's kind, which keeps it from hovering
    CalloutEffects fallEffects; // 0x138, 0xBF8
    uint32_t noHoverChallengeKinds; // 0x1A0, 0xC60, a bit for each kind that does; nothing sets it
    float fallImpulse;              // 0x1A4, 0xC64, the impulse that knocks it down, 0 for none
    float rockForce;                // 0x1A8, 0xC68, rockAction's force
    float rockOffset;               // 0x1AC, 0xC6C, and offset
    float putBackDelay;             // 0x1B0, 0xC70, how long until it's put back in its place
    int32_t hovers;                 // 0x1B4, 0xC74, set, it hovers; clear, it's only put back
};
struct EntityAvatarPropsCPUChipState : EntityAvatarPropsState
{
    float glitchImpulse;       // 0x100, 0xBC0, the impulse that sets it off
    int32_t garblesSound;      // 0x104, 0xBC4, set to garble the sound
    int32_t playsFirstEffect;  // 0x108, 0xBC8, set for firstEffectCue and effect 0
    int32_t playsSecondEffect; // 0x10C, 0xBCC, set for secondEffectCue and effect 1
    float glitchTime;          // 0x110, 0xBD0, how long that lasts
    float glitchTimeLeft;      // 0x114, 0xBD4, what's left of it
    uint32_t secondEffectCue; // 0x118, 0xBD8, cues
    uint32_t firstEffectCue;  // 0x11C, 0xBDC
    AudioEmitterHandle cueEmitter; // 0x120, 0xBE0
    struct MovingPart* legs[8];    // 0x12C, 0xBEC, its legs, parts of the world's avatar
    int32_t wasHitByActor; // 0x14C, 0xC0C, set by an actor's hit
    float nextEffectDelay; // 0x150, 0xC10, how long until the next effect
};
struct EntityAvatarPropsCPUFanUnitState // its class derives from avatar, so it has no EntityAvatarPropsState
{
    int32_t state; // 0x00, 0xAC0, 0 blows, 1 has to be cooled, 2 is off
    struct LevelPusher* firstWind;  // 0x04, 0xAC4, its two winds
    struct LevelPusher* secondWind; // 0x08, 0xAC8
    Vec4 turnedBlowDirection;  // 0x10, 0xAD0, blowDirection turned as the entity is
    Vec4 blowDirection;        // 0x20, 0xAE0
    uint32_t hotChallengeBits; // 0x30, 0xAF0, the challenges it's hot in
    uint32_t offChallengeBits; // 0x34, 0xAF4, and off in
    float windRadius;          // 0x38, 0xAF8, the winds' radius, length
    float windLength;          // 0x3C, 0xAFC
    float windStrength;        // 0x40, 0xB00, and strength
    float bladeRunTime;        // 0x44, 0xB04, how long the blades have run up
    float bladeRunUpTime;      // 0x48, 0xB08, and how long that takes
    HeatState heat;         // 0x4C, 0xB0C, how hot it is
    CalloutEffects effects; // 0xAC, 0xB6C
    uint8_t unk114[0xD0];
    float heatTime;           // 0x1E4, 0xCA4, the seconds flames take to heat it
    float coolTime;           // 0x1E8, 0xCA8, and water to cool it
    uint32_t glowColour;      // 0x1EC, 0xCAC, the colour it glows in
    AssetId bladeAnimation;   // 0x1F0, 0xCB0, the blades' animation
    int32_t areBladesPlaying; // 0x1F4, 0xCB4, set while that plays
    int32_t indicatorType;    // 0x1F8, 0xCB8, the type of the indicator its params name
};

// A vehicle's 0xC10 to 0xC70, over an entity's statLevel to noChangeDialogId: its blocks' mass elements and their sum.
struct VehicleMassParts
{
    HavokMassElement* elements; // 0x00, its mass elements, an hkArray
    int32_t elementCount;       // 0x04, how many; Vehicle_BuildPhysicsBody empties it first
    int32_t capacityAndFlags;   // 0x08, the capacity and flags
    uint8_t unk0C[4];
    HavokMassProperties massProperties; // 0x10, what VehicleMassParts_CombineProperties adds them up to
};

// What a vehicle's controllers point to (base vtable 0x821609D8): [0] its engine, [1] its flight, [2] its boat.
class VehicleController
{
public:
    virtual ~VehicleController() = default;
    virtual void Start() {}      // Vehicle_StartControllers runs it
    virtual void SetEnabled(bool) {}  // Vehicle_SetControllersOff runs it
    virtual void Stop() {}      // Vehicle_ReleasePhysicsParts runs it
    virtual void OnLeaveWorld() {}      // Vehicle_LeaveWorld runs it
    virtual void Step(float) {} // Vehicle_Step runs it
    virtual void UpdateControls(float) {} // likewise, while activity is non-zero
    virtual void StepAfterPhysicsWhileActive(float) {} // Vehicle_StepControllersAfterPhysics runs it while activity is non-zero
    virtual void StepAfterPhysics(float) {}
    // The four outs are Vec4s; this base clears the last three.
    virtual float GetBlockForce(int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e, int32_t f,
                      int32_t g, float h, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4); // 0x825DC558
    virtual void ClearBlockForce(int32_t) {}
    virtual float GetSpeedForTurn(uint32_t) { return 0.0f; } // 0x8267AB60

    struct Entity* vehicle = nullptr; // 0x04, the vehicle
    float activity = 0.0f;            // 0x08
};

// 176 bytes on the Xbox: a vehicle's block entry; block is the block object. From 0x10 it's how the block was last
// drawn, set by Vehicle_FillBlockDraw.
struct VehicleBlockEntry
{
    uint32_t flags;      // 0x00
    VehicleBlock* block; // 0x04
    uint8_t unk08[8];
    ModelInstance* model;                 // 0x10, its model
    const struct RenderGraph* graph; // 0x14, the model's graph, which blocks drawn together share
    uint8_t unk18[8];
    Matrix44 transform; // 0x20, its place in the world
    Vec4 sphereCentre;  // 0x60, its sphere's centre
    float sphereRadius; // 0x70, and radius
    uint8_t unk74[0xC];
    float tint[4];         // 0x80, its tint, the last its opacity
    float colour[4];       // 0x90, the block's unpackedColour
    uint32_t packedTint;   // 0xA0, tint packed
    uint32_t packedColour; // 0xA4, the block's colour
    uint32_t drawFlags[2]; // 0xA8, per viewport: its draw list entry's flags
};

// A vehicle's editorSlots entries, one per local player, 24 bytes on the Xbox.
struct VehicleEditorSlot
{
    struct VehicleEditor* editor; // 0x00, the editor holding it
    int32_t isPicked; // 0x04, set while it's the editor's pickedVehicle
    int32_t nearStep; // 0x08, the world step the editor last found it near on
    uint8_t unk0C[4];
    int32_t cannotPlace;  // 0x10, held, set while it can't go where the cursor is
    int32_t wouldNotJoin; // 0x14, held, set while it would go there without a joint
};

// 20 bytes on the Xbox: a vehicle's missingBlocks entries, the blocks BlueprintSpawner_Spawn leaves as models.
struct VehicleMissingBlock
{
    AssetId asset;        // 0x00, the block's asset
    ModelInstance* model; // 0x04, its model
    uint32_t cell;        // 0x08, a packed grid position
    int32_t turn;         // 0x0C, its kBlockTurns entry
    int32_t isFilled;     // 0x10, set when a block is added there
};

// A vehicle's blockGrid; VehicleBlockGrid_UpdateBounds sets the sizes from its blocks.
struct VehicleBlockGrid
{
    Vec4 centre;      // 0x00, the blocks' centre, weighted by their mass
    Vec4 weightedSum; // 0x10, the weighted sum it comes from
    VehicleBlock** cells; // 0x20, the block in each cell, y by x by z; 32 bits a cell on the Xbox
    uint32_t size;     // 0x24, the packed size cells was made for
    int32_t layerSize; // 0x28, its x size times its z size

    int32_t sizeX;           // 0x2C, the cells along x
    int32_t sizeY;           // 0x30, along y
    int32_t sizeZ;           // 0x34, along z
    int32_t cellCount;       // 0x38, all of them
    int32_t filledCellCount; // 0x3C, the cells the blocks fill
    uint32_t blockCount; // 0x40, the blocks
    int32_t sizesAreStale; // 0x44, set while the sizes are stale
    struct Entity* vehicle; // 0x48, the vehicle
    float mass;            // 0x4C, the blocks' mass added up
    int32_t centreIsStale; // 0x50, set while centre is stale
};

// An entity's bodyParts entries, 16 bytes on the Xbox.
struct EntityBodyPart
{
    void* asset;                                      // 0x00, an asset it holds
    struct HavokRigidBody* body;                       // 0x04, a body
    const struct ModelInstanceAttachment* attachment; // 0x08, the attachment it belongs to
    uint8_t unk0C[4];
};

// What an entity's movingParts entries' body points to: a rigid body, read only through the HavokEntity functions.
struct HavokRigidBody;

// The probe an MovingPart deletes when it leaves the world, and the action running it: an entity's 0x600 to 0x614.
struct MovingPartProbe
{
    RigidBodyProbe* probe; // 0x00
    uint8_t unk04[0xC];
    HavokReferencedObject* probeAction; // 0x10, a HavokActionRigidBodyPhysics in the entity's world
};

// How an entity's actuator holds it, 0x70 bytes from its 0x310; Actuator_Disable ends it.
struct ActuatorHold
{
    Vec4 targetRotation;       // 0x00, the rotation it is turned to
    Vec4 secondTargetRotation; // 0x10, what targetRotation becomes once it gets there, with hasSecondTurn set
    Vec4 turnAxis;             // 0x20, an axis in its own space
    Vec4 startPosition;        // 0x30, where its body was as it started
    float timeLeft;              // 0x40, the time left
    float targetAngle;           // 0x44, an angle
    float previousLinearDamping; // 0x48, what the body's +0x184 goes back to
    float turnTime;              // 0x4C, the whole time
    float turnStrength;          // 0x50
    float stillTime;             // 0x54, how long lastAngleOff has stayed as it is
    float lastAngleOff;          // 0x58, how far off targetAngle it was last
    int32_t isHeld;        // 0x5C, set while it's held
    int32_t hasSecondTurn; // 0x60
    uint8_t unk64[0xC];
};
static_assert(sizeof(ActuatorHold) == 0x70);

// What an MovingPart's navigation points to: the navigation its body is in and the body's box there.
struct MovingPartNavigation
{
    struct Navigation* navigation; // 0x00
    Vec4 halfSize;                 // 0x10, half the box's sizes
    Vec4 boxCentre;                // 0x20, the box's centre in the body's space
    int32_t keepsAgentStill;       // 0x30, set, the body doesn't move its agent
};

// 0x3F0 bytes on the Xbox: an entity's movingParts entries, the keys of pool 7's and pool 16's handles.
struct MovingPart
{
    Matrix44 offsetMatrix; // 0x00, goes on after the body's transform
    Matrix44 boneFrame;    // 0x40, the bone's frame: scaled by scale, then the body's transform, then offsetMatrix
    Vec4 scale;           // 0x80
    Vec4 velocity;        // 0x90, body's velocity
    Vec4 angularVelocity; // 0xA0, and its angular one
    Vec4 boxMin;          // 0xB0, its shape's box, the low corner
    Vec4 boxMax;          // 0xC0, and the high one
    float mass;           // 0xD0, its mass
    HavokRigidBody* body;      // 0xD4
    HavokRigidBody* spareBody; // 0xD8, another body, used while body is in no world
    struct Entity* entity; // 0xDC, the entity
    void** boneSets;       // 0xE0, per world, its bone set
    struct ModelInstanceAttachment* attachment; // 0xE4, an attachment of entity's model
    AssetId attachmentNameId;                   // 0xE8, World_ApplyVelocityMotorToNamedConstraints matches names' ids on it
    int32_t hasBone;    // 0xEC, set while bone is a bone
    int32_t worldState; // 0xF0, set once body joins a world, cleared when it leaves
    uint32_t bone;      // 0xF4, the bone
    MovingPartNavigation* navigation; // 0xF8, how a body with property 0x2001 is in the navigation, or null
    uint8_t unkFC[4];
    HavokReferencedObject* actuator; // 0x100, an Actuator in the world
    uint8_t unk104[0xC];
    ActuatorHold actuatorHold; // 0x110, how that holds it
    MovingPartProbe probe;    // 0x180, then as an entity's 0x614 to 0x744
    float totalVolume;         // 0x194, its size
    float submergedVolume;     // 0x198, how much of it is under water
    float probeShareVolume;              // 0x19C
    float probeVolumeShare;              // 0x1A0
    int32_t isInWater;         // 0x1A4, set while it's in water
    int32_t isPartlySubmerged; // 0x1A8
    float unk1AC;              // 0x1AC
    InlineArray probePoints; // 0x1B0, Entity_630s
    uint8_t unk1C4[0x10C];
    CollisionInfo collisionInfo; // 0x2D0, body's collision sounds and effects
    uint8_t unk3DC[4];
    int32_t sinks;          // 0x3E0, how its probe is made, as an entity's sinks
    uint32_t probeDragLevel; // 0x3E4, likewise
    int32_t keepsBoxOnce;    // 0x3E8, set to leave the attachment's box alone once
    uint32_t isReplayed;     // 0x3EC, set by replay event 2 for an entry recorded with its flag
};

// What an entity's ragdoll points to: its Havok bodies, its ragdoll's entryCount entries with a body each in bodies.
// Offsets in comments are the Xbox's; an entry is 0x130 bytes there and a body 0x90.
struct RagdollBone
{
    uint8_t unk00[0x40];
    Matrix44 boneToJointTarget; // 0x40, turns the bone's rotation into its joint's target
    Matrix44 bodyInBone;        // 0x80, its body's frame against the bone's
    Matrix44 boneInBody;        // 0xC0, the bone's frame against its body's
    uint32_t bone;              // 0x100, the bone
    uint32_t parentBone;        // 0x104, that bone's parent, 0xFFFF for none
    uint32_t partObject;        // 0x108, the graph's _PART_ object named after the bone, 0xFFFFFFFF for none
    RagdollBone* parentEntry; // 0x10C, the entry its parent bone goes with, null for the root's
    uint32_t entryNumber; // 0x110, recorded with event 92
    uint32_t chainLink;   // 0x114, its link in the EntityRagdoll's chain
    uint32_t bodyIndex;   // 0x118, its body's index
    void* assetBody;       // 0x11C, its body in the asset's physics system
    const void* bodyShape; // 0x120, that body's shape
};
struct RagdollBody // the keys of pool 23's handles
{
    void* rigidBody;                   // 0x00, its hkpRigidBody
    RagdollBody* parent;       // 0x04, its parent's, null for the root's
    const RagdollBone* source; // 0x08, its entry
    uint8_t unk0C[4];
    Matrix44 jointFrame; // 0x10, its joint's frame against its own
    Matrix44 pose;       // 0x50, the pose RagdollBody_GetPlacement reads
};
// What an entity's ragdollHolder points to, and its ragdoll's ragdoll: the ragdoll in its asset, 872 bytes on the Xbox.
struct RagdollDefinition
{
    RagdollBone* entries; // 0x00, a heap block it owns
    uint32_t entryCount;                  // 0x04, how many
    const RagdollBone* rootEntry; // 0x08, the root's
    uint32_t bonesWithBody[8]; // 0x0C, a bit per bone that has a body
    uint32_t parentBones[8];   // 0x2C, a bit per bone that is another's parent
    uint8_t entryOfBone[256];  // 0x4C, per bone, the entry it goes with, 64 for none
    uint16_t fadedBones[256];  // 0x14C, the bones the body node's fade blends, 0xFFFF-ended
    RagdollDefinition* unk34C;        // 0x34C, itself
    uint32_t* replayNumbers;   // 0x350, maps an entry's entryNumber to what replay event 92 keeps, when set
    uint8_t hasPartObjects;    // 0x354, set when any entry has its partObject
    HavokAsset* asset;         // 0x358, the asset, held
    const void* ragdollChunk;  // 0x35C, its chunk 5
    HavokReferencedObject* physicsSystem; // 0x360, that chunk's hkpPhysicsSystem
    void* chainMapper;                    // 0x364, and its hkpPoweredChainMapper
};
// A bone the body node keeps posed as it is, 64 bytes on the Xbox.
struct RagdollKeptBone
{
    PoseBone pose; // 0x00
    uint32_t bone; // 0x30, the bone
    uint8_t unk34[0xC];
};
struct EntityRagdoll
{
    RagdollDefinition* ragdoll;         // 0x00
    RagdollBody* bodies; // 0x04, a heap block it owns, which goes on into keptBones's
    const RagdollKeptBone* keptBones; // 0x08
    void* poweredChain; // 0x0C, the Havok powered chain the entries' chainLink index
    HavokArray innerChains; // 0x10, that chain's own chains, pointers
    uint16_t keptBoneCount; // 0x1C, how many keptBones holds
    uint8_t unk1E[2];
    uint32_t filterNumber; // 0x20, its number from s_nextRagdollNumber, part of its bodies' filter info
    uint8_t unk24[0xC];
    Matrix44 parentInRootBone;    // 0x30, the root bone's frame against its body's, when the root bone has a parent
    Matrix44 firstBoneInRootBone; // 0x70, bone 0's, then
    uint8_t keyframesRoot[4]; // 0xB0, the first is set when its root body is keyframed
    float linearDamping;  // 0xB4, set on every body's +0x184 as it's posed; 4 from the body node
    float angularDamping; // 0xB8, and +0x188; 24 from the body node
};

// 64 bytes on the Xbox: one of a vehicle's spotlights, from a light of a block's model.
struct VehicleSpotlight
{
    VehicleBlock* block; // 0x00, the block
    float innerRadius;   // 0x04, the light's innerRadius
    float radius;        // 0x08, its radius
    float coneAngle;     // 0x0C, its cone's angle
    Vec4 colour;         // 0x10, the block's colour, brightened
    Vec4 position;       // 0x20, where it is
    Vec4 direction;      // 0x30, its direction
};

// What a buggy keeps in place of a vehicle's block grid.
struct BuggyDriveState
{
    uint8_t unk00[0xC];
    int32_t isReversing; // 0x0C, cleared as its driver's ReverseBuggy goal ends
};

// What a vehicle's specospyAction holds past its Havok part; SpecospyAction (game/specospy_action.h) is the action.
struct SpecospyActionBase : HavokUnaryAction
{
    using HavokUnaryAction::HavokUnaryAction;

    uint8_t specospyParams[0xB0]; // 0x1C, a copy of its 176-byte parameters
    struct GameWorld* gameWorld; // 0xCC, its world
    float throttle;  // 0xD0, how hard it goes forward, -1 to 1
    float strafe;    // 0xD4, and sideways; cleared as its driver's HoverAtDestination goal ends
    float lift;      // 0xD8, up
    float yaw;       // 0xDC, and turns
    float pitch;     // 0xE0, its driver's strategy sets these four from -1 to 1
    float roll;      // 0xE4
    float worldYaw;  // 0xE8
    float worldLift; // 0xEC
    int32_t holdsWeight;       // 0xF0, 1 at first; set while it holds its own weight up, as it does out of the water
    float lastYaw;             // 0xF4, yaw to worldYaw as of its last step
    float lastPitch;           // 0xF8
    float lastRoll;            // 0xFC
    float lastWorldYaw;        // 0x100
    float stillness;           // 0x104, rises to 1 while it's still and falls while it moves
    float bobPhase;            // 0x108, the bob's place, in bobs
    float pitchSpeed;          // 0x10C, its pitch, yaw and roll speeds while it turns by velocity
    float yawSpeed;            // 0x110
    float bankSpeed;           // 0x114
    Vec4 addedAngularVelocity; // 0x120, the angular velocity those three gave it last step
    Vec4 buoyancyPoint;        // 0x130, where the water pushes it, the middle of the part under water
    int32_t waterState; // 0x140, 0 out of the water, 1 partly in it and 2 under it
    float submergedVolume; // 0x144, the volume under water
    float totalVolume;     // 0x148, its whole volume
    float waterHeight;     // 0x14C, the water's height
    Vec4 waterPlane;       // 0x150, the water's plane
    Vec4 waterCurrent;     // 0x160, the water's push
    float density;         // 0x170, the density of what it's in
    int32_t isFlying;          // 0x174, set while the Spec-O-Spy flies
    int32_t teleports;         // 0x178, set to move it to teleportPosition and teleportRotation and stop it
    Vec4 teleportPosition;     // 0x180, a position
    Vec4 teleportRotation;     // 0x190, a rotation
    int32_t hasInput;          // 0x1A0, set by its driver's mind
    int32_t stepsWithoutInput; // 0x1A4, cleared by it
    int32_t startsFlying;      // 0x1A8, set as isFlying becomes 1
    Matrix44 firstInertia; // 0x1B0, its body's first inertia, r[0] to r[2]
};
// An obstacle ahead of a driving actor, 80 bytes: a cylinder.
struct DriveObstacle
{
    Vec4 position; // 0x00, where its body is
    Vec4 rotation; // 0x10, how it's turned
    float velocity[3]; // 0x20, and how fast it goes
    uint8_t unk2C[4];
    Vec4 base;        // 0x30, its base
    float height;     // 0x40, its height
    float radius;     // 0x44, its radius
    float mass;       // 0x48, its mass, 0 for none
    int32_t isMerged; // 0x4C, set once it's merged with another
};
static_assert(sizeof(DriveObstacle) == 0x50);

// A record of an entity's waterContacts, 32 bytes: an entry of its probe that is in water.
struct WaterContact
{
    uint16_t blockId;  // 0x00, the entry's id
    uint16_t flags;    // 0x02, its waterFlags
    float radius;      // 0x04, its first point's radius
    float waterHeight; // 0x08, the water's height there
    float depth;       // 0x0C, how far under that the point is
    Vec4 position;     // 0x10, the point
};
static_assert(sizeof(WaterContact) == 0x20);

// An entity, as Audio_GetEntitySoundFrame and the script conditions read it; the full layout isn't known.
struct Entity
{
    const struct ObjectClass* objectClass; // 0x00, its class, which WorldEntityObject calls through as a vtable
    int32_t type; // 0x04, its object type
    int32_t tag;  // 0x08, the type WorldEntityQuery_KeepNearest matches
    uint8_t unk0C[0x4];
    uint32_t typeBits; // 0x10, flags; a replay's spawn clears 0x8000
    int32_t isHiddenAtStart;    // 0x14, avatar_HandleMessage's type 249 shows it and clears this
    int32_t isHiddenByCutscene; // 0x18, set while message 123 has it hidden for a cutscene, until message 124 shows it
    int32_t isNetworked;        // 0x1C, set with netObject: Object_DestroyAndFree only unlinks it then
    MultiplayerObject* netObject; // 0x20, its net object; World_GetLocalPlayerActor takes it when it's local
    int32_t isLocal;              // 0x24, what World_GetLocalPlayerActor checks in place of netObject when there's none
    uint8_t unk28[0x8];
    WorldLink insertLink;  // 0x30, on the world's 0x8D4 list until World_InsertArrivingObjects inserts it
    WorldLink removalLink; // 0x38, on the world's 0x8DC list; WorldLevel_OnStoppedStep skips it while it's there
    EntityNode node;  // 0x40
    GameWorld* world; // 0x4C, its world; frameIndex there picks the model instance's buffer, queries its queries
    Vec4 position;       // 0x50, its position
    Vec4 wantedPosition; // 0x60
    Vec4 translation;    // 0x70, the translation Entity_UpdateTransform builds transform from
    Vec4 rotationOrigin; // 0x80, its rotation origin
    union
    {
        struct
        {
            uint8_t unk90[4];
            class WorldActorObject* messageTarget; // 0x94, what answers messages for it, such as who controls it
            uint8_t unk98[4];
            uint32_t damageFlags; // 0x9C, flags; with bit 0 set its damage names no killer
        };
        Vec4 swimOriginOffset; // 0x90, an actor's: an offset its swimming states' params give, 0 otherwise
    };
    float scaleX; // 0xA0, with scaleY and scaleZ the scale before modelScale
    float scaleY; // 0xA4
    float scaleZ; // 0xA8, a scale Entity_GetSoundPointForward divides the forward axis by
    float scaleW; // 0xAC
    Vec4 wantedRotation; // 0xB0, Entity_SetPositionAndRotation sets it with rotation
    Vec4 rotation;       // 0xC0, its rotation quaternion
    Vec4 velocity;       // 0xD0, the velocity ReplayObject_PlaceVehicle gives replayed bodies
    Vec4 angularVelocity; // 0xE0, the turn rate ReplayObject_PlaceVehicle gives replayed bodies
    union
    {
        Matrix44 transform; // 0xF0, its transform
        struct
        {
            uint8_t unkF0Pad[0x3C];
            int32_t unk12C; // 0x12C, in place of transform's last word when removalLink is 24; recorded with event 114
        };
    };
    Matrix44 inverseTransform; // 0x130, the inverse of transform
    int32_t hasTransform;      // 0x170, set once transform is built without a parent; cleared to rebuild it
    uint8_t unk174[0xC];
    struct EntityAnimSet* animSet; // 0x180, its named animations
    int32_t holdsAnimSet; // 0x184, set while animSet is an asset it holds
    class AnimPlayer* animPlayer; // 0x188, its anim player; Cutscene_StartActorAnim steps it by 0
    struct EntityAnimSlots* animSlots; // 0x18C, its animation slots
    uint8_t keepsAnimTime;     // 0x190, the next named play keeps the slot's time; Entity_PlayAnimEntry clears all four
    uint8_t usesFirstMixFlag;  // 0x191, the next one sets mix flag 1
    uint8_t usesSecondMixFlag; // 0x192, and flag 2
    uint8_t hasAnimWeight;     // 0x193, the next one takes animWeight as its playFade
    float animWeight;          // 0x194
    int32_t usesRootMotion;            // 0x198, while set its animation's root motion moves it
    const struct EntityAnimEntry* lastAnimVariant; // 0x19C, the last variant Entity_PickAnim picked
    struct EntityAttachment* attachment; // 0x1A0, freed by Entity_GetParentKind once it holds no parent
    struct AvatarCallout* callouts; // 0x1A4, the first block of its callouts
    AssetId calloutsId;   // 0x1A8, the asset callouts is
    int32_t padIndex;     // 0x1AC, its player's pad index; Entity_SetPlayer sets it
    int32_t isHeld;       // 0x1B0, keeps a vehicle's breakable constraint out of the world while set
    uint8_t noCarryCount; // 0x1B4, a count; clear while flag 54 is set, its capsule falls by force instead
    uint8_t isActorBody;  // 0x1B5, set for an actor whose own rigidBody is its body
    uint8_t hasGrabJoints;    // 0x1B6, who picks it up asks it for the joint to hold it by; ropes set it
    uint8_t turnsWhenCarried; // 0x1B7, it's turned a quarter to lie in what carries it
    uint8_t unk1B8[8];
    uint32_t hiddenCount; // 0x1C0, a count cutscene events raise and lower for LevelScript_RecordVisibility
    int32_t isShownInSlot[2]; // 0x1C4, per player slot; Entity_PassesQueryFlags's flag 0x8000 needs the first
    const struct Camera* onlyCamera; // 0x1CC, drawn with flag 0x100000 in the viewport this camera is in
    int32_t isFadedFirst;  // 0x1D0, Entity_SetFaded's value, recorded with event 118
    int32_t isFadedSecond; // 0x1D4, likewise
    float firstOpacity;    // 0x1D8, replay event 118 sets 0.5 while isFadedFirst is set, else 1
    float secondOpacity;   // 0x1DC, while isFadedFirst or isFadedSecond the smaller of the two is its opacity
    int32_t isVisible;     // 0x1E0, Entity_PoseModel poses the model while it or drawFlags's 0x40000 is set
    uint32_t drawFlags; // 0x1E4, flags; Cutscene_SpawnActors sets 0x40000, 0x200000 and 0x400000
    uint8_t unk1E8[8];
    Vec4 colour;        // 0x1F0, the colour Entity_GetColour blends toward 1 by colourWeight
    float colourWeight; // 0x200, the blend weight
    int32_t tintFrames; // 0x204, 2 or 0 from avatar_SetTintColor
    float pulseStartTime; // 0x208, Vehicle_SetChameleon sets it to the world's time when turned off
    float pulseTimeLeft;  // 0x20C, likewise to 3; while non-zero the colour pulses at its 20 times
    float pulseStrength;  // 0x210, likewise to 8; how much the pulse adds
    uint8_t unk214[0xC];
    InlineArray attachedEffects; // 0x220, its attached effects, as AvatarAttachedFx
    int32_t lastEffectId;        // 0x234, the id the last attached effect got
    uint8_t unk238[8];
    uint8_t gridShapeBase[0x10]; // 0x240, the grid shape's base point Entity_GetTargetShape copies
    Vec4 capsuleBase; // 0x250, an offset Entity_PlaceByBase moves it back by, scaled like scaleZ
    union
    {
        Vec4 capsuleAxis; // 0x260, 0 but for capsuleHeight
        struct
        {
            uint8_t unk260Pad[4];
            float capsuleHeight; // 0x264, a height World_SpawnRegionAvatar takes with modelScale and scaleZ
            uint8_t unk268[8];
        };
    };
    float capsuleRadius; // 0x270, a scale Entity_GetNextModelSphere takes with modelScale and scaleZ
    uint8_t unk274[0x8];
    float unk27C; // 0x27C, copied with the other shapes' values
    uint8_t sphereShapeBase[0x10]; // 0x280, the sphere shape's base
    Vec4 sphereCentre;  // 0x290, a local point objective kind 1 takes through transform
    float sphereRadius; // 0x2A0, type 69's replay spawn scales it by modelScale and scaleZ, plus 100
    uint8_t unk2A4[0xC];
    uint8_t boxShapeBase[0x10]; // 0x2B0, the box shape's base
    Vec4 localBoxMin; // 0x2C0, its local box min
    Vec4 localBoxMax; // 0x2D0, its local box max
    float radiusScale; // 0x2E0, Cutscene_CreateActor doubles it for one model
    uint8_t unk2E4[0xC];
    struct EnclosedAreaBox* areaBox; // 0x2F0, the box of area it's in
    struct EnclosedArea* area; // 0x2F4, the enclosed area group it's in
    float motionBlurTime; // 0x2F8, the time Entity_SpawnMotionBlur builds up
    AssetId bubblesEffect; // 0x2FC, "fxBlockWaterImpactBubbles" once it's in water
    union
    {
        Vec4 shapeRotation; // 0x300, the rotation Entity_GetTargetShape turns its grid shape's height by
        int32_t bubbleFrames; // 0x300, the frames it has spawned those bubbles for, up to 4
    };
    union
    {
        ActuatorHold actuatorHold; // 0x310, how its actuator holds it
        struct
        {
            uint8_t unk310Pad[0x5C];
            int32_t isHeldByActuator; // 0x36C, keeps a vehicle's breakable constraint out of the world while set
            uint8_t unk370[0x10];
        };
    };
    CollisionInfo collisionInfo; // 0x380, its collision sounds and effects
    uint8_t unk48C[4];
    InlineArray swings;        // 0x490, 96-byte records
    InlineArray bodyListeners; // 0x4A4, another body and the collision listener on it, 8 bytes each
    uint32_t collisionFlags;   // 0x4B8, flags: 1 listens to other bodies
    uint32_t rejectedBody;     // 0x4BC
    InlineArray unk4C0;        // 0x4C0, 64-byte records
    uint8_t unk4D4[0xC];
    HavokReferencedObject* actuator; // 0x4E0, its hkpAction; Entity_MakeActuator makes an Actuator
    uint8_t unk4E4[0xC];
    uint8_t followsNet;       // 0x4F0, objective kind 34's end sets it on objects that aren't local
    uint8_t unk4F1[3];
    int32_t hasNetTransform;   // 0x4F4, a remote vehicle only puts its breakable constraint in the world while clear
    uint8_t chasesNetTarget;   // 0x4F8, set while a remote one's actuator follows netPosition on
    uint8_t netTargetIsNew;    // 0x4F9, set when netPosition on has something new
    uint8_t netHasSpeeds;      // 0x4FA, set when netVelocity and netAngularVelocity are speeds to match
    uint8_t keepsFollowingNet; // 0x4FB, keeps it following once netFollowTime runs out
    float netFollowTime;       // 0x4FC, the time left to get there
    Vec4 netPosition;          // 0x500, the actuator's targetPosition
    Vec4 netRotation;          // 0x510, its targetRotation
    Vec4 netVelocity;          // 0x520, its targetVelocity
    Vec4 netAngularVelocity;   // 0x530, its targetAngularVelocity
    Vec4 netAcceleration;      // 0x540
    Vec4 netForceScale;        // 0x550, its forceScale
    std::deque<uint64_t>* netTransformTimes; // 0x560, SystemClock milliseconds of its last net transforms
    float netLinearPeriod;  // 0x564, 0.2: its linear period
    float netAngularPeriod; // 0x568, 0.128: its angular one
    uint8_t unk56C[4];
    int64_t netUpdateTime; // 0x570, the session time the last update came at
    uint8_t unk578[8];
    int32_t hasNewTarget;     // 0x580, set along with targetPosition and targetRotation
    int32_t stopsActuator;    // 0x584
    int32_t holdsTarget;      // 0x588
    int32_t keepsActuatorOff; // 0x58C, set, its actuator is off while settleTime runs
    int32_t movesToTarget;    // 0x590
    int32_t turnsToTarget;    // 0x594
    uint8_t unk598[4];
    int32_t neverHolds; // 0x59C, the actuator's neverHolds
    Vec4 targetPosition; // 0x5A0, a position
    Vec4 targetRotation; // 0x5B0, a rotation quaternion
    float settleTime;     // 0x5C0, how long the move to targetPosition takes, 0 for none
    float settleTimeLeft; // 0x5C4, what is left of it
    uint8_t unk5C8[8];
    Vec4 targetForceScale;       // 0x5D0
    float targetLinearDamping;   // 0x5E0
    float targetLinearSmoothing;                // 0x5E4
    float targetLinearPeriod;    // 0x5E8
    float targetAngularDamping;  // 0x5EC
    float targetTorqueSmoothing; // 0x5F0
    float targetAngularPeriod;   // 0x5F4
    uint8_t unk5F8[8];
    RigidBodyProbe* probe; // 0x600, a VehicleBodyProbe or Entity_MakeProbe's probe; reset when the body goes
    int32_t makesProbe;      // 0x604, set: Entity_MakeProbe makes probe
    int32_t sinks;          // 0x608
    uint32_t probeDragLevel; // 0x60C
    HavokReferencedObject* probeAction; // 0x610, the HavokActionRigidBodyPhysics Entity_StartProbe makes
    float totalVolume;     // 0x614, probe's totalVolume when probeAction was made
    float submergedVolume; // 0x618, the underwaterVolume of probeAction's probe
    float probeShareVolume;          // 0x61C, probe's unk104, by Entity_SetProbeVolumeShare
    float probeVolumeShare;          // 0x620, unk104 over totalVolume
    int32_t isProbeInWater;    // 0x624, while it or isPartlySubmerged, objective kind 3 takes velocity's x and z only
    int32_t isPartlySubmerged; // 0x628
    float leastWaterDepth; // 0x62C, the least depth of the waterContacts records with flag 1, 0 for none
    InlineArray waterContacts; // 0x630, WaterContact records of probe's entries in water
    uint8_t probeIdFlags[0x100]; // 0x644, probe's waterFlagsById
    union
    {
        InlineArray bodyPartList; // 0x744
        struct
        {
            struct EntityBodyPart* bodyParts;    // 0x744
            struct EntityBodyPart* bodyPartsEnd; // 0x748, their end
        };
    };
    union
    {
        InlineArray movingPartList; // 0x758
        struct
        {
            MovingPart* movingParts;    // 0x758
            MovingPart* movingPartsEnd; // 0x75C, their end
        };
    };
    InlineArray unk76C; // 0x76C, pointers
    InlineArray unk780; // 0x780, pointers
    union
    {
        InlineArray physicsSystemList; // 0x794
        struct
        {
            HavokReferencedObject** physicsSystems;    // 0x794, its hkpPhysicsSystems
            HavokReferencedObject** physicsSystemsEnd; // 0x798, their end
        };
    };
    int32_t followsModelRadius; // 0x7A8, set, sphereRadius follows its model's own
    AssetId ragdollId;          // 0x7AC, its ragdoll's asset
    EntityRagdoll* ragdoll;        // 0x7B0
    struct RagdollDefinition* ragdollHolder; // 0x7B4, what holds that asset
    class PhysicsPoseNode* ragdollNode; // 0x7B8, its body node over its animation slots
    int32_t hasFreeRagdollRoot;  // 0x7BC, Mr Patch sets it as it's made
    void* rigidBody; // 0x7C0, its hkpRigidBody
    void* shape;     // 0x7C4, a vehicle's collision shape, cleared with listShape
    uint8_t unk7C8[4];
    int32_t havokAssetKind;   // 0x7CC
    uint32_t bodyFlags;       // 0x7D0, flags; ReplayObject_PlaceEntity sets 0x4 once it places the entity
    int32_t collidesCount;    // 0x7D4, Entity_RemoveFromPhysicalList lowers it
    int32_t keyframedCount;   // 0x7D8, and raises this with its flag
    uint32_t savedFilterInfo; // 0x7DC, the body's filter info from before collidesCount went to 0
    int32_t savedMotionType;  // 0x7E0, its motion type from before keyframedCount was raised
    int32_t ropeCount;        // 0x7E4, how many rope ends hold it
    float restitution; // 0x7E8, a vehicle's: its body's +0x88
    float friction;    // 0x7EC, and its +0x84
    float mass;        // 0x7F0, from its block grid's mass
    uint8_t unk7F4[0xC];
    Vec4 centerOfMassOffset; // 0x800, from its params
    int32_t fixedCount;      // 0x810, message 247 counts it down when typeBits has 0x20000
    int32_t setsMotionType;  // 0x814, set, its body takes the motion type newMotionType
    int32_t laterMotionType; // 0x818, what newMotionType becomes once fixedCount is at 0
    int32_t newMotionType;   // 0x81C
    int32_t avoidsRider;     // 0x820, set while riderPhantom keeps it from its rider
    HavokAabbPhantom* riderPhantom; // 0x824
    int32_t isGhost;        // 0x828, a vehicle split off one with it set gets it too
    int32_t isGhostApplied; // 0x82C, set once isGhost has given its body filter info 6
    uint32_t ghostSavedFilterInfo; // 0x830, the filter info from before
    float savedOpacity;  // 0x834, the split vehicle's colour.w
    float ghostTimeLeft; // 0x838, set to 5 on the split vehicle
    uint8_t unk83C[4];
    float restitutionOverride; // 0x840, the body's +0x88 in place of restitution unless it's the largest float
    uint8_t unk844[0xC];
    Vec4 centerOfMass;          // 0x850, the body's centre of mass, taken when takesCenterOfMass is set
    Vec4 unk860;                // 0x860
    Vec4 centerOfMassShift;     // 0x870, added to it while shiftsCenterOfMass is set
    int32_t shiftsCenterOfMass; // 0x880
    int32_t takesCenterOfMass;  // 0x884
    uint8_t unk888[8];
    HavokAsset* havokAsset; // 0x890, its model's Havok asset
    uint8_t unk894[0xC];
    int32_t physicalBoxRemovedCount;          // 0x8A0, raised by Entity_RemoveFromPhysicalList along with its grid box's count
    int32_t queriesOffCount; // 0x8A4, raised by it with its flag
    int32_t visibleBoxRemovedCount;          // 0x8A8, raised by Entity_RemoveFromVisibleList along with its grid box's count
    int32_t queryMask;       // 0x8AC, Entity_QueueRemoval clears it
    int32_t savedQueryMask;  // 0x8B0, Entity_RemoveFromPhysicalList keeps queryMask here as it clears it
    int32_t usesLayerSix;    // 0x8B4, set: a character's capsule collides as layer 6
    uint16_t elementId;       // 0x8B8, the id script conditions match
    uint16_t linkedElementId; // 0x8BA
    float modelScale; // 0x8BC
    void** model; // 0x8C0
    int32_t modelVariant;     // 0x8C4, its model's value 15, 4 for one picked at random
    int32_t tintIndex;        // 0x8C8, its tint in kAvatarTints
    int32_t environmentIndex; // 0x8CC, its entry of the environment's SortedBoxes, or -1
    void (*onModelValue)(Entity* entity, uint8_t index, uint8_t value, bool unk); // 0x8D0, called first unless unk
    uint8_t unk8D4[0xC];
    Vec4 worldBoxMin;           // 0x8E0, its world box min, as last put in the grid
    Vec4 worldBoxMax;          // 0x8F0, its world box max
    ObjectGridEntry gridEntry; // 0x900, its entry in the world's object grid
    int32_t keepsGridBox;      // 0x9A0, EntityNode_LateStepTree leaves the box alone while set
    uint8_t unk9A4[0xC];
    struct Navigation* navigation; // 0x9B0, its navigation
    int32_t unk9B4;             // 0x9B4, standing may clear it while it lasts
    ModelInstance* secondModel; // 0x9B8, Entity_SetModelValue sets its 4-bit values too
    int32_t unk9BC; // 0x9BC, set on a vehicle as it's made
    uint8_t unk9C0[4];
    EntitySound soundSlots[9]; // 0x9C4, sounds World_RemoveObject stops
    float soundVolume; // 0xA78, the volume of its slot sounds
    int32_t unkA7C; // 0xA7C, set by word 22's replay spawn
    struct TargetBox* targetBox; // 0xA80, its grid box TargetBox_Create made with setsEntityTarget set
    void* unkA84;           // 0xA84, a heap block it owns
    uint32_t stateFlags;    // 0xA88, flags; effect type 4 sets bit 1 on its entities
    int32_t leavingGameRef; // 0xA8C, Vehicle_RespawnTurnedBySeat takes staysAfterGame from it and gameRef
    uint32_t gameRef;       // 0xA90, the id WorldCylinders_IsPointInside matches a cylinder's gameRef against
    uint8_t isDialogActor; // 0xA94, while set a dialog doesn't point its mind at whoever it talks with
    uint8_t sceneState;    // 0xA95, 1 while it handles objMsgId_Avatar_SceneInsert, 2 after, 5 once removed
    uint8_t unkA96[2];
    int32_t targetKind; // 0xA98, the kind TargetBox_Create uses in place of 1
    uint32_t scoreContribution; // 0xA9C, from its params; message 152 gives it
    Profile* onlineOwner;       // 0xAA0, the player a multiplayer game's state 6 spawned the vehicle for
    uint32_t usableOnline;      // 0xAA4, from its params
    uint32_t ownerOnlyOnline;   // 0xAA8, likewise
    float frameTime; // 0xAAC, its frame step, timeScale times the world's
    float timeScale; // 0xAB0, its time scale
    float age;       // 0xAB4, the baddie attack scene control only sends it off its list while it's above a value
    int32_t stepCount;          // 0xAB8, how many steps it has had
    int32_t framesSinceRemoval; // 0xABC, the frames since removal; World_FreeLeavingObjects frees it at 1
    union
    {
        struct
        {
            struct ActorStrategy* strategy; // 0xAC0
            struct ActorMind* mind;     // 0xAC4
            ActorBody* body;         // 0xAC8
            RingQueue* droneActions; // 0xACC; Entity_GetDroneActionKind reads its front element
            union
            {
                struct
                {
                    uint8_t isDroneDone;         // 0xAD0, set once its last drone action is over
                    uint8_t lookedForDroneShape; // 0xAD1, set once droneShape has been looked for
                    uint8_t foundDroneShape;     // 0xAD2, set while it was found
                    uint8_t droneHoldsCounters;  // 0xAD3, set while a type 3 drone action holds its body's counters up
                };
                int32_t isGarageOpen; // 0xAD0, the garage sets it on the world's avatar while it's open
            };
            union
            {
                const struct LevelShape* droneShape; // 0xAD4, the shape a drone waits for a target in
                int32_t unkAD4_i32;                  // script command 166 sets it on the world's avatar
            };
            uint16_t droneKind;    // 0xAD8, script commands 68 and 139 clear it with the drone queue
            uint8_t unkADA[2];
            float droneWait;         // 0xADC, how long it still waits once a target is in droneShape
            ActorSpawnEffects spawnEffects; // 0xAE0, a level element's 0xD0 block, copied in at spawn
            uint8_t unkAFC[4];
            Vec4 lastInsidePosition;  // 0xB00, where it was when it was last inside targetShape
            uint32_t wantedShapeId;   // 0xB10, a type 6 element's 0xC8
            int32_t skipsTargetShape; // 0xB14, set, joining a world doesn't look for targetShape
            const struct LevelShape* targetShape;  // 0xB18, the shape it looks for targets in
            const struct LevelShape* avoidedShape; // 0xB1C, one it keeps out of
            const struct LevelShape* typeShape;    // 0xB20, one of a type's that it's in
            int32_t unkB24;    // 0xB24
            float buggyHealth; // 0xB28, a buggy's: at 1 it needs no health badge
            uint8_t unkB2C[4];
            struct WorldPad* pad; // 0xB30, its pad
            uint32_t blockedButtons; // 0xB34, flags; a warp pad sets 0x4000 on the player standing on it
            float buttonTimes[32];   // 0xB38, a time per pad button; at 0.15 or less a press still counts
            int32_t ignoresStick[2]; // 0xBB8, per pad stick, set: it's ignored
            uint32_t buggyKind;      // 0xBC0, a buggy's kind; its driver's steering goes by it
            float placedPosition[3]; // 0xBC4, where it was placed, as placedAngles
            union
            {
                struct Entity* driver; // 0xBD0, a buggy's: the actor in it; DriveBuggy only boards it while clear
                float placedAngles[3]; // 0xBD0, an actor's: the angles it was placed at
            };
            uint8_t dialogCount;  // 0xBDC, dialogs playing its anims; the last one clears unkBDD and mind's focusEntity
            uint8_t unkBDD;       // 0xBDD
            uint8_t isDialogOver; // 0xBDE, set once a dialog stops playing its anims
            uint8_t unkBDF;
            union
            {
                struct
                {
                    uint8_t entityKind;      // 0xBE0
                    uint8_t navigationPlace; // 0xBE1, 2 and 3 pick its place in its world's navigation contexts
                    uint8_t unkBE2[0x2];
                };
                uint32_t checkpoints; // 0xBE0, a type 244 object's: the checkpoints it shows for, 0 for all
            };
            Profile* player; // 0xBE4, the player IngameView_ShowFinishedGameResults shows the countdown to
            int32_t hasTouchedTarget; // 0xBE8, a buggy's: set while it touches its driver's target or the target's parent
            uint8_t isInWorldArrays[2];
            uint16_t actorFlags; // 0xBEE, flags: with 1 its capsule has property 0x200C rather than 0x200D
        };
        EntityAvatarVehicleState vehicleParts;    // 0xAC0, a vehicle's Havok parts
        EntityAvatarWarpPadState warpPad;         // 0xAC0, a Showdown Town warp pad's state
        EntityAvatarCollectableState collectable; // 0xAC0
        EntityAvatarCraneState crane;                   // 0xAC0, the Showdown Town avatars' (game/avatars_showdown_town.h)
        EntityAvatarCraneSmallState craneSmall;         // 0xAC0
        EntityAvatarGhostCharacterState ghostCharacter; // 0xAC0
        EntityAvatarJiggyBankState jiggyBank;           // 0xAC0
        EntityAvatarJiggyTampererState jiggyTamperer;   // 0xAC0
        EntityAvatarLaserGateState laserGate;           // 0xAC0
        EntityAvatarLockupState lockup;                 // 0xAC0
        EntityAvatarLOGsPalaceState logsPalace;         // 0xAC0
        EntityAvatarJigOVendState jigOVend;             // 0xAC0
        EntityAvatarActorGeneratorState actorGenerator; // 0xAC0
        EntityAvatarPoliceSpawnerState policeSpawner;   // 0xAC0
        EntityAvatarSafeHouseState safeHouse;           // 0xAC0
        EntityAvatarPropsState props;                   // 0xAC0
        EntityAvatarContactDetectorState contactDetector;                     // 0xAC0, the avatars no level owns
        EntityAvatarAirGateState airGate;                                     // 0xAC0
        EntityAvatarTimedGateState timedGate;                                 // 0xAC0
        EntityAvatarWaterDetectorState waterDetector;                         // 0xAC0
        EntityAvatarCPUBrightnessControlUnitState cpuBrightnessControlUnit;   // 0xAC0
        EntityAvatarCPUBugZapperState cpuBugZapper;                           // 0xAC0
        EntityAvatarCPUConsoleAccessHatchState cpuConsoleAccessHatch;         // 0xAC0
        EntityAvatarCPUFlubberFallState cpuFlubberFall;                       // 0xAC0
        EntityAvatarCPUFlubberSpongeState cpuFlubberSponge;                   // 0xAC0
        EntityAvatarCPUFlubberSpongeSpongeState cpuFlubberSpongeSponge;       // 0xAC0
        EntityAvatarCPUFlubberUnitState cpuFlubberUnit;                       // 0xAC0
        EntityAvatarCPUGamePlayCreatorLocatorState cpuGamePlayCreatorLocator; // 0xAC0
        EntityAvatarCPULiftState cpuLift;                                     // 0xAC0
        EntityAvatarCPUSpinningDiskState cpuSpinningDisk;                     // 0xAC0
        EntityAvatarFxAnimEmitterState fxAnimEmitter;                         // 0xAC0
        EntityAvatarFxExplodePartsState fxExplodeParts;                       // 0xAC0
        EntityAvatarFxMotionBlurState fxMotionBlur;                           // 0xAC0
        EntityAvatarMiscAnimDeleteState miscAnimDelete;                       // 0xAC0
        EntityAvatarTerroriumButtonState terroriumButton;                     // 0xAC0
        EntityAvatarTerroriumFloatberrySeedState terroriumFloatberrySeed;     // 0xAC0
        EntityAvatarTerroriumFlowerHeadState terroriumFlowerHead;             // 0xAC0
        EntityAvatarTerroriumFungusBallState terroriumFungusBall;             // 0xAC0
        EntityAvatarTerroriumLiquidSquirterState terroriumLiquidSquirter;     // 0xAC0
        EntityAvatarTerroriumMudMonsterState terroriumMudMonster;             // 0xAC0
        EntityAvatarTerroriumRotatorState terroriumRotator;                   // 0xAC0
        EntityAvatarWeightSwitchState weightSwitch;                           // 0xAC0
        EntityAvatarVehicleGeneratorState vehicleGenerator;                   // 0xAC0
        EntityAvatarIncidentalButterflyState incidentalButterfly;             // 0xAC0
        EntityAvatarIncidentalSwarmState incidentalSwarm;                     // 0xAC0
        EntityAvatarJiggyFrameState jiggyFrame;                               // 0xAC0
        EntityAvatarPitStopState pitStop;                                     // 0xAC0
        EntityAvatarPortalState portal;                                       // 0xAC0
        EntityAvatarSpecospyState specospy;                                   // 0xAC0
        EntityAvatarSphereDockState sphereDock;                               // 0xAC0
        EntityAvatarBoltHeadState boltHead;                                   // 0xAC0
        EntityAvatarAchievementUnlockerState achievementUnlocker;             // 0xAC0
        EntityAvatarBlimpState blimp;                                         // 0xAC0
        EntityAvatarBlockerState blocker;                                     // 0xAC0
        EntityAvatarComponentCrateState componentCrate;                       // 0xAC0
        EntityAvatarSpinbadState spinbad;                                     // 0xAC0
        EntityAvatarBreakableMonitorState breakableMonitor;                   // 0xAC0
        EntityAvatarPropsCollectableState propsCollectable;     // 0xAC0, the props no level owns
        EntityAvatarPropsCPUChipState propsCPUChip;             // 0xAC0
        EntityAvatarPropsCPUFanUnitState propsCPUFanUnit;       // 0xAC0
        EntityAvatarPropsHoverState propsHover;                 // 0xAC0
        EntityAvatarPropsJiggyState propsJiggy;                 // 0xAC0
        EntityAvatarPropsRespawnerState propsRespawner;         // 0xAC0
        EntityAvatarPropsTargetState propsTarget;               // 0xAC0
        EntityAvatarPropsTerroriumGermState propsTerroriumGerm; // 0xAC0
        EntityAvatarBanjolandCactusState banjolandCactus; // 0xAC0, the Banjoland classes' (game/avatars_banjoland.h)
        EntityAvatarBanjolandCactusPlatformState banjolandCactusPlatform; // 0xAC0
        EntityAvatarBanjolandChristmasTreeLightState banjolandChristmasTreeLight; // 0xAC0
        EntityAvatarBanjolandInfoPointState banjolandInfoPoint; // 0xAC0
        EntityAvatarBanjolandLoggoState banjolandLoggo; // 0xAC0
        EntityAvatarBanjolandMansionPieceState banjolandMansionPiece; // 0xAC0
        EntityAvatarBanjolandTargetzanState banjolandTargetzan; // 0xAC0
        EntityAvatarBanjolandClankerEyeState banjolandClankerEye; // 0xAC0
        EntityAvatarBanjolandSecurityCameraState banjolandSecurityCamera; // 0xAC0
        EntityAvatarBackgroundState background; // 0xAC0, a background's (game/background.h)
        EntityAvatarBallState ball; // 0xAC0, the World of Sport avatars' (game/avatars_world_of_sport.h)
        EntityAvatarWorldOfSportBallCoverState worldOfSportBallCover; // 0xAC0
        EntityAvatarWorldOfSportDartboardPlatformState worldOfSportDartboardPlatform; // 0xAC0
        EntityAvatarWorldOfSportDominoState worldOfSportDomino; // 0xAC0
        EntityAvatarWorldOfSportHoopState worldOfSportHoop; // 0xAC0
        EntityAvatarWorldOfSportHurdleState worldOfSportHurdle; // 0xAC0
        EntityAvatarWorldOfSportPizzaStallState worldOfSportPizzaStall; // 0xAC0
        EntityAvatarWorldOfSportRostrumState worldOfSportRostrum; // 0xAC0
        EntityAvatarWorldOfSportSumoBlockState worldOfSportSumoBlock; // 0xAC0
        EntityAvatarTestTrackHurdleState testTrackHurdle; // 0xAC0
    };
    union
    {
        HavokReferencedObject* constraintData; // 0xBF0, a vehicle's breakable constraint's, as breakableData is
        struct ActorSyncEntry* syncEntry; // 0xBF0, an actor's: its place among those it waits for
    };
    union
    {
        HavokReferencedObject* breakableData; // 0xBF4
        int32_t syncKey;                      // 0xBF4, an actor's: the key of the ActorSyncList it joins, 0 for none
    };
    union
    {
        struct PlayerCamera* camera;                // 0xBF8, the camera that follows it (game/player_camera.h)
        HavokReferencedObject* breakableConstraint; // 0xBF8, a vehicle's: the breakable constraint's instance
    };
    class SelectEffect* outline; // 0xBFC, the outline the vehicle editor draws its blocks with
    union
    {
        struct
        {
            uint8_t isEnabled;    // 0xC00, PlayerSights_CanSee needs it set on both entities
            uint8_t wasEnabled;   // 0xC01
            uint8_t isPlayerNear; // 0xC02, set while the local player is near an actor, as actorStrategy_UpdatePlayerNear finds
        };
        Vec4 bodyUpAxis; // a vehicle's: its body's +0xF0 axis, kept by Vehicle_CanAddBreakableConstraint
    };
    union
    {
        struct
        {
            const struct WorldLevel* statLevel; // 0xC10, the level whose stat sheet gives its stats; 0x4A7C into it
            int32_t statObjectType; // 0xC14, an object type its params give the stat sheet over its own, or 0
            uint16_t statRow; // 0xC18, its row there from 1, or 0
            uint8_t unkC1A[2];
            int32_t indicatorKind; // 0xC1C, the HUD indicator to put at indicatorPosition, 0 for none
            alignas(4) float indicatorPosition[4]; // 0xC20
            int32_t strategyIndicator; // 0xC30, the HUD indicator its strategy shows on it, 0 for none
            struct HudIndicatorSet* indicators; // 0xC34, the player's indicators Entity_ShowIndicator adds to
            struct Entity* targetVehicle; // 0xC38, objective kind 10 counts its blocks while its editorCount > 0
            union
            {
                struct Entity* ride; // 0xC3C, a player's ride; ScriptCondition_TestPlayerEnteredRide waits for it
                uint32_t unkC3C_u32; // in word 22's replay objects, set to 1 by their spawn
            };
            struct VehicleSeat* seat; // 0xC40, what the player sits in
            uint8_t boardedAtOnce; // 0xC44, a driving state sends it with the seat
            uint8_t seatPlaceKind; // 0xC45
            uint8_t isGarageSpawn; // 0xC46, set by LevelElementPlayerSpawn_Run on what it spawns in the garage world
            uint8_t unkC47;
            struct Entity* wantedVehicle;    // 0xC48, the vehicle its NavigateCourse goal gets into
            struct Entity* containerVehicle; // 0xC4C, the vehicle of the block message 197 names
            int32_t driveRulesId; // 0xC50, state 6 sets it from its type 21 element's miscAssetId
            struct Entity* buggy;         // 0xC54, the buggy it drives
            struct Entity* carriedEntity; // 0xC58, told objMsgId 222 as Entity_SetCarried changes it
            void* carriedBody;            // 0xC5C, the body it holds, set with it
            AssetId blueprintId;         // 0xC60, a player's vehicle's; a reset falls back to the best golf cart
            AssetId fallbackBlueprintId; // 0xC64, a multiplayer game's start falls back to it
            AssetId noChangeDialogId;    // 0xC68, what actorState_UpdateInteractions queues for a player it doesn't let change
            uint8_t unkC6C[4];
        };
        VehicleMassParts massParts; // 0xC10, a vehicle's mass parts
    };
    uint32_t vehicleState; // 0xC70, flags; replay event 31 puts 0xB in bits 17 to 20
    uint8_t unkC74[0xC];
    // An actor's own, on the Xbox over the vehicle's from 0xC80 on: the seat by it, on the vehicle, and the index of
    // its place there.
    struct Entity* boardingVehicle; // 0xCA0
    struct VehicleSeat* boardingSeat;    // 0xCA4
    uint16_t boardingPlace;             // 0xCA8
    Vec4 boardingSeatPosition;          // 0xC70, where that seat is on the vehicle
    Vec4 boardingPosition;              // 0xC80, where it gets in from
    float boardingAngles[3];            // 0xC90, and the angles there
    int32_t wantedRiderKind;               // 0xC9C, the Passenger strategy sets it to 8 as its scene begins
    uint8_t boardingHasSecondPlace;               // 0xCAA
    uint8_t boardsAtOnce;               // 0xCAB, set when it was told to get in at once
    float reachCentre[3];               // 0xCB0, the middle of reachPhantom's box when it last moved
    int32_t reachKind;                  // 0xCBC, and the box's kind: 2 in a ride, 1 as it holds a body, else 0
    HavokAabbPhantom* reachPhantom;     // 0xCC4, a phantom round it
    InlineArray reachableBodies;        // 0xCC8, the bodies in reach, best first; ActorReachRecord entries
    InlineArray reachableVehicles;      // 0xCDC, and the vehicles
    void* pickedBody;                   // 0xCF0, the body picked from reachableBodies
    void* pickedVehicle;                // 0xCF4
    int32_t pickStep;                   // 0xCF8, 1 or -1 to pick the next one that way
    float pickedBodyTime;               // 0xCFC, how long pickedBody stays picked
    float pickedVehicleTime;            // 0xD00, and pickedVehicle
    void* nearBoltHead;                   // 0xD04, the bolt head it's near enough to wrench, by the bolt head's message
    void* seenBoltHead;           // 0xD0C, that bolt head once it sees it
    int32_t isWarpWaiting;              // 0xDB0, cleared as its WarpToDestination goal looks at warpStage
    int32_t warpStage;                  // 0xDB4, where its warp has got to
    uint8_t isDriveOffPath;             // 0xDBB, set once its driving has been off its path for too long
    Vec4 pastPositions[3];              // 0xD30, where its vehicle has been, latest first, for strategies that keep it
    float pastAngles[3][3];             // 0xD60, and its angles there
    uint8_t hasPastPositions;           // 0xDBC, set once those are filled
    Vec4 lookAheadMin;                  // 0xDD0, the box round the point its driving looks ahead at, min and max
    Vec4 lookAheadMax;                  // 0xDE0
    int32_t hasLookAhead;               // 0xDF0, set once that box is there
    InlineArray obstacles;              // 0xDF8, the DriveObstacle obstacles in it
    uint8_t makesReachPhantom;          // 0xCC0, set, it has reachPhantom in a world
    struct Entity* lastBoltHead;      // 0xD08, what talkTarget was before the step cleared it
    int32_t notesBoltHeads;               // 0xD10, set when its body has state 154, WrenchIt: it takes note of bolt heads
    void* ledgeEdges;                   // 0xD14, Mem_Alloc'd blocks
    void* rejectedEdges;                // 0xD18
    Vec4 warpPosition;                  // 0xD20, where its warp goes
    Vec4 warpRotation;                  // 0xD90, the rotation there
    Vec4 warpVelocity;                  // 0xDA0, and the velocity
    uint8_t warpRetries;                // 0xDB8, set, the warp tries again until there's room
    uint8_t warpHasEffect;              // 0xDB9, set, it warps with an effect
    uint8_t warpRemakesVehicle;         // 0xDBA, set, its vehicle is made anew there
    HavokAabbPhantom* lookAheadPhantom; // 0xDF4, the phantom round lookAheadMin's box
    HavokReferencedObject* listShape; // 0xC80, a vehicle's collision shape parts, with moppTreeShape and moppCode
    HavokReferencedObject* moppTreeShape;    // 0xC84
    HavokReferencedObject* moppCode;    // 0xC88, released only along with moppTreeShape
    InlineArray newShapes;      // 0xC8C, while Vehicle_BuildCollisionShape runs: the shapes its blocks add
    InlineArray newShapeBlocks; // 0xCA0, a value for each
    InlineArray newShapeFlags;  // 0xCB4, and a flag for each, which picks its collision filter
    uint8_t unkCC8[4];
    InlineArray blockGroups; // 0xCCC, a vehicle's block groups, each an Array of blocks; its count is the Xbox's 0xCDC
    int32_t lastGroupCount; // 0xCE0, blockGroups's count a step ago
    struct Array* chargedShields; // 0xCE4, a vehicle's charged energy shield blocks; the first takes its damage
    int32_t groupsAreStale; // 0xCE8, set when one of its blocks loses a join
    int32_t noSplitCount;   // 0xCEC, a count replay event 24 raises; Vehicle_AddOrRemoveEditor too as editorCount leaves 0
    uint8_t unkCF0[4];
    int32_t neverRecovers; // 0xCF4, set by Vehicle_SetUpForStrategy
    float wreckTimeLeft;    // 0xCF8, positive while the wreckEffects effects run
    float mendDelay;        // 0xCFC
    float repairTimeLeft;   // 0xD00, BlueprintSpawner_Spawn sets it from the level's vehicleParams.blockGlobals
    float flashTime;        // 0xD04, replay event 27 sets it
    float averageBlockHealth; // 0xD08, blockHealthTotal over the block count, the editor's fifth dial
    float maxHealth;        // 0xD0C, a vehicle's health Vehicle_RestoreFullHealth puts back
    float health;           // 0xD10, a replay entry resets once it's 0
    float blockHealthTotal; // 0xD14, cleared before the blocks' EnterWorld, which adds to it
    float healthShare;      // 0xD18, objective kind 23 damages a vehicle by it times maxHealth
    float recoverDelay;     // 0xD1C
    uint32_t damageStage; // 0xD20, recorded with event 26
    struct Effect* wreckEffects[3]; // 0xD24, a vehicle's effects while wreckTimeLeft is positive
    struct Effect* repairEffect;    // 0xD30, its effect while repairTimeLeft is positive
    struct Effect* damageEffect;    // 0xD34, an effect Vehicle_ClearNetWreckState ends
    uint8_t unkD38[8];
    Vec4 unkD40;                // 0xD40
    int32_t weldarsBreathRow;   // 0xD50, the world's collisionEffects row for "weldarsbreath"
    int32_t hitByWeldarsBreath; // 0xD54, set once a damage area of that row hit it
    int32_t everHitByWeldarsBreath; // 0xD58, a ride's; objective kind 1 keeps it for a player once finished
    uint8_t unkD5C[4];
    union
    {
        VehicleBlockGrid blockGrid;     // 0xD60, a vehicle's
        BuggyDriveState buggyParts; // 0xD60, and a buggy's
    };
    uint8_t unkDB4[0xDD0 - 0xDB4];
    uint8_t accessoryCount;      // 0xDD0, the first of its blocks' counts, which go on to 0xE5F
    uint8_t hoverCushionCount;   // 0xDD1
    uint8_t aerialCount;         // 0xDD2
    uint8_t balloonCount;        // 0xDD3
    uint8_t containerCount;      // 0xDD4; while set the HUD arrows ask it objMsgId_Banjo_Vehicle_CheckInContainer
    uint8_t engineCount;         // 0xDD5, Vehicle_Step compares it before and after a step
    uint8_t aimedWeaponCount;    // 0xDD6, a vehicle's count of weapons a driver aims by hand
    uint8_t gyroscopeCount;      // 0xDD7, its gyroscopes
    uint8_t selfPoweredJetCount; // 0xDD8, a boat's propulsion comes from it, engineJetCount, sailCount and wheelCount
    uint8_t unkDD9;
    uint8_t engineJetCount;     // 0xDDA
    uint8_t remoteControlCount; // 0xDDB, its remote controls
    uint8_t replenisherCount;   // 0xDDC, while set its fuel and ammo don't come back by themselves
    uint8_t mendSpeed;          // 0xDDD, how many times over its robofix's mendTimeLeft runs down
    uint8_t shieldCount;        // 0xDDE
    uint8_t seatCount;          // 0xDDF, its blocks with a firstPoint
    uint8_t specospyCount[2];   // 0xDE0
    uint8_t sailCount;          // 0xDE2
    uint8_t springCount;        // 0xDE3
    uint8_t wheelCount;         // 0xDE4, a vehicle needs it at 2 or more for its breakable constraint
    uint8_t armedWeaponCount;   // 0xDE5
    uint8_t weightCounts[2]; // 0xDE6, its weights, then a count not worked out
    uint8_t hornCount;          // 0xDE8, set, the FatOaf strategy starts its blocks of kind 21
    uint8_t isHandbrakeOn;      // 0xDE9, set, its handbrake is held on
    uint8_t pushingSpringCount; // 0xDEA, set, restitutionOverride is 0 while it's off the ground
    uint8_t activeCounts[5];    // 0xDEB
    uint8_t magnetsOnCount;     // 0xDF0, a vehicle's count of magnets attached
    uint8_t gruntbotCount;      // 0xDF1, and of the vehicles in gruntbots
    uint8_t fuelBlockCount;     // 0xDF2
    uint8_t ammoBlockCount;     // 0xDF3
    uint8_t unkDF4;
    uint8_t weaponCounts[0xB]; // 0xDF5, a vehicle's weapons by kind
    uint8_t canBroomstickAttack; // 0xE00, set while the Broomstick strategy can attack
    uint8_t unkE01[6];
    uint8_t noEditBlockCount;    // 0xE07, a vehicle's count of attached blocks with flags' bit 0x40
    uint8_t attachedAvatarCount; // 0xE08, a count message 186 raises and 184 lowers
    uint8_t unkE09[3];
    int32_t probeFaceCapacity; // 0xE0C, the capacity of a vehicle's probe's contacts
    union
    {
        uint8_t isFiller;           // 0xE10, set on the fillers LevelFillers_SpawnQueued places
        int32_t probeEntryCapacity; // 0xE10, a vehicle's probe's entry capacity
        struct // an actor's, stepped while isFiller is set
        {
            uint8_t unkE10Pad;
            uint8_t isLeaving;      // 0xE11, set, it fades out and leaves the world
            uint8_t isOnNavigation; // 0xE12, set while it's at a free place on the navigation mesh
            uint8_t unkE13;
        };
    };
    union
    {
        int32_t probeListCapacity; // 0xE14, a vehicle's probe's capacity for its 48-byte lists
        float navigationLookDelay; // 0xE14, an actor's: the time until it looks at its place on the mesh again
    };
    union
    {
        float blockWeight; // 0xE18, a vehicle's: its blocks' weight together
        float leaveDelay;  // 0xE18, an actor's: the time until a filler may leave again
    };
    union
    {
        float skidLength; // 0xE1C, a vehicle's: the longest skid a wheel laid this step; objective kind 22 adds it up
        float fadeStep;   // 0xE1C, an actor's: how much a filler fades in or out a step
    };
    union
    {
        float extraWeight;     // 0xE20, the gravity a vehicle's boat adds, per unit
        int32_t idleAnimation; // 0xE20, an actor's: the idle animation it takes, out of range for any
    };
    union
    {
        float buoyancy;         // 0xE24, what a vehicle's buoyancy blocks hold up when they're all under water
        int32_t netPlayerIndex; // 0xE24, an actor's: its net player's playerValue, -1 for none
    };
    union
    {
        struct
        {
            uint8_t hasLivePlayer;       // 0xE28, an actor's, from its params: a live player drives it
            uint8_t hasPlayerIndicators; // 0xE29, set once the local players' HUD indicators show it
            uint8_t isSuperUserChecked;     // 0xE2A, set once its player has been looked up in the super user list
            uint8_t unkE2B;
            class HologramEffect* hologram;                 // 0xE2C, an actor's hologram over it
            uint64_t hologramTime;                          // 0xE30, the SystemClock ms hologram was last looked at
            class ScreenCorruptionEffect* screenCorruption; // 0xE38, its player's; while there it can't pick things up
            AssetId pickedBlueprintId; // 0xE3C, the pause menu's pick, given while isFadingIn and isFadingOut are clear
            class ScreenBlurEffect* fade; // 0xE40, the fade it's made behind
            int32_t isFadingIn;  // 0xE44, set while that comes in
            int32_t isFadingOut; // 0xE48, and as it goes
            float fadeAmount;    // 0xE4C, how far it is, 0 to 1
        };
        struct // a vehicle's, set by its seat
        {
            int32_t hasSeatAxes; // 0xE28, set with both below
            Vec4 seatAxisZ;      // 0xE30, the seat's z axis
            Vec4 seatAxisDown;   // 0xE40, its y axis turned over
        };
    };
    float engineFuelUse;    // 0xE50, what its engines use of resource 0 a second
    uint8_t unkE54[0xC];
    Vec4 spinAxis;         // 0xE60, the axis its turns are counted from
    int32_t isSpinTracked; // 0xE70, set while it's turning about it
    int32_t spinIndex;     // 0xE74, the hasSpun entry the turn is for
    float spinWay;         // 0xE78, 1 or -1, which way
    float lastSpinCos;     // 0xE7C, the turn's last cosine
    float spinTimeLeft;   // 0xE80, a time objective kind 5 counts down by frameTime
    int32_t keepsSpinTime;  // 0xE84, while set kind 5 puts spinTimeLeft back to 2
    int32_t hasSpun[4]; // 0xE88, flags objective kind 5 counts by its countedFlag
    uint8_t unkE98[8];
    float fuelCapacity; // 0xEA0, the editor's second dial and a blueprint's fuelCapacity
    float ammoCapacity; // 0xEA4, the third and ammoCapacity
    float thirdCapacity;    // 0xEA8, with fuelCapacity and ammoCapacity the most its three resources hold
    float resourcesLeft[3]; // 0xEAC, and what is left of each
    float unkEB8[3];        // 0xEB8
    union
    {
        int32_t hasUnlimitedResource[3]; // 0xEC4, set, the resource never runs out
        struct
        {
            int32_t hasUnlimitedFuel; // 0xEC4, BlueprintSpawner_Spawn sets it and hasUnlimitedAmmo, or repairTimeLeft
            int32_t hasUnlimitedAmmo; // 0xEC8
            int32_t unkECC;           // 0xECC
        };
    };
    int32_t showsFuelReplenish; // 0xED0, set, a vehicle's fuel blocks show their "replenish" effects
    int32_t showsAmmoReplenish; // 0xED4, set, its ammo blocks do
    uint8_t unkED8[4];
    int32_t resourceCameBack[3]; // 0xEDC, set as one of resourcesLeft comes back, for its riders' dials
    uint32_t collisionGroup; // 0xEE8, a vehicle's collision group, which its projectiles' filter info takes
    float empTimeLeft;   // 0xEEC, a vehicle's: what its last EMP hit gave, run down
    uint8_t unkEF0[4];
    float lessGripTimeLeft;  // 0xEF4, runs down while vehicleFlags has 0x200
    float freezeTimeLeft;    // 0xEF8, a freeze's time, which fire takes from
    float thawCueDelay;      // 0xEFC, 1 less than freezeTimeLeft at first
    float freezeCooldown;    // 0xF00, the time until it can freeze again
    float frozenTime;        // 0xF04, how long it has been frozen
    float freezeQuarterTime; // 0xF08, a quarter of the freeze's time
    class FxEffectFrozen* frozenEffect; // 0xF0C, its frozen effect
    uint32_t freezeStartCell; // 0xF10, the packed grid position of the block that froze first
    AudioEmitterHandle statusEmitter; // 0xF14
    const uint32_t* statusCue; // 0xF20, the cue statusEmitter plays
    int32_t rustChanged; // 0xF24, set as rustAmount changes hands
    float rustDamageDelay;  // 0xF28, -1 without a rust ball
    float rustInterval;     // 0xF2C
    int32_t rustRow;        // 0xF30
    float rustAmount;       // 0xF34, how rusted it is
    uint32_t rustStartCell; // 0xF38, the packed grid position of the block the first rust ball is on
    InlineArray rustBalls; // 0xF3C, the rust balls on it, Entity pointers
    AudioEmitterHandle rustEmitter; // 0xF50
    uint32_t rustingCue; // 0xF5C, the cue the last rust ball gave it, played at random as it moves
    int32_t isChameleonOn;     // 0xF60, a vehicle block's chameleon state
    int32_t isChameleonEnding; // 0xF64, set while isChameleonOn is clear
    float chameleonTime;       // 0xF68, 3.5 or 0; how long the chameleon state has been on, or off
    float chameleonShown;      // 0xF6C, 1 at first; how much it shows
    int32_t unkF70;            // 0xF70
    float chameleonEngine;    // 0xF74, 0 to 1, a vehicle's engines' "chameleon_engine"
    int32_t keepsChameleonCharge; // 0xF78, set by the FatOaf strategy with chameleonSpeedShare
    int32_t unkF7C;               // 0xF7C
    float firstChameleonOpacity;  // 0xF80, with the second its fuel capsules' effects' alphas in the two viewports
    float secondChameleonOpacity; // 0xF84
    float chameleonSpeedShare;  // 0xF88, from 0 to 1
    VehicleBlock* mendedBlock; // 0xF8C, the block its robofix mends
    float mendTimeLeft;   // 0xF90, -1 at first
    float mendTime;       // 0xF94, what mendTimeLeft goes back to
    float mendShare;      // 0xF98, the part of the block's maxHealth it gives back
    int32_t looksForMend; // 0xF9C
    int32_t robofixCount; // 0xFA0, picks the vehicleBlockGlobals rate from 7 on its health comes back at
    struct Effect* mendEffect; // 0xFA4, the robofix's effect on mendedBlock
    AssetId mendEffectId;      // 0xFA8, that effect
    int32_t isEjectorHeld;        // 0xFAC, set while its ejector seat's button is held
    int32_t isEjectorWaiting;     // 0xFB0, set while an ejector seat waits to go off by itself
    int32_t isSpecospyOut;        // 0xFB4, a ride's: MapScene_PlaceIcon asks it for its active Spec-O-Spy while set
    int32_t specospyNeedsRelease; // 0xFB8, set as its Spec-O-Spy ends, until that block's button is let go
    int32_t stickyBallsOut;       // 0xFBC, how many of its sticky balls are out
    VehicleBlock* activeShield; // 0xFC0, the energy shield that takes what would freeze or slow it, or null
    // How its fuel comes back; "vehicledefaultsettings" gives the floats, from its float 13 on.
    int32_t hasRefuelSettings; // 0xFC4, set once they are here
    float refuelBelow;         // 0xFC8, the fuel it starts under
    float refuelTime;          // 0xFCC, what refuelTimeLeft starts at
    float refuelShare;         // 0xFD0, the part of fuelCapacity it gives back
    float leastRefuelSpeed;    // 0xFD4, the least refuelSpeed is
    float mostRefuelSpeed;     // 0xFD8, and the most
    float refuelTurnGain;      // 0xFDC, what a turn of the driver's stick adds to it
    float refuelSlowdown;      // 0xFE0, what it loses a second
    float refuelStickLow;      // 0xFE4, how low the stick has to go
    float refuelStickHigh;     // 0xFE8, and how high
    int32_t isRefuelling;      // 0xFEC, set while it's under way
    float refuelTimeLeft;      // 0xFF0, what is left to run down
    int32_t refuelSpeed;       // 0xFF4, how fast it does
    int32_t wasRefuelStickLow; // 0xFF8, set after the stick went low
    const uint32_t* refuelCue; // 0xFFC, the cue refuelEmitter plays, cleared as it stops
    AudioEmitterHandle refuelEmitter; // 0x1000
    int32_t isLiftShareStale; // 0x100C, 1 at first
    float liftShare;          // 0x1010, 1 at first
    uint8_t unk1014[4];
    int32_t hasReloadSettings; // 0x1018, hasRefuelSettings for its ammo, from float 24 on
    float reloadBelow;         // 0x101C, the part of ammoCapacity it starts under
    float reloadTime;          // 0x1020, how long it takes
    float reloadShare;         // 0x1024, the part of ammoCapacity it gives back
    int32_t isReloading;       // 0x1028, set while it's under way
    float reloadTimeLeft;      // 0x102C, the time left
    const uint32_t* reloadCue; // 0x1030, likewise for reloadEmitter
    AudioEmitterHandle reloadEmitter; // 0x1034
    InlineArray gruntbots; // 0x1040, a vehicle's: the gruntbots on it, Entity pointers
    uint8_t unk1054[0x1060 - 0x1054];
    class VehicleController* controllers[4]; // 0x1060, Vehicle_ReleasePhysicsParts runs their Stop
    int32_t disabledCount;     // 0x1070, a count Vehicle_ClearNetWreckState lowers
    int32_t isStickReversed;   // 0x1074, objective kind 31 sets it on the level's vehicles
    int32_t areControllersOff; // 0x1078, set, a vehicle's controllers aren't stepped
    int32_t hasNoDrivenWheels; // 0x107C, a multiplayer game's state 6 sets it from its start record's wheelsNotDriven
    float fuelShare;           // 0x1080, the flight's GetBlockForce holds throttle within plus or minus it
    float controlsOffTime;     // 0x1084, a time that runs down each step
    float shotDropPerSpeed;    // 0x1088, lowers a vehicle's shots by its speed
    uint8_t unk108C[4];
    float flightExtraMass;        // 0x1090, the extra mass a vehicle's flight controller adds
    int32_t isFlyingLevel;        // 0x1094, cleared by the flight's Step
    int32_t isFlyingLevelFlipped; // 0x1098, set by the flight's Step while its unbalancedTurn.z passes 1
    float steeringAngles[5]; // 0x109C, a vehicle's steering wheels' samples' second values averaged
    float steeringSpeeds[5]; // 0x10B0, a vehicle's; Vehicle_GetSteeringAngleForSpeed steps its angles at them
    uint8_t unk10C4[0x10E0 - 0x10C4];
    Vec4 airTurn; // 0x10E0, its motor's angularPush while hasAirControl is set
    Vec4 airPush; // 0x10F0, and its linearPush
    float stickTurnTime;   // 0x1100, how long the stick has turned it
    int32_t facesStickYaw; // 0x1104, set once it faces stickYaw
    float stickYaw;        // 0x1108, the yaw the stick points it at
    float lastStick[2]; // 0x110C, the stick a step ago
    int32_t hasGyroscopePower; // 0x1114, keeps a vehicle's breakable constraint out of the world while set
    int32_t hasAirControl;     // 0x1118, set while airTurn or airPush isn't about zero
    float airPitchStrength;     // 0x111C
    float airYawSpeed;          // 0x1120
    float airRollStrength;      // 0x1124
    float airPushStrength;      // 0x1128
    float baseAirPitchStrength; // 0x112C, vehicleFixedParams' float 16
    float baseAirYawSpeed;      // 0x1130, its float 17
    float baseAirRollStrength;  // 0x1134, its float 15
    float baseAirPushStrength;  // 0x1138, its float 18
    void* probeListener;        // 0x113C, a vehicle's VehicleImpulseListener on probe; freed by Vehicle_ReleasePhysicsParts
    Vec4 editorCuePosition;    // 0x1140, where the editor plays its cues for the vehicle
    Vec4 pickedUpRotation;     // 0x1150, its rotation as it was picked up
    Vec4 heldPosition;         // 0x1160, the position the editor holds a picked up vehicle at
    Vec4 heldRotation;         // 0x1170, and its rotation
    Vec4 heldOffset;           // 0x1180, what is added to that position
    Vec4 heldRotationOverride; // 0x1190, the rotation held in place of its own unless it's the identity
    int32_t isOnBench;           // 0x11A0, set while it's on the bench
    int32_t editorCount;         // 0x11A4, editors holding it; Vehicle_AddOrRemoveEditor counts them
    int32_t isPickedUp;          // 0x11A8, keeps a vehicle's breakable constraint out of the world while set
    int32_t addingCount;         // 0x11AC, set while something is to be added to it
    int32_t lastEditorCount;     // 0x11B0, editorCount a step ago
    int32_t wasPickedUp;         // 0x11B4, and isPickedUp
    int32_t lastAddingCount;     // 0x11B8, and addingCount, kept while addingTimeLeft runs
    int32_t keepsAdding;         // 0x11BC
    float addingTimeLeft;        // 0x11C0, a second at first
    int32_t unk11C4;             // 0x11C4
    float liftHeight;            // 0x11C8, how high it's lifted
    float lastLiftHeight;        // 0x11CC, and a step ago
    int32_t isHeldPlaceNew;      // 0x11D0, set while heldPosition and heldRotation are new
    float previewSpin;           // 0x11D4, the angles it sways by
    float previewSteer;          // 0x11D8
    float previewSteerWay;       // 0x11DC, 1 or -1, the way previewSteer goes
    float previewPropellerAngle; // 0x11E0
    VehicleEditorSlot editorSlots[2]; // 0x11E4, per local player
    uint8_t unk1214[0x1220 - 0x1214];
    union
    {
        InlineArray partList; // 0x1220
        struct
        {
            struct VehiclePart* parts;    // 0x1220, its parts by kind
            struct VehiclePart* partsEnd; // 0x1224, their end
        };
    };
    InlineArray riders; // 0x1234, a vehicle's VehicleRider riders
    int32_t isGridBoxStale; // 0x1248, Vehicle_BuildPhysicsParts sets it
    int32_t rewindHolds;       // 0x124C, holds on its body's rewind filter layer
    uint32_t rewindFilterInfo; // 0x1250, the body's filter info while there are any
    uint8_t unk1254[0x1270 - 0x1254];
    Vec4 lastPosition;   // 0x1270, where a vehicle was at its last step
    int32_t hasLastPosition; // 0x1280, set once lastPosition is
    struct QuadList* quads; // 0x1284, the quads replay event 25 adds to
    struct Effect* breakOffTrail; // 0x1288, its break-off smoke trail
    float trailEndTime;           // 0x128C, the world time the trail runs to
    struct Effect* shieldEffect;  // 0x1290, its energy shields' effect
    class EffectInstance* shieldEffectInstance; // 0x1294, that effect's instance
    uint8_t unk1298[8];
    int32_t isRewinding;      // 0x12A0, set, it neither fires nor uses its resources
    int32_t hasRewindStarted; // 0x12A4, set once its rewind for isRewinding has started
    class HologramEffect* rewindHologram; // 0x12A8, the hologram over it meanwhile
    int32_t isRewindKeyframed;   // 0x12AC, set while that keeps its body keyframed
    uint8_t unk12B0[0x10];
    int32_t hasReplayPose;   // 0x12C0, set as a replay entry hands back the pose below
    uint8_t unk12C4[0xC];
    Vec4 replayPosition;   // 0x12D0, the position
    float replayAngles[3]; // 0x12E0, the angles
    uint8_t unk12EC[4];
    Vec4 replayVelocity;        // 0x12F0, the velocity
    Vec4 replayAngularVelocity; // 0x1300, the turn rate
    float rumbleTime;           // 0x1310, its blocks add the lengths of the rumbles they gave its driver's pad
    float rumbleCooldown;       // 0x1314, while set its driver's pad doesn't rumble
    int32_t hasRumbled;         // 0x1318, set as the pad rumbles
    uint8_t unk131C[4];
    uint8_t rollingSurface;   // 0x1320
    uint8_t unk1321[3];
    AudioEmitterHandle rollEmitter;       // 0x1324, its wheels rolling, on the surface rollingSurface
    float sentRollVolume;                 // 0x1330, the "RoadNoiseVolume" sent last
    AudioEmitterHandle skidEmitter;       // 0x1334, and skidding
    float sentSkidEnergy;                 // 0x1340, the "SkidEnergy" sent last
    const uint32_t* rollCue;              // 0x1344, the cue rollEmitter plays
    const uint32_t* skidCue;              // 0x1348, and skidEmitter
    float skidEnergy;                     // 0x134C, how much they skid, smoothed
    AudioEmitterHandle suspensionEmitter; // 0x1350, its suspension bottoming out
    float hardestSuspensionHit;           // 0x135C, the hardest hit since the last step, 1 for none
    uint32_t suspensionCue;               // 0x1360, its cue
    float suspensionSoundDelay;           // 0x1364, the time until the next may play
    uint32_t gripFadeCue; // 0x1368, the cue gripFadeEmitter plays
    uint32_t gripLostCue; // 0x136C, the one that ends it
    AudioEmitterHandle gripFadeEmitter; // 0x1370
    float breakUpSoundDelay;    // 0x137C, the time until breakUpEmitter may play
    AudioEmitterHandle breakUpEmitter; // 0x1380
    int32_t isBreakUpPlaying;  // 0x138C, set while it does
    struct BlockSounds* blockSounds; // 0x1390, its blocks' shared sounds (game/vehicle_block_sounds.h)
    float editingDuck;        // 0x1394, up to 100 while it's held
    int32_t playedWheelSound; // 0x1398, cleared each step
    uint32_t takenButtons;   // 0x139C, flags 0x1000, 0x2000 and 0x4000 for buttonAssets's three assets
    AssetId buttonAssets[3]; // 0x13A0, assets a vehicle's blocks take bits from
    uint32_t buttonEntries[3]; // 0x13AC, the entry each of them applies to
    uint8_t unk13B8[0x1478 - 0x13B8];
    uint32_t lockedButtons; // 0x1478, every takenButtons flag Vehicle_AssignButtons has set
    float lockedButtonTime; // 0x147C, the time until lockedButtons clears
    std::unordered_map<uint32_t, int32_t>* blockReadiness; // 0x1480, what 825D8AC0 looks a key up in
    int32_t canShowIndicators; // 0x1484, set on a vehicle VehicleSpawner_CreateVehicle spawns
    int32_t showsIndicator[2]; // 0x1488, per local player, set while its HUD indicator 57 shows
    int32_t countScalePower; // 0x1490, CountScale_Get's power
    int32_t usesCountScale;  // 0x1494, CountScale_Get scales only while set
    union
    {
        InlineArray blockList; // 0x1498
        struct
        {
            VehicleBlockEntry* blocks;    // 0x1498, a vehicle's (type 267) block entries
            VehicleBlockEntry* blocksEnd; // 0x149C, their end
            void* unk14A0;
            uint16_t unk14A4;
            uint16_t unk14A6;
            uint16_t blockCount; // 0x14A8, Vehicle_SetHealth picks a block entry below it
        };
    };
    int32_t missingBlocksFrames; // 0x14AC, Vehicle_SpawnPlayerBlueprint turns -1 into 2
    InlineArray missingBlocks; // 0x14B0, a vehicle's VehicleMissingBlock entries
    uint8_t unk14C4[0x14D0 - 0x14C4];
    struct Cutscene* cutscene; // 0x14D0, the cutscene that spawned it; script command 142 counts those without
    int32_t cutsceneActorIndex; // 0x14D4, its actor index there
    uint8_t unk14D8[8];
    Vec4 actorOffset;        // 0x14E0, from the cutscene's spawn
    int32_t isKeyframed;     // 0x14F0, likewise
    float suspensionShare;   // 0x14F4, likewise, from 0 to 1
    float spawnHeight;       // 0x14F8, Vehicle_GetReachBelowOrigin's at the spawn
    float lastActorHeading;  // 0x14FC, its actor's heading a step ago
    Vec4 lastActorPosition;  // 0x1500, the actor's position then
    Vec4 lastActorRotation;  // 0x1510, and its rotation
    int32_t isPlacedAtActor; // 0x1520, cleared by the spawn
    float keyframedTimeLeft; // the port's own: how long its body stays keyframed after isBodyKeyframed is cleared
    uint8_t unk1528[8];
    Vec4 keptVelocity;    // 0x1530, the velocity it keeps to while wasBodyKeyframed is set
    float keptTurnRates[3]; // 0x1540, and the turn rates
    int32_t hasSpecospyParams;     // 0x154C, set as Vehicle_SetSpecospyParams gives it specospyParams
    int32_t areSpecospyParamsNew;  // 0x1550, likewise
    int32_t wantsSpecospyAction;   // 0x1554, set by its driver's strategy
    int32_t wantsBuoyancyListener; // 0x1558, set for it to have buoyancyListener
    float probeVolumeShareOverride;                 // 0x155C, what Entity_SetProbeVolumeShare gives its probe, -1 for none
    int32_t wasBodyKeyframed;      // 0x1560, isBodyKeyframed a step ago
    int32_t isBodyKeyframed;       // 0x1564, set for its body to be keyframed
    void* specospyParams;  // 0x1568, its own copy of a 176-byte asset, from the heap
    HavokReferencedObject* specospyAction; // 0x156C, a vehicle's hkpAction
    int32_t buoyancyMode; // 0x1570, buoyancyListener's
    float buoyancyScale;  // 0x1574, likewise
    void* buoyancyListener; // 0x1578, a vehicle's VehicleBuoyancyListener listener; freed by Vehicle_ReleasePhysicsParts
    int32_t ignoresWaterPush; // 0x157C, its probe's ignoresWaterPush
    union
    {
        InlineArray attachedList; // 0x1580
        struct
        {
            struct Entity** attached;    // 0x1580, the vehicles attached; objective kind 3 flags them with the ride
            struct Entity** attachedEnd; // 0x1584, their end
        };
    };
    InlineArray connectedVehicles; // 0x1594
    InlineArray ropes;             // 0x15A8, Entity pointers; its box takes theirs in
    uint8_t unk15BC[4];
    Vec4 vehicleBoxMin;       // 0x15C0, its box min
    Vec4 vehicleBoxMax;       // 0x15D0, and max
    Vec4 attachedBoxMin;      // 0x15E0, the box that takes in the attached vehicles' too, min
    Vec4 attachedBoxMax;      // 0x15F0, and max
    int32_t hasVehicleBox;    // 0x1600, set while vehicleBoxMin and vehicleBoxMax hold its box
    int32_t hasAttachedBox;   // 0x1604, set while attachedBoxMin and attachedBoxMax hold one
    int32_t isAttached;       // 0x1608, set while it's attached to others
    int32_t isAttachedStale;  // 0x160C, set for attached to be gathered again
    int32_t isConnectedStale; // 0x1610, set once it was
    uint8_t unk1614[0xC];
    struct GameWorld* spotlightWorld; // 0x1620, the world spotlight is in
    int32_t spotlight;                // 0x1624, a vehicle's spotlight handle, -1 for none
    int32_t spotlightsChanged;        // 0x1628, set while spotlights changed
    int32_t spotlightCount;           // 0x162C, the lights in spotlights
    VehicleSpotlight spotlights[8];        // 0x1630, its blocks' spotlights
    char16_t displayName[0x40]; // 0x1830, its display name
    Profile* ownerPlayer; // 0x18B0, the player: VehicleSpawner_CreateVehicle sets it from its spawner's player
    AssetId spawnBlueprintId; // 0x18B4, the blueprint BlueprintAssetSpawner_Spawn spawned it from
    int32_t waitsForBlocks;     // 0x18B8, set until its pendingBlocks are in
    struct Array* pendingBlocks; // 0x18BC, blocks that aren't on it yet
    uint8_t usedBlockIds[0x20];  // 0x18C0
    uint32_t vehicleFlags; // 0x18E0, flags BlueprintSpawner_Spawn sets
    uint8_t unk18E4[4];
    struct VehicleRiderPad* riderPads; // 0x18E8, a list Vehicle_GetDriverPad walks
    uint8_t unk18EC[4];
    // 0x18F0, from its physics lists. wheelsAligned set, its breakable constraint turns its motor on and holds its body
    // at wheelCenter; the editor's first dial takes the larger of topSpeed and thrusterTopSpeed.
    VehicleDriveSummary driveSummary; // 0x18F0
};

// What a world's 0x7FC list holds: an entity called through its class's slots, which the Xbox used as a vtable.
class WorldEntityObject : public Entity
{
public:
    void HandleMessage(void* message) { Slot<void (*)(Entity*, void*)>(3)(this, message); } // handles a message
    void Step(struct GameWorld* world) { Slot<void (*)(Entity*, GameWorld*)>(5)(this, world); }
    // Fills the draw list for the two local players' entries.
    void AddToDrawList(void* const* playerAvatars, WorldDrawList* list)
    {
        Slot<void (*)(Entity*, void* const*, WorldDrawList*)>(12)(this, playerAvatars, list);
    }
    // An actor's: the box of whoever it takes as its first target, or null.
    struct TargetBox* GetTarget() { return Slot<struct TargetBox* (*)(Entity*)>(14)(this); }

    static WorldEntityObject* FromLink(WorldLink* link);
    static WorldEntityObject* FromRemovalLink(WorldLink* link);

private:
    template <typename Fn> Fn Slot(int index) const
    {
        return reinterpret_cast<Fn>(reinterpret_cast<void (*const*)()>(objectClass)[index]);
    }
};

// An entry of an entity's riderPads list; its rider's DriveVehicle state holds it (game/state_drive.h).
struct VehicleRiderPad
{
    VehicleRiderPad** previousLink; // 0x00, the link that leads to it; on the Xbox the entry before, the list's head first
    VehicleRiderPad* next;          // 0x04, the next
    struct VehicleDriverPad* pad; // 0x08, what Vehicle_GetDriverPad gives
    struct Entity* rider;       // 0x0C
    int32_t isDriver;           // 0x10, entries with it clear are skipped
};

// What an VehicleRiderPad entry's pad points to; Vehicle_GetStickInput reads the latestIndex-th of samples.
struct VehicleDriverPadSample
{
    uint32_t pressed; // 0x00, flags
    uint8_t unk04[8];
    uint32_t buttons;   // 0x0C, the buttons held
    float leftStick[2]; // 0x10
    uint8_t unk18[8];
    float triggers[2]; // 0x20, Vehicle_GetTriggerInput reads these
};
struct VehicleDriverPad
{
    uint32_t unk00; // these four as a WorldPad's (game/worlds.h), which it is
    void* unk04;    // 0x04
    int32_t unk08;  // 0x08
    uint32_t unk0C; // 0x0C
    int32_t latestIndex;          // 0x10
    VehicleDriverPadSample samples[1]; // 0x14, 40 bytes each
};

// What an entity's seat points to, also a vehicle's block with flag 8 and its part of kind 2.
// Seat_GetRole reads its 0x334, 0x340 and 0x474 flags.
struct VehicleSeat : VehicleBlock
{
};

// An entity's part, 8 bytes on the Xbox.
struct VehiclePart
{
    int32_t kind;      // 0x00, its kind
    VehicleSeat* block; // 0x04
};

// A vehicle's rider, 16 bytes on the Xbox.
struct VehicleRider
{
    int32_t blockKind; // 0x00, the kind of block it's at
    Entity* rider;     // 0x04
    const struct VehicleSeat* seat; // 0x08, the seat it's at: another key it can be found by, null for none
    uint8_t entersAtOnce;  // 0x0C
    uint8_t unk0D[3];
};

// What an entity's attachment points to.
struct EntityAttachment
{
    uint8_t attachMode;         // 0x00, how Entity_UpdateParentFrame attaches it without parent (1 to 4)
    uint8_t parentedAttachMode; // 0x01, and with parent
    uint8_t unk02[0x2];
    union
    {
        uint32_t index;                         // mode 2: a bone of the parent
        const struct ModelNode* point; // modes 3 and 4: a point on the parent
    } parentPoint;                              // 0x04
    const struct ModelNode* ownPoint; // 0x08, mode 4: the matching point on this entity
    Entity* parent;              // 0x0C, the entity Entity_GetParent takes as the parent
    Matrix44 parentFrame;        // 0x10, the parent frame
    Matrix44 inverseParentFrame; // 0x50, its inverse
};

// What an entity's navigation points to: its place in its world's navigation.
struct WorldNavigation;
struct NavigationHolder;
struct NavigationJobHolder
{
    uint8_t unk00[4];
    WorldNavigation* job; // 0x04, the world's job
};
struct Navigation
{
    NavigationJobHolder* jobHolder; // 0x00
    Entity* entity;           // 0x04, the entity
    NavigationHolder* holder; // 0x08, holds its agent and the path it's on
    int32_t findQueryIndex;   // 0x0C, its item in the job's findQueries, negative for none
    int32_t stepQueryIndex;   // 0x10, and in stepQueries
    float agentRetryDelay;              // 0x14, 1
    int32_t releasesWhenFree; // 0x18, set to let go of it all once the job is free
    int32_t hasNoAgent;       // 0x1C, set, Navigation_EnsureAgent makes it no agent
};

// What an entity's strategy points to: its actorStrategy, type 8. 144 bytes on the Xbox.
struct ActorStrategy : Object
{
    Entity* entity;               // 0x30, its entity
    int32_t entryStrategy;        // 0x34, the state to enter once it's in a world: a strategy id
    int32_t startStrategy;        // 0x38, the ids its params name, celebratedStrategy to enabledStrategy too
    int32_t currentStrategy;      // 0x3C, the state it's in
    int32_t celebratedStrategy;   // 0x40
    int32_t stalledStrategy;      // 0x44
    int32_t targetLostStrategy;   // 0x48
    int32_t targetHiddenStrategy; // 0x4C
    int32_t enabledStrategy;      // 0x50
    int32_t previousStrategy;     // 0x54, the state before
    int8_t busyCount;             // 0x58, raised on entering states 1030 and 1071, lowered on leaving those and 1040
    uint8_t ignoresActionEnd;     // 0x59, set, objMsgId_Actor_ActionEnd is ignored
    uint8_t canDie;               // 0x5A
    uint8_t unk5B;
    float stallTime;              // 0x5C, how long state 1071 lasts
    AssetId scriptedGoals;        // 0x60, the goals state 1067 runs
    int32_t repeatsScriptedGoals; // 0x64, set, state 1067 runs them again once they're done
    uint8_t unk68[8];
    uint32_t searchFlags;       // 0x70, the flags its target search goes by
    uint32_t targetKinds;       // 0x74, the kinds of boxes it looks for, a bit each
    int32_t targetObjectType;   // 0x78, an object type
    uint32_t maxTargetPursuers; // 0x7C
    float searchRadius; // 0x80, how far its search reaches; script command 7 sets it on the entities of its type
    float engageRange;  // 0x84
    int32_t findsNoTarget; // 0x88, set, it finds no target
    int32_t mayAttack;     // 0x8C
};

// What an entity's mind points to: its actorMind, type 7. 416 bytes on the Xbox.
struct ActorMind : Object
{
    Entity* entity;      // 0x30, its entity; actorMind_SetPath matches its blocks by it
    Entity* focusEntity; // 0x34, whoever it's after
    struct TargetBox* target;       // 0x38, its target, which it holds a reference on
    struct TargetBox* secondTarget; // 0x3C, another, dropped when it's removed
    int32_t destinationId; // 0x40, the id of a level element its WarpToDestination goal goes to, 0 for none
    struct WorldPath* path;                 // 0x44, the path actorMind_SetPath put it on
    struct WorldPathFollower* pathFollower; // 0x48, its block there
    int32_t facesJumpPoint; // 0x4C, while set its actorBody's getStandState and getWalkState give 119 and 147
    Vec4 jumpFacePoint;     // 0x50, while facesJumpPoint is set the point a jumping actor faces
    uint8_t unk60[4];
    float unk64; // 0x64, picked at random between its params' unk9C and unkA0
    uint8_t unk68[0x88];
    WorldLink goals;         // 0xF0, its next is the first ActorGoal waiting
    int32_t lastGoalResult;  // 0xF8, what the last goal to finish returned
    int32_t leavesWorld;     // 0xFC, set, its entity leaves the world after the step
    float extraReturnRadius; // 0x100, cleared as its strategy changes
    float driveSpeed;        // 0x104, the speed it drives to its destination at in place of its goal's, 0 for none
    int32_t actionCount;                   // 0x108, how many named actions it has
    const struct ActorMindAction* actions; // 0x10C, them, sorted by name: an asset
    int32_t destinationIndex; // 0x110, which of destinations and unk180 WorldActorGroups_Update sets
    uint8_t unk114[0xC];
    Vec4 destinations[6]; // 0x120, a group's point
    float unk180[6]; // 0x180
    int32_t groupId; // 0x198, its group's index, or -1
};
class WorldPathSegment;
// 160 bytes on the Xbox: an entity's block on a world 0x540 path, in the path's followers.
struct WorldPathFollower
{
    Entity* entity;                      // 0x00, its mind's entity
    struct WorldPath* path; // 0x04, the path
    WorldPathSegment* segment;          // 0x08, the segment the entity is on
    WorldPathSegment* lastFoundSegment; // 0x0C, the last segment 822D0820 found it on
    float distance;                     // 0x10, how far along the path it is, laps included
    float segmentFraction;              // 0x14, where along segment it is, 0 to 1
    int32_t keepsLevelWithPlayers;      // 0x18, set to work out levelPathBlend
    float levelPathBlend;               // 0x1C, 0.5; 822CFDB0's blend across the path
    float behindRange;                  // 0x20, 100
    float aheadRange;                   // 0x24
    float levelRange;                   // 0x28
    float levelBlend; // 0x2C, 0.5
    float pathBlend;  // 0x30, the blend across the path its points are taken at
    WorldPathFollower* overtaking;  // 0x34, the block its driving is overtaking
    WorldPathFollower* overtakenBy; // 0x38, and the one overtaking it
    int32_t passSide;               // 0x3C, the side to pass on, 1 or -1
    float aimHeight;     // 0x40, a height
    int32_t rank;        // 0x44, 1; its rank among the path's counted blocks
    int32_t lapCount;    // 0x48, its laps
    int32_t isOnPath;    // 0x4C, set when 822D0820 placed it
    int32_t hasStarted;  // 0x50, set once it has crossed the first point
    int32_t hasFinished; // 0x54, set once it has finished
    int32_t isRanked;    // 0x58, objective kind 1's start sets it; only these are ranked
    uint8_t unk5C[4];
    Vec4 aimPoint;                // 0x60, the point ahead it heads for
    Vec4 aimPointOnSegment;       // 0x70, aimPoint brought onto aimSegment's line
    float aimFraction;            // 0x80, 0.999; where along aimSegment aimPoint is
    float aimDistance;            // 0x84, 2.5; how far ahead aimPoint is kept
    WorldPathSegment* aimSegment; // 0x88, the segment aimPoint is on
    uint8_t unk8C[4];
    int32_t aimsByDistance; // 0x90, set to take aimPoint straight from the distance along the path
    uint8_t unk94[0xC];
};

inline Entity* Entity_FromNode(EntityNode* node)
{
    return reinterpret_cast<Entity*>(reinterpret_cast<uint8_t*>(node) - offsetof(Entity, node));
}
inline EntityAudioPoint* Entity_AudioPoints(Entity* entity)
{
    return reinterpret_cast<EntityAudioPoint*>(entity->soundSlots);
}
