#pragma once

#include <cstdint>

#include "core/math.h"

struct Entity;
struct ActorBody;
struct ActorVelocityHistory;

// Drops the front of the actor's drone action queue; the last one frees the queue and tells the world's 0x89C list.
void Entity_PopDroneAction(Entity* entity); // 0x8227CE90
// Lower (8227B060) or raise (8227B178) the six invulnerableCounts while the mask's first bit is set.
void actorBody_RemoveInvulnerability(ActorBody* block, uint32_t mask); // 0x8227B060
void actorBody_AddInvulnerability(ActorBody* block, uint32_t mask); // 0x8227B178
// The average of the ring's last count vectors, fewer before it has wrapped; w is 0.
Vec4 VelocityHistory_GetAverage(const ActorVelocityHistory* ring, int32_t count); // 0x8227C4F0
// Moves the entity's block off its path onto the new one, which may be null.
struct ActorMind;
struct WorldPath;
void actorMind_SetPath(ActorMind* actor, WorldPath* path); // 0x8227E2C0
struct WorldPathFollower;                                      // 0x822D0A58
void WorldPathFollower_Init(WorldPathFollower* block, Entity* key, WorldPath* path); // 0x822D0A58
