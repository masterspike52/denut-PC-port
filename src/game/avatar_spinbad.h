#pragma once

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// A body that pushes and spins itself at the nearest object of type 36. It has only the avatar's params; its fields
// are its entity's spinbad (game/entity.h).

const ObjectClass* EntityAvatarSpinbad_GetClass(); // 0x8242B078, its size step is MultiRef_callback_82443B20
int32_t EntityAvatarSpinbad_Init(Object* object, const ObjCreateParams* params); // 0x8242B108
void EntityAvatarSpinbad_Destroy(Object* object);                                // 0x8242B3C8
void EntityAvatarSpinbad_Slot5(Entity* entity, GameWorld* world);                // 0x8242B418
void EntityAvatarSpinbad_Slot6(Entity* entity, GameWorld* world);                // 0x8242B500
void EntityAvatarSpinbad_HandleMessage(Object* object, void* message);           // 0x8242B750
