#pragma once

#include "game/avatar.h"

// EntityAvatarActorGenerator, type 14: makes actors, one after the other. Its params, message handler and steps are
// in avatars_showdown_town.h, whose police spawner goes on from it.

const ObjectClass* EntityAvatarActorGenerator_GetClass();                                   // 0x822EE178
void EntityAvatarActorGenerator_GetSize(ObjectSizes* sizes);                                // 0x822EE160
int32_t EntityAvatarActorGenerator_Init(Object* object, const ObjCreateParams* params);     // 0x822EE208
void EntityAvatarActorGenerator_Destroy(Object* object);                                    // 0x822EE3A0
