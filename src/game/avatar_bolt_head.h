#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// What the wrench turns, or a combination lock: it passes its messages on to the objects registered with it. Its
// fields are its entity's boltHead (game/entity.h).

struct EntityAvatarBoltHeadParams : AvatarParams
{
    int32_t kind;             // 0x1C0, its kind: 0 turns, 1 is a combination lock
    uint8_t id;               // 0x1C4, its id
    char indicatorName[0x40]; // 0x1C5, its indicator
    uint8_t unk205[3];
    float waitTime;      // 0x208, how long it waits once turned
    uint8_t unk20C[4];
};
static_assert(offsetof(EntityAvatarBoltHeadParams, waitTime) == 0x208);
static_assert(sizeof(EntityAvatarBoltHeadParams) == 0x210);

struct WorldMessageBoltHeadLockOn;

const ObjectClass* EntityAvatarBoltHead_GetClass();                               // 0x8220CFF8
void EntityAvatarBoltHead_GetSize(ObjectSizes* sizes);                            // 0x823F8B28
int32_t EntityAvatarBoltHead_Init(Object* object, const ObjCreateParams* params); // 0x823F8B40
void InlineArray_Free_thunk_823F8BE0(Object* object);                             // 0x823F8BE0, its destroy step
void EntityAvatarBoltHead_Slot5(Entity* entity, GameWorld* world);                // 0x823F8BE8
void EntityAvatarBoltHead_HandleMessage(Object* object, void* message);           // 0x823F8DB0

void EntityAvatarBoltHead_UpdateRotate(Entity* entity);     // 0x823F94A0, turns it towards what was asked for
void EntityAvatarBoltHead_CheckCombination(Entity* entity); // 0x823F99A8, opens it once the reels show its number
// Tells who turns it where to stand, when it has a level element for that.
void EntityAvatarBoltHead_GetClass_callback_helper(const Entity* entity,
                                                   WorldMessageBoltHeadLockOn* message); // 0x823F9AC0
void EntityAvatarBoltHead_UpdateWindupSound(Entity* entity, uint32_t kind, float speed);  // 0x823F9FB0
void EntityAvatarBoltHead_ReleaseAttached(Entity* entity);     // 0x823FA088, has who turns it let go
void EntityAvatarBoltHead_UpdateLockedOnAnim(Entity* entity);  // 0x823FA198
