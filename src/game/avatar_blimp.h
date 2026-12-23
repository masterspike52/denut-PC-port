#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// A blimp, which floats at the end of a rope. Its fields are its entity's blimp (game/entity.h).

struct EntityAvatarBlimpParams : AvatarParams
{
    float ropeAttachPoint[3]; // 0x1C0, where its rope is held, in its own space
    AssetId ropeParams;       // 0x1CC, the rope's params
    uint8_t unk1D0[4];
    float ropeLength;    // 0x1D4, the rope's length
};
static_assert(offsetof(EntityAvatarBlimpParams, ropeLength) == 0x1D4);
static_assert(sizeof(EntityAvatarBlimpParams) == 0x1D8);

const ObjectClass* EntityAvatarBlimp_GetClass();                               // 0x823F8420
void EntityAvatarBlimp_GetSize(ObjectSizes* sizes);
int32_t EntityAvatarBlimp_Init(Object* object, const ObjCreateParams* params); // 0x823F84B0
void EntityAvatarBlimp_Destroy(Object* object);                                // 0x823F8618
void EntityAvatarBlimp_Slot6(Entity* entity, GameWorld* world);                // 0x823F8688
void EntityAvatarBlimp_HandleMessage(Object* object, void* message);           // 0x823F86E0
void EntityAvatarBlimp_GetClass_callback_helper(Entity* entity);               // 0x823F8848, makes its rope
