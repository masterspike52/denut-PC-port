#pragma once

#include <cstdint>

#include "core/math.h"

struct Entity;
struct EntityAC8;
struct EntityAC8_4D0;

// Drops the front of the actor's drone action queue; the last one frees the queue and tells the world's 0x89C list.
void Common_util_8227CE90(Entity* entity); // 0x8227CE90
// Lower (8227B060) or raise (8227B178) the six invulnerableCounts while the mask's first bit is set.
void Common_util_8227B060(EntityAC8* block, uint32_t mask); // 0x8227B060
void Common_util_8227B178(EntityAC8* block, uint32_t mask); // 0x8227B178
// The average of the ring's last count vectors, fewer before it has wrapped; w is 0.
Vec4 Common_util_8227C4F0(const EntityAC8_4D0* ring, int32_t count); // 0x8227C4F0
// Moves the entity's block off its path onto the new one, which may be null.
struct Entity_AC4;
struct WorldPath;
void Common_util_8227E2C0(Entity_AC4* actor, WorldPath* path); // 0x8227E2C0
struct WorldPathFollower;                                      // 0x822D0A58
void Common_util_helper_822D0A58(WorldPathFollower* block, Entity* key, WorldPath* path); // 0x822D0A58
