#pragma once

#include <cstdint>

struct ActorState;
struct Entity;
struct ActorBody;
struct ObjectClass;
struct Vec4;

const ObjectClass* EntityStateDizzy_GetClass();     // 0x82457750
const ObjectClass* EntityStateFlipped_GetClass();   // 0x8245FCD8
const ObjectClass* EntityStateFlyback_GetClass();   // 0x82460E50
const ObjectClass* EntityStateFrozen_GetClass();    // 0x82461A78
const ObjectClass* EntityStateGetUp_GetClass();     // 0x82462070
const ObjectClass* EntityStateHit_GetClass();       // 0x82462798
const ObjectClass* EntityStateHitFreeze_GetClass(); // 0x82462B90
const ObjectClass* EntityStateKnockDown_GetClass(); // 0x82467C68

// Back to standing once it's over, unless its drone's action gives a state itself.
void actorState_ReturnToStand(ActorState* state, ActorBody* body); // 0x823A2978
// Counts a state among those holding its buddy, which takes the animation's name when given.
void banjoactorBody_HoldBuddy(ActorBody* body, uint8_t hidesForCarry, const char* name); // 0x823CC410
// The particles of being hit on the surface.
void Entity_RunBodyImpactCallout(Entity* entity, uint8_t surface, const Vec4* position,
                                        const Vec4* direction); // 0x823A3D18
