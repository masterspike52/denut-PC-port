#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// Type 120, starts a current in the level's water the first time it gets wet. Its fields are its entity's
// waterDetector (game/entity.h).

struct EntityAvatarWaterDetectorParams : AvatarParams
{
    float currentStrength; // 0x1C0, the current's strength
    float currentRadius;   // 0x1C4, its radius
    float currentTime;     // 0x1C8, and its length of time
};
static_assert(sizeof(EntityAvatarWaterDetectorParams) == 0x1CC);

const ObjectClass* EntityAvatarWaterDetector_GetClass();                               // 0x8242F948
void EntityAvatarWaterDetector_GetSize(ObjectSizes* sizes);                            // 0x8242F930
int32_t EntityAvatarWaterDetector_Init(Object* object, const ObjCreateParams* params); // 0x8242F9D8
void EntityAvatarWaterDetector_Slot5(Entity* entity, GameWorld* world);                // 0x8242FA18
void EntityAvatarWaterDetector_HandleMessage(Object* object, void* message);           // 0x8242FB30
