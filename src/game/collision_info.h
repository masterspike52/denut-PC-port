#pragma once

#include <cstdint>
#include <vector>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/recursive_lock.h"
#include "game/worlds.h"

struct Effect;
struct Entity;
struct GameWorld;

// One of an entity's three impact sound slots; 64 bytes on the Xbox.
struct CollisionImpactSound
{
    AudioEmitterHandle impactEmitter;  // 0x00, the impact's own sound
    AudioEmitterHandle surfaceEmitter; // 0x0C, the surface's
    AudioEmitterHandle objectEmitter;  // 0x18, one the object played itself
    int32_t soundEntry;                // 0x24, its g_physicsSounds entry, -1 when free
    float impulse;                     // 0x28, the impulse; nonzero while it counts in g_impactSoundCount
    uint8_t unk2C[4];
    Vec4 localPoint; // 0x30, where it was hit, in its body's space
};

// One of an entity's three scrape sound slots; 44 bytes on the Xbox.
struct CollisionScrapeSound
{
    AudioEmitterHandle scrapeEmitter;  // 0x00, the scrape's own sound
    AudioEmitterHandle surfaceEmitter; // 0x0C, the surface's
    int32_t soundEntry;                // 0x18, its g_physicsSounds entry, -1 when free
    float holdTime;                    // 0x1C, how long it goes on without a contact
    float speed;                       // 0x20, the "scrape_speed", 0 to 1
    uint8_t surface;                   // 0x24, the surface, a "surface_sfx" row
    uint8_t unk25[3];
    int32_t isCounted; // 0x28, set while it counts in g_scrapeSoundCount
};

// An entity's rolling sound; 88 bytes on the Xbox.
struct CollisionRollSound
{
    AudioEmitterHandle rollEmitter;    // 0x00, the roll's own sound
    AudioEmitterHandle surfaceEmitter; // 0x0C, the surface's
    uint8_t surface;                   // 0x18, the surface, a "surface_sfx" row
    uint8_t unk19[3];
    float holdTime;       // 0x1C, how long it goes on without a contact
    int32_t contactSteps; // 0x20, how many steps it has had one, up to 4
    int32_t isPlaying;    // 0x24, set while it plays
    int32_t soundEntry;   // 0x28, its g_physicsSounds entry, -1 when free
    uint8_t unk2C[4];
    Vec4 groundSpin; // 0x30, the angular velocity of what it rolls on
    Vec4 unk40;      // 0x40
    float amount;    // 0x50, the "roll_speed" or "vehicle_creak_amount", 0 to 100
    int32_t isCreak; // 0x54, set when it's a creak in place of a roll
};

// An entity's sounds in water: splashes, spray and the wake its speed makes; 124 bytes on the Xbox.
struct CollisionSoundState
{
    float wetness;             // 0x00, 1 while in water, then runs down
    int32_t wasInWater;        // 0x04, whether it was in water last step
    float lastSubmergedVolume; // 0x08, the water state's submergedVolume last step
    float entrySplash;         // 0x0C, 20 times how long it was out of the water when it went in
    float splashSizes[3];      // 0x10, each splash's size, running down
    AudioEmitterHandle splashEmitters[3]; // 0x1C, the splashes
    int32_t areSplashesPlaying[3];        // 0x40, set while each plays
    int32_t growingSplash; // 0x4C, the splash that can still grow, or -1
    float splashGrowTime;  // 0x50, for how long
    float sprayAmount;     // 0x54, the "water_spray_amount", 0 to 1
    AudioEmitterHandle sprayEmitter; // 0x58, the spray
    int32_t isSprayPlaying;          // 0x64, set while it plays
    float engineSpeed;               // 0x68, the "water_engine_speed", smoothed; -1 to take the next one as it is
    AudioEmitterHandle wakeEmitter;  // 0x6C, the wake
    int32_t isWakePlaying;           // 0x78, set while it plays
};

