#pragma once

#include <cstdint>

#include "game/entity.h"

// An entry of EntityAC8_460::hits, 8 bytes on the Xbox.
struct EntityAC8_460_Hit
{
    Entity* entity; // 0x00, the entity hit
    float time;     // 0x04, a time
};

// Makes the hit points for the entity's model, one per entry of kind 0 with flag 1; null when it has none.
EntityAC8_460* actorBody_Init_helper_823AA0C8(Entity* entity); // 0x823AA0C8
// Makes the hit points of the id active, where the model has them now, and gives them the two values.
void actorBody_util_823AA230(EntityAC8_460* points, Entity* entity, int16_t kind, uint16_t unk0E,
                             float scale); // 0x823AA230
// Lets go of a removed entity: off hits, or kept in deferredRemovals while defersRemovals is set.
void actorBody_HandleMessage_helper_823AA320(EntityAC8_460* points, void* object); // 0x823AA320
// Adds an entity to hits, unless it's the world's avatar or there already.
int32_t actorBody_util_823AA400(EntityAC8_460* points, const Entity* entity, void* object); // 0x823AA400
void actorBody_util_8227B290(EntityAC8* body, int16_t kind); // 0x8227B290, ends the points of the id
