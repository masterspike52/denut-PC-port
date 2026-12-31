#pragma once

#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// Gives every player an achievement once an object of a type comes near. Its fields are its entity's
// achievementUnlocker (game/entity.h).

struct EntityAvatarAchievementUnlockerParams : AvatarParams
{
    char objectTypeName[0x40]; // 0x1C0, the object type's name
    int32_t achievement;       // 0x200, the achievement
    float reach;               // 0x204, how near along each axis
};
static_assert(sizeof(EntityAvatarAchievementUnlockerParams) == 0x208);

void EntityAvatarAchievementUnlocker_GetSize(ObjectSizes* sizes);                            // 0x823F1318
const ObjectClass* EntityAvatarAchievementUnlocker_GetClass();                               // 0x823F1330
int32_t EntityAvatarAchievementUnlocker_Init(Object* object, const ObjCreateParams* params); // 0x823F13C0
void EntityAvatarAchievementUnlocker_HandleMessage(Object* object, void* message);           // 0x823F1420
void EntityAvatarAchievementUnlocker_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823F1550
