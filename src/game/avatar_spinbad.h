#pragma once

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// A body that pushes and spins itself at the nearest object of type 36. It has only the avatar's params; its fields
// are its entity's spinbad (game/entity.h).

const ObjectClass* EntityAvatarSpinbad_GetClass(); // 0x8242B078, its size step is avatarSubclass_GetSize
int32_t EntityAvatarSpinbad_Init(Object* object, const ObjCreateParams* params); // 0x8242B108
void EntityAvatarSpinbad_Destroy(Object* object);                                // 0x8242B3C8
void EntityAvatarSpinbad_Step(Entity* entity, GameWorld* world);                // 0x8242B418
void EntityAvatarSpinbad_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242B500
void EntityAvatarSpinbad_HandleMessage(Object* object, void* message);           // 0x8242B750
