#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/entity.h"

// The capsule a human or banjo body moves about with in the physics world, and what it carries with the wrench.

float Vector3_AngleBetween(const Vec4& a, const Vec4& b); // 0x82369A20, 0 when either is all but zero
// The axis the rotation turns about, flipped so that the turn is at most half a circle.
Vec4 Quat_GetShortestTurnAxis(const Vec4& rotation); // 0x8225AF30

// Makes the body's capsule, not in a world yet; a maxForce of 0 or less stands for 10000.
ActorCapsule* EntityBodyHuman_CreateCapsule(ActorBody* body, float height, float radius,
                                                                 float step, float maxForce, float angle, float decay,
                                                                 int32_t flag2, int32_t flag4); // 0x823422E0
// Makes its capsule, standing at the position, and adds it to the world.
void actorBody_CreateCapsuleRigidBody(GameWorld* world, ActorCapsule* physics,
                                      const Vec4* position); // 0x82342470
// Sets its force and which layer it collides as: 17 while collision is off, else 6 or 5.
void EntityBodyHuman_UpdateCollisionFilter(ActorCapsule* physics, void* capsule); // 0x823427F0
// Closes turn and offset on their targets.
void EntityBodyHuman_EaseCapsuleOffsetAndTurn(ActorCapsule* physics, float deltaTime); // 0x82342948
// Has the level's pushers push it, into its decayingPush; what LevelPushers_GetPushAtPoint gave.
int32_t EntityBodyHuman_AddPushersPush(ActorCapsule* physics, void* capsule); // 0x82342AC8
Vec4 EntityBodyHuman_GetCapsuleOffset(const ActorCapsule* physics); // 0x82342B90, its place turned with its entity
// Casts the capsule down onto a step on the way from from to to; where that puts it, stepped then set, or just to.
Vec4 EntityBodyHuman_FindStepUp(ActorCapsule* physics, int32_t* stepped, const Vec4& from,
                                                       const Vec4& to, const Vec4& rotation); // 0x82342D28
// Whether the shape's box, where it is and at the cast's end, stays inside the world's.
bool HavokWorld_ContainsLinearCast(const void* world, const void* shape, const Matrix44* transform,
                                                       const HavokLinearCastInput* input); // 0x823A9720

// Moves it by its velocity to where its entity is to stand, and just puts it there.
void EntityBodyHuman_DriveCapsuleTo(ActorCapsule* physics, float deltaTime, const Vec4& position,
                                                       const Vec4& rotation); // 0x82213438
void EntityBodyHuman_PlaceCapsuleAt(ActorCapsule* physics, float deltaTime, const Vec4& position,
                                                       const Vec4& rotation); // 0x82232820

// Where the entity holds the body: height over it and distance in front, or by the body's size without a distance.
Vec4 EntityBodyHuman_GetHoldPosition(const ActorWrenchCarry* carry, Entity* entity, void* held, float height,
                                   float distance); // 0x82343A30
// Finds the ground under what's held, a little towards the position, into the carry's ground.
void EntityBodyHuman_FindGroundUnderHeld(ActorCapsule* physics, ActorWrenchCarry* carry, const Vec4* position); // 0x82343B78
void HavokActionMouseSpring_SetTarget(HavokActionMouseSpring* spring, const Vec4* goal); // 0x82338BC8, wakes its body
// The upright rotation nearest the given one: one of the block grid's 24, turned about y.
void Quat_FindNearestUpright(Vec4* out, const Vec4* rotation); // 0x823678E8
void EntityBodyHuman_StepCarry(ActorCapsule* physics);    // 0x821D2990, a step of holding something
// Has what's held go to the position in the next step, turned by the angles unless they're null; rest keeps it low.
void EntityBodyHuman_SetCarryTarget(ActorCapsule* physics, const float* angles, bool rest,
                                const Vec4& position); // 0x82343188
void EntityBodyHuman_StartCarrying(ActorCapsule* physics); // 0x82343640, starts holding carry's body
void EntityBodyHuman_StopCarrying(ActorCapsule* physics);      // 0x82343030, lets go of it
