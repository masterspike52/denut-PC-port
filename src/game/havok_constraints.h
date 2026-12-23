#pragma once

#include "core/math.h"

class HavokReferencedObject;

// Makers of constraint instances between two rigid bodies, not added to a world yet. Pivots and axes are in each
// body's own space.

// 0x823449C0. The limits are pairs of low and high; the twist's reference in A is turned to the middle of its range.
HavokReferencedObject* Constraint_CreateRagdoll(void* bodyA, void* bodyB, const Vec4& pivotA, const Vec4& pivotB,
                                                const Vec4& twistA, const Vec4& twistB, const Vec4& planeA,
                                                const Vec4& planeB, float coneMin, float coneMax, float planeMin, float planeMax,
                                                float twistMin, float twistMax, float tau, float maxFrictionTorque);
HavokReferencedObject* Constraint_CreateRagdollLimits(void* bodyA, void* bodyB, const Vec4& twistA,
                                                      const Vec4& twistB, const Vec4& planeA, const Vec4& planeB,
                                                      float coneMin, float coneMax, float planeMin, float planeMax, float twistMin,
                                                      float twistMax, float tau); // 0x82344BD8
HavokReferencedObject* Constraint_CreateBallAndSocket(void* bodyA, void* bodyB, const Vec4& pivotA,
                                                      const Vec4& pivotB); // 0x82344DB8
HavokReferencedObject* Constraint_CreateMalleableBallAndSocket(void* bodyA, void* bodyB, const Vec4& pivotA,
                                                               const Vec4& pivotB); // 0x82344EB0
// Slides along the axis from min to max; with motor set, a position motor of that force holds it at 0.
HavokReferencedObject* Constraint_CreatePrismatic(void* bodyA, void* bodyB, const Vec4& pivotA, const Vec4& pivotB,
                                                  const Vec4& axisA, const Vec4& axisB, const Vec4& axisAPerp,
                                                  const Vec4& axisBPerp, float min, float max, float maxFrictionForce,
                                                  float force, int32_t motor); // 0x82345008
// Turns about the axis from min to max, its motor on and aimed at min.
HavokReferencedObject* Constraint_CreateMotorizedLimitedHinge(void* bodyA, void* bodyB, const Vec4& pivotA,
                                                              const Vec4& pivotB, const Vec4& axisA,
                                                              const Vec4& axisB, const Vec4& axisAPerp,
                                                              const Vec4& axisBPerp, float min, float max,
                                                              float force); // 0x823451E8
