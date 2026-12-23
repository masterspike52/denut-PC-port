#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// A crate of vehicle parts, which unlocks a block set once it's taken in. Its fields are its entity's
// componentCrate (game/entity.h).

struct EntityAvatarComponentCrateParams : AvatarParams
{
    uint32_t unk1C0;           // 0x1C0
    char unlockFlagName[0x40]; // 0x1C4, the name of the flag of what it unlocks
    AssetId hologramTexture;   // 0x204, the texture of the hologram over it, 0 for none
};
static_assert(offsetof(EntityAvatarComponentCrateParams, hologramTexture) == 0x204);
static_assert(sizeof(EntityAvatarComponentCrateParams) == 0x208);

const ObjectClass* EntityAvatarComponentCrate_GetClass();                               // 0x8220B8B0
void EntityAvatarComponentCrate_GetSize(ObjectSizes* sizes);                            // 0x823FF0F0
int32_t EntityAvatarComponentCrate_Init(Object* object, const ObjCreateParams* params); // 0x823FF108
void EntityAvatarComponentCrate_Slot5(Entity* entity, GameWorld* world);                // 0x823FF268
void EntityAvatarComponentCrate_HandleMessage(Object* object, void* message);           // 0x823FF3C8
