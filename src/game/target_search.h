#pragma once

#include <cstdint>

struct Entity;
struct InlineArray;
struct LevelShape;
struct TargetBox;
struct Vec4;

// The nearest box within radius of the entity, or of all with radius 0, that the tests let through; distance gets how
// far it is. kinds has a bit per kind, limit bounds its targetedByCount unless -1, type is its entity's tag, or 0.
TargetBox* TargetSearch_FindNearest(InlineArray* boxes, Entity* entity, float radius, float* distance,
                                     uint32_t kinds, uint32_t flags, int32_t team, int32_t limit,
                                     int32_t type); // 0x8239E058
// The box of kind 4 and type 197 nearest the point, however far; distance gets how far.
TargetBox* TargetSearch_FindTapOnTargetNear(Entity* entity, const Vec4* point, float* distance,
                                                          int32_t team); // 0x8239E140
// The same for the boxes whose middle is inside the shape and not inside excluded, which may be null.
TargetBox* TargetSearch_FindNearestInShape(Entity* entity, const LevelShape* shape, const LevelShape* excluded,
                                            float radius, float* distance, uint32_t kinds, uint32_t flags, int32_t team,
                                            int32_t limit, int32_t type); // 0x8239E2F0
// The box within radius of the position nearest to the direction, no more than angle off it; found gets the angle.
TargetBox* TargetSearch_FindNearestToDirection(Entity* entity, const Vec4* position, const Vec4* direction,
                                                     float radius, float angle, float* found, uint32_t kinds,
                                                     uint32_t flags, int32_t team); // 0x8239E208
void TargetSearch_ConsiderAll(const InlineArray* boxes, void* context); // 0x8239ECC8, over the world's list
int32_t TargetSearch_IsCandidate(Entity* entity, TargetBox* box, uint32_t kinds,
                                                      uint32_t flags, int32_t team, int32_t unk2, int32_t limit,
                                                      int32_t type); // 0x8239E478
// The tests the flags pick: each of them, and a hidden or busy box, turns the box down.
int32_t TargetSearch_PassesFlagTests(const Entity* entity, const TargetBox* box, uint32_t flags,
                                                    int32_t team, int32_t unk2); // 0x8239E538
// The last tests: flag 0x20 asks g_isReachableHook for a way to it, 0x80 turns down one in another type's shape.
int32_t TargetSearch_PassesReachTests(Entity* entity, const TargetBox* box,
                                                      uint32_t flags); // 0x8239E6F0
