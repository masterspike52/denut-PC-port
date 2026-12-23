#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/entity.h"

struct Array;
struct CollisionContact;

// What an actor's two steps do for its body in the physics world: the ground and walls it touches, where that puts
// it, its attacks, and the Spec-O-Spy's own actions.

void actor_shared(const CollisionContact* contact, CastHit* hit); // 0x822316E0, the contact as a hit
void actor_util(GruntbotConstraint* constraint); // 0x821E4B28, one step: tightens it, makes it again, moves its beam

// Sorts a capsule's contacts into its body's contacts: the floor, a wall and a ceiling.
void actor_Slot5_helper(EntityAC8_6F8* physics); // 0x8222F088
// Likewise for an actor whose own body is its body: only a floor. The Xbox returns 1.
void actor_Slot5_helper_82239F40(EntityAC8* body); // 0x82239F40

// Puts the entity where its capsule has got to, or with bodyFlags bit 2 the capsule where its entity is.
void actor_Slot6_helper_82212D80(EntityAC8_6F8* physics); // 0x82212D80
// Shows what the wrench holds: the beam's end and the outline.
void actor_Slot6_helper_82202588(EntityAC8_6F8* physics); // 0x82202588

// A step of its model's hit points, and of the entities they have hit.
void actor_Slot6_helper_82256720(Entity* entity, EntityAC8_460* points); // 0x82256720
// Casts each active point from where it was to where the model has it now and hits what's between.
void actor_Slot6_helper_823AA478(Entity* entity, EntityAC8_460* points); // 0x823AA478
// Tells the target and the entity of the hit; part gets what broke off the target. The Xbox's r8 and r9 are unused.
int32_t actor_Slot6_helper_8227B340(Entity* entity, Entity* target, void** part, const Vec4* point, const Array* hits,
                                    int16_t kind); // 0x8227B340, 0: go on to what else was hit

// A step of an actor whose own body is its body.
void actor_Slot6_helper(EntityAC8* body);          // 0x821E5050
void actor_Slot6_helper_821E4CF0(EntityAC8* body); // 0x821E4CF0, its stabilisers, or it sleeps
void actor_Slot6_helper_821E51F8(EntityAC8* body); // 0x821E51F8, hands its Spec-O-Spy action its controls
void actor_Slot6_helper_821E45E0(EntityAC8* body); // 0x821E45E0, looks ahead for what to steer off
// Whether the hit is in front of it and nearer than its target, which has to be further from the hit than a setting.
bool actor_Slot6_helper_82279C10(const EntityAC8* body, const CastHit* hit); // 0x82279C10
// How far the push would turn it from the way it faces, by the push's length and a setting.
float actor_Slot6_helper_82279DB8(const EntityAC8* body, const Vec4* push); // 0x82279DB8
float actor_Slot6_helper_82279F98(const EntityAC8* body); // 0x82279F98, its radius, or its parent's when larger