// The sound half of a collision info, at its 0x2C; 100 bytes on the Xbox.
struct CollisionSounds
{
    CollisionImpactSound* impacts;          // 0x00, 3 of them
    CollisionScrapeSound* scrapes;          // 0x04, 3 of them
    CollisionRollSound* roll;               // 0x08
    CollisionSoundState* water;             // 0x0C
    AudioEmitterHandle constantEmitter;     // 0x10, its entry's loopCue, played all along
    AudioEmitterHandle objectImpactEmitter; // 0x1C, the sound the object played for its last impact
    int32_t objectPlayedImpact;             // 0x28, set when it did
    int32_t slotCount;        // 0x2C, how many impact, scrape and splash slots it uses
    int32_t maySound;         // 0x30, set while it may sound
    int32_t soundEntry;       // 0x34, its g_physicsSounds entry; -1 none, -2 "findbymsg"
    int32_t secondSoundEntry; // 0x38, the entry that entry's boxSoundName names, or -1
    AudioEmitterHandle objectSlideEmitter; // 0x3C, the sound the object plays while it slides
    int32_t scrapeCount;                   // 0x48, how many scrapes play
    int32_t silenceCount;                  // 0x4C, a count replay event 59 raises
    int32_t holdCount;             // 0x50, set: only impacts not flagged 1 sound
    int32_t playsWithoutSlots; // 0x54, set: impacts play without a slot
    float silentTime;          // 0x58, 0.8 once attached: silent until it runs out
    float unk5C;               // 0x5C
    float timeOutOfWater;      // 0x60, how long it has been out of the water
};

// One of an entity's ten impact effect slots; 32 bytes on the Xbox.
struct CollisionImpactEffect
{
    Vec4 localPoint;     // 0x00, where it is in its body's space
    Effect* ownEffect;   // 0x10, each counts in g_impactEffectCount; this one is for the entity's own surface
    Effect* otherEffect; // 0x14, for the other's
    uint8_t unk18[8];
};

// One of an entity's five scrape effect slots; 48 bytes on the Xbox.
struct CollisionScrapeEffect
{
    Vec4 localPoint;      // 0x00, where it is in its body's space
    int32_t isUsed;       // 0x10, set while the slot is in use
    float slideTime;      // 0x14, how long the contact has slid
    Effect* ownEffect;    // 0x18, for the entity's own surface; each counts in g_scrapeEffectCount
    Effect* otherEffect;  // 0x1C, for the other's
    uint8_t ownSurface;   // 0x20, the entity's surface, a "surface_fx" row
    uint8_t otherSurface; // 0x21, the other's
    uint8_t unk22[2];
    int32_t isFast; // 0x24, set when it slides fast
    uint8_t unk28[8];
};

// 44 bytes on the Xbox.
struct CollisionRollEffect
{
    Vec4 localPoint; // 0x00, where it is in its body's space
    Vec4 localAxis;  // 0x10, and its axis
    Effect* effect;  // 0x20
    int32_t isUsed;  // 0x24, set while it's in use
    float timeLeft;  // 0x28, the time left
};

struct VolumetricDecalSet;

// The splash state at a collision effects' 0x20; 24 bytes on the Xbox.
struct CollisionSplashState
{
    int32_t wasInWater;               // 0x00, whether it was in water last step
    int32_t wasUnder;                 // 0x04, likewise, but not while less than 0.5 under
    int32_t hasSplashed;              // 0x08, set once it has splashed
    float nextSplashTime;             // 0x0C, the time from which it may again
    VolumetricDecalSet* rippleDecals; // 0x10, the world's type 1 decal entry, looked up once
    float splashDelay;                // 0x14, nothing splashes until this runs out
};

// A point CollisionSplashState_SplashAlongBoxEdges tests against a box's edges; 32 bytes on the Xbox.
struct CollisionSplashPoint
{
    uint16_t unk00;
    uint16_t flags; // 0x02, flags; it counts only with 2 and 8
    float radius;   // 0x04, its radius
    uint8_t unk08[8];
    Vec4 position; // 0x10, its position
};

