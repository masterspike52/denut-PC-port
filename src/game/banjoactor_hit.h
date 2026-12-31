#pragma once

#include <cstdint>

#include "core/math.h"

struct Array;
struct CollisionContact;
struct Entity;
struct ActorBody;
struct ActorHitReactions;
struct EntityAnimEntry;

// Being hit, for a body of the banjo classes: hits from messages and from what its entity touches.

// What a banjo body has been hit with, 144 bytes on the Xbox.
struct ActorHit // 0x823CD070
{
    Vec4 position;  // 0x00, the message's point
    Vec4 normal;    // 0x10, the hits' normals averaged
    Vec4 impulse;   // 0x20, the message's direction
    Vec4 direction; // 0x30, a step of 1 the way it was hit from
    Entity* hitter;   // 0x40, the attacker, three times
    Entity* attacker; // 0x44
    Entity* blamedEntity;    // 0x48
    uint8_t unk4C[4];
    int32_t knocksDown;         // 0x50
    int32_t tellsAttacker; // 0x54, 1
    int32_t damageRow;     // 0x58, the attacker's ActorBody::attackDamageRow
    float damageScale;     // 0x5C, 1
    uint8_t surface;       // 0x60, the surface
    uint8_t unk61[0xF];
    uint8_t attackKind; // 0x70, the attack's type
    uint8_t hitBone;    // 0x71, the first hit's bone
    uint8_t unk72[2];
    int32_t unk74;              // 0x74, 2 for an attack of type 2, else 1
    int32_t countsKnockDown;    // 0x78, set, a knock-down by it counts in ActorBody::knockDownsInARow
    int32_t alwaysHits;         // 0x7C, set, it hits a vehicle's rider or a player's actor either way
    int32_t throwsTarget;       // 0x80, set when the attack throws one that nothing holds up
    int32_t tellsListenersOnly; // 0x84, set, only the world's listeners are told of it
    int32_t isThrowContact;     // 0x88, set for a contact whose flags have bit 4
    const Array* hits; // 0x8C, the hits
};
struct ActorHitResult // 12 bytes
{
    float damage;        // 0x00
    int32_t tookEffect;  // 0x04
    int32_t isKnockDown; // 0x08
};

// Takes the hit and tells the world of it; out gives what it did, and hit's attackKind the kind it came to.
void banjoactorBody_TakeHit(ActorBody* body, ActorHit* hit, ActorHitResult* out);       // 0x823CD070
void banjoactorBody_ShowHit(ActorBody* body, const ActorHit* hit, const ActorHitResult* out); // 0x823CD328
// Hits it with the hardest of what its entity touches.
void banjoactorBody_CheckContactHits(ActorBody* body);                                                      // 0x82230428
void banjoactorBody_TakeContactHit(ActorBody* body, const CollisionContact* contact, int32_t kind); // 0x823CCF40
int32_t banjoactorBody_FindAttackReaction(ActorBody* body, const ActorHit* hit); // 0x823CD630, the hit's kind
void banjoactorBody_AdjustHitKind(ActorBody* body, ActorHit* hit);          // 0x823CD540
float banjoactorBody_GetHitDamage(const ActorBody* body, const ActorHit* hit);  // 0x823CDEE8, its damage

// The kinds: 1 throws it, 2 knocks it down, 4 staggers it and 5 freezes it.
void banjoactorBody_ThrowByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out);      // 0x823CDA60
void banjoactorBody_KnockDownByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out); // 0x823CDCE0
void banjoactorBody_StaggerByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out); // 0x823CD8C0
void banjoactorBody_FreezeByHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out); // 0x823CD6F8
void banjoactorBody_FallFromHit(ActorBody* body, const ActorHit* hit, ActorHitResult* out,
                                     int32_t taken);                               // 0x823CDDC8
void banjoactorBody_EnterStaggeredState(ActorBody* body, float angle, int16_t bone);  // 0x823CD980
void banjoactorBody_EnterFrozenState(ActorBody* body, int32_t state);                     // 0x823CD7F8, freezes it
int32_t banjoactorBody_StartKnockDown(ActorBody* body, const Vec4* velocity, float scale); // 0x8227B7F8

// The particles of being hit: down picks those of a knock-down, unhurt the ones for no damage.
void banjoactorBody_RunHitCallouts(ActorBody* body, const Entity* other, const Vec4* point, uint32_t down,
                            int32_t unhurt); // 0x8227AF38
void Entity_RunCalloutsScaled(Entity* entity, int32_t id, const Vec4* position, float scale); // 0x823A56C0
// How far from facing it the way points, a small angle one way or the other becoming 45 degrees.
float Entity_GetHitAngle(Entity* entity, const Vec4* way); // 0x8227B5F0
void banjoactorBody_TurnToAttacker(ActorBody* body, const Entity* other); // 0x8227B6C8, turns it to the one that hit it
// The animation for being knocked over by a hit from the angle at the bone.
const EntityAnimEntry* banjoactorBody_FindHitAnimation(ActorBody* body, float angle, int16_t bone,
                                    const ActorHitReactions* settings); // 0x8227BA68
