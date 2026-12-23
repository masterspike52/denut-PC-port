#pragma once

#include "core/math.h"

struct Entity;
struct GruntbotConstraint;
struct VehicleBlock;

// Joins the two bodies where the entity is held, breakably when isBreakable is set, and has it move with the target.
void GruntbotConstraint_Create(GruntbotConstraint* constraint); // 0x8253CA00
// Takes the constraint out of the world, telling the entity it's held to, and stops its beam.
void GruntbotConstraint_Destroy(GruntbotConstraint* constraint); // 0x8253C6D0
// Holds the entity to the target at the point, with a beam; the target's answer to the message can name the block.
void entityAvatarProjectileRustbin_util(GruntbotConstraint* constraint, Entity* entity, Entity* holder, Entity* target,
                                        const Vec4* point, int32_t isBreakable, float breakThreshold, float endBreakThreshold,
                                        float thresholdTime); // 0x8253C540
// Lets go of what leaves the world, and follows its vehicle through a break-up or a merge.
void actorBody_util_8253C800(GruntbotConstraint* constraint, void* message); // 0x8253C800
// Whether nothing holds: its constraint broke or can't, or it waits to be made.
bool entityAvatarProjectileRustbin_util_8253C9B0(const GruntbotConstraint* constraint); // 0x8253C9B0
// The point in the vehicle's space, from the block or else its own place.
Vec4 entityAvatarProjectileRustbin_util_8253CC50(Entity* vehicle, const VehicleBlock* block,
                                                 const Vec4* point);       // 0x8253CC50
Vec4 entityStrategyGruntbotStealer_util(const GruntbotConstraint* constraint); // 0x8253CD80, localPoint in the world