// The effect half of a collision info, at its 0x90; 56 bytes on the Xbox.
struct CollisionEffects
{
    CollisionImpactEffect* impacts; // 0x00, 10 of them
    CollisionScrapeEffect* scrapes; // 0x04, 5 of them
    CollisionRollEffect* roll;      // 0x08
    int32_t impactSlotCount; // 0x0C, the impact slots in use, 1 to 10 by the body's size
    int32_t scrapeSlotCount; // 0x10, the scrape slots in use, 2 to 5
    int32_t holdCount;       // 0x14, a count replay event 59 and some of the body's states raise
    float settleTime;        // 0x18, Entity_AreCollisionEffectsHeld holds the entity still while it's above 0
    int32_t mayPlay;         // 0x1C, LevelPusher_SplashWater only makes a splash while set
    CollisionSplashState splashes; // 0x20
};

// A collision info's contact; 208 bytes on the Xbox.
struct CollisionContact
{
    Vec4 point;         // 0x00, the point
    Vec4 normal;        // 0x10, the normal, toward the entity
    Vec4 velocity;      // 0x20, the entity's velocity then
    Vec4 otherVelocity; // 0x30, the impulse
    Vec4 triangle[3]; // 0x40, with flag 0x20 the corners of the other body's mesh triangle it's on
    Vec4 otherLocalPoint; // 0x70, the point in the other body's space, as RopeEndStickyBall_TakeHold takes it
    Vec4 localPoint;      // 0x80, and in the entity's own
    void* body;   // 0x90, the body whose listener made it
    void* otherEntity;    // 0x94, the other entity
    void* otherBody;      // 0x98, the other body
    uint32_t flags;       // 0x9C, flags; 0x40 with a contact id in damageRow
    float impulse;        // 0xA0, the impulse along the normal
    float approachSpeed;  // 0xA4, likewise
    uint32_t otherPart;   // 0xA8, the other body's part
    uint32_t part;        // 0xAC, the body's shape table entry for shapeKey: the address of that part's object, or 0
    int32_t damageRow;    // 0xB0, -2 for none
    float damageScale;    // 0xB4
    uint8_t otherSurface; // 0xB8
    uint8_t unkB9[3];
    int32_t otherSurfaceFlags; // 0xBC
    int32_t otherShapeKey;     // 0xC0, the part of the other body a rope's end holds it by
    int32_t shapeKey;              // 0xC4, the shape key
    struct CollisionInfo* otherInfo; // 0xC8, the other entity's collision info
    uint8_t unkCC[4];
};

// What a collision info keeps alongside each contact; 12 bytes on the Xbox.
struct CollisionContactRecord
{
    uint32_t flags;      // 0x00, the contact's flags; a record without 0x40 can be reused once there are 32 contacts
    float approachSpeed; // 0x04, the contact's
    void* otherEntity;   // 0x08, likewise
};

// A collision listener's record of a new contact, 96 bytes on the Xbox.
struct ListenerImpactRecord
{
    Vec4 point;             // 0x00, the point
    Vec4 normal;            // 0x10, the normal, toward the listener's body
    Vec4 otherVelocity;     // 0x20, the other body's velocity there
    Vec4 velocity;          // 0x30, and the listener's body's
    void* otherBody;        // 0x40, the other body
    float approachSpeed;    // 0x44, how fast they met along the normal
    float restitution;      // 0x48, the point's restitution byte over 128
    uint32_t shapeKey;      // 0x4C, the shape key on the listener's body, -1 for none
    uint32_t otherShapeKey; // 0x50, and on the other's
    uint8_t unk54[0xC];
};
// And of one that goes on, 80 bytes.
struct ListenerContactRecord
{
    Vec4 point;             // 0x00
    Vec4 normal;            // 0x10
    Vec4 otherVelocity;     // 0x20
    Vec4 velocity;          // 0x30
    void* otherBody;        // 0x40, the other body
    uint32_t shapeKey;      // 0x44, the shape key on the listener's body, -1 for none
    uint32_t otherShapeKey; // 0x48, and on the other's
    uint8_t unk4C[4];
};

