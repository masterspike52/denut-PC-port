#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/entity.h"

struct Array;
struct CollisionContact;

// What an actor's two steps do for its body in the physics world: the ground and walls it touches, where that puts
// it, its attacks, and the Spec-O-Spy's own actions.

void CollisionContact_ToCastHit(const CollisionContact* contact, CastHit* hit); // 0x822316E0, the contact as a hit
void GruntbotConstraint_Step(GruntbotConstraint* constraint); // 0x821E4B28, one step: tightens it, makes it again, moves its beam

// Sorts a capsule's contacts into its body's contacts: the floor, a wall and a ceiling.
void actorBody_SortCapsuleContacts(ActorCapsule* physics); // 0x8222F088
// Likewise for an actor whose own body is its body: only a floor. The Xbox returns 1.
void actorBody_UpdateFloorContact(ActorBody* body); // 0x82239F40

// Puts the entity where its capsule has got to, or with bodyFlags bit 2 the capsule where its entity is.
void actorBody_SyncWithCapsule(ActorCapsule* physics); // 0x82212D80
// Shows what the wrench holds: the beam's end and the outline.
void actorBody_UpdateCarryEffects(ActorCapsule* physics); // 0x82202588

// A step of its model's hit points, and of the entities they have hit.
void actorBody_UpdateAttackPoints(Entity* entity, ActorAttackPoints* points); // 0x82256720
// Casts each active point from where it was to where the model has it now and hits what's between.
void actorBody_SweepAttackPoints(Entity* entity, ActorAttackPoints* points); // 0x823AA478
// Tells the target and the entity of the hit; part gets what broke off the target. The Xbox's r8 and r9 are unused.
int32_t actorBody_DeliverAttackPointHit(Entity* entity, Entity* target, void** part, const Vec4* point, const Array* hits,
                                    int16_t kind); // 0x8227B340, 0: go on to what else was hit

// A step of an actor whose own body is its body.
void actorBody_StepMover(ActorBody* body);          // 0x821E5050
void actorBody_UpdateStabilisers(ActorBody* body); // 0x821E4CF0, its stabilisers, or it sleeps
void actorBody_UpdateSpecospyAction(ActorBody* body); // 0x821E51F8, hands its Spec-O-Spy action its controls
void actorBody_UpdateAvoidance(ActorBody* body); // 0x821E45E0, looks ahead for what to steer off
// Whether the hit is in front of it and nearer than its target, which has to be further from the hit than a setting.
bool actorBody_HasToSteerOffHit(const ActorBody* body, const CastHit* hit); // 0x82279C10
// How far the push would turn it from the way it faces, by the push's length and a setting.
float actorBody_GetAvoidanceTurn(const ActorBody* body, const Vec4* push); // 0x82279DB8
float actorBody_GetAvoidanceRadius(const ActorBody* body); // 0x82279F98, its radius, or its parent's when larger