struct HavokContactPointAddedEvent;
class HavokCollisionListener // hkpCollisionListener, what an entity's or a world's collision listeners implement
{
public:
    virtual void contactPointAddedCallback(HavokContactPointAddedEvent* event) = 0;
    virtual void contactPointConfirmedCallback(void* event) = 0; // a HavokContactPointConfirmedEvent
    virtual void contactPointRemovedCallback(void* event) = 0; // a HavokContactPointRemovedEvent
    virtual void contactProcessCallback(void* event) = 0; // a HavokContactProcessEvent
};

// The Havok collision listener a collision info adds to its body; 400 bytes on the Xbox. The main thread writes
// mainImpacts, mainContacts and mainPending; job worker 5 writes workerImpacts, workerContacts and workerPending.
class CollisionInfoListener final : public HavokCollisionListener // 0x82110924
{
public:
    CollisionInfoListener(int32_t takesEveryContact, Entity* pushedEntity); // 0x822A54C8, CollisionInfoListener_Ctor
    ~CollisionInfoListener();
    void contactPointAddedCallback(HavokContactPointAddedEvent* event) override; // 0x822A56C8
    void contactPointConfirmedCallback(void* event) override;                        // 0x822A5D20
    void contactPointRemovedCallback(void* event) override;                        // 0x822A5C58
    void contactProcessCallback(void* event) override;                        // 0x822A6108
    void Destroy(int32_t flags); // 0x822A55F8, deletes it with flag 1

    InlineArray workerImpacts;  // 0x04, ListenerRecord96s
    InlineArray mainImpacts;    // 0x18, likewise
    InlineArray workerContacts; // 0x2C, ListenerRecord80s
    InlineArray mainContacts;   // 0x40, likewise
    ListenerImpactRecord workerPending;   // 0x60, a point just added; moving slowly sets isWorkerPendingConfirmed
    uint8_t isWorkerPendingConfirmed; // 0xC0
    ListenerImpactRecord mainPending;     // 0xD0, likewise, with isMainPendingConfirmed
    uint8_t isMainPendingConfirmed;   // 0x130
    void* rejected;                   // 0x134, a body or entity whose contact points it rejects
    std::vector<void*> moreRejected; // 0x138, more of them
    uint8_t scalesMass;          // 0x150, set while the wrench holds the body
    float inverseMassScale;      // 0x154, 10 then, else 1
    float otherInverseMassScale; // 0x158, 1
    uint8_t hasPushedEntity;     // 0x15C, set when pushedEntity is
    Entity* pushedEntity;        // 0x160, an entity the body pushes as if it weighed a hundredth as much
    RecursiveLock lock; // 0x164
    float minSpeed;            // 0x174, 0.2: how fast bodies must meet for a confirmed point to be taken
    int32_t pointCount;        // 0x178, how many points it has
    int32_t fixedPointCount;   // 0x17C, how many of them with bodies that can't move
    int32_t takesEveryContact; // 0x180, set, contactProcessCallback takes every contact each time
};

// An entity's collision sounds and effects, at its 0x380; 0x10C bytes on the Xbox.
struct CollisionInfo
{
    InlineArray contacts;            // 0x00, CollisionContacts
    InlineArray records;             // 0x14, a CollisionContactRecord per contact
    CollisionInfoListener* listener; // 0x28
    CollisionSounds sounds;          // 0x2C
    CollisionEffects effects;        // 0x90
    int32_t effectRow;    // 0xC8, its entry in the world's 0xEA0 table; -3 "findbymsg"
    float damageScale;    // 0xCC
    Vec4 angularVelocity; // 0xD0, its body's angular velocity
    Vec4 position;        // 0xE0, its position
    Vec4 rotation;        // 0xF0, and rotation
    uint8_t surface; // 0x100, its g_physicsSounds entry's surfaceType
    uint8_t unk101[3];
    uint32_t surfaceFlags; // 0x104, and its surfaceFlags
    uint32_t flags;        // 0x108, flags: 1 sounds, 2 effects, 0x10 the sound has a second entry
};

constexpr int32_t kCollisionSoundFindByMessage = -2;
constexpr int32_t kCollisionEffectFindByMessage = -3;

void CollisionInfo_Init(CollisionInfo* info, const char* sound, const char* effect, float damageScale,
                        GameWorld* world); // 0x822A0BC0
void CollisionInfo_Free(CollisionInfo* info);       // 0x822A0D78
// Clears its contacts and, given the body, drops its listener; then resets its sounds and effects.
void CollisionInfo_DetachFromBody(CollisionInfo* info, void* body, GameWorld* world); // 0x822A1008
// Drops the contacts with the other body, all of them when it's null or the entity's own.
void CollisionInfo_RemoveContactsWith(CollisionInfo* info, void* other, void* body);            // 0x822A1108
void CollisionInfoListener_RemoveRecordsForBody(CollisionInfoListener* listener, void* body); // 0x822A2038
void CollisionSounds_Reset(CollisionSounds* sounds);                              // 0x82211560
void CollisionEffects_RemoveAll(CollisionEffects* effects, GameWorld* world); // 0x822A26A0
int32_t vehicleBlock_FindIndexByName(const char* name);                        // 0x82350998
int32_t PhysicsSound_FindBoxSound(int32_t index);                               // 0x82350A20
// The name's index in the world's 0xEA0 table of 64-byte names, or -1.
int32_t CollisionDamageTable_FindRow(const void* const* table, const char* name); // 0x82384E78
float CollisionDamageTable_GetDamage(const void* const* table, int32_t row, int32_t column, float speed,
                            float scale); // 0x82385140

// Splashes and ripples where the points meet the box's bottom edges; the Xbox's r6 and r8 to r10 are unused.
void CollisionSplashState_SplashAlongBoxEdges(CollisionSplashState* target, const CollisionSplashPoint* points, int32_t count,
                                     GameWorld* world, float scale, const Vec4& origin, const Vec4& rotation,
                                     const Vec4& force, const Vec4& low, const Vec4& high); // 0x822A4320
// Two splash effects near the point along the edge; the Xbox's r3 and r4 are unused.
void World_SpawnEdgeSplash(GameWorld* world, float radius, float strength,
                                            const Vec4& point, const Vec4& edge, const Vec4& force,
                                            const Vec4& direction); // 0x822A4FD8
// A ripple decal near the point; the Xbox's r4 and r5 are unused.
void CollisionSplashState_AddRipple(CollisionSplashState* target, GameWorld* world, float radius,
                                            float strength, const Vec4& point); // 0x822A5238
// Splashes about the point by the force; the Xbox takes the entity's 0x430 before the scale.
void Entity_SplashAtPoint(Entity* entity, float scale, const Vec4& point, const Vec4& force); // 0x821EC8D0
CollisionInfo* Entity_GetBodyCollisionInfo(Entity* entity, void* body); // 0x82226410
// The entry in the world's 0xEA0 table of the collision info, or of the body's when it's null.
int32_t Entity_GetDamageRow(Entity* entity, void* body, void* part, const CollisionInfo* info); // 0x822A0A30
CollisionContact* Entity_AddContact(Entity* entity, void* body, CollisionContactRecord** record); // 0x822A0910
// Tells the entity the other touched its body, or records the contact; the part is what broke off at the key.
CollisionContact* Entity_RecordContact(Entity* entity, void* body, uint32_t shapeEntry, Entity* other,
                                      void* otherBody, const Vec4* point, const Vec4* normal, int32_t key,
                                      const Vec4* impulse, int32_t contactId, uint32_t flags, void** part,
                                      float damageScale); // 0x823A8A30
bool Entity_RecordContactAtShapeKey(Entity* entity, void* body, Entity* other, void* otherBody, const Vec4* point,
                          const Vec4* normal, const Vec4* impulse, int32_t key, int32_t contactId, uint32_t flags,
                          void** part); // 0x823A89A0
