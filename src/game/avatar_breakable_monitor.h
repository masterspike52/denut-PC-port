#pragma once

#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// Lists the parts of a body that have left a region, and answers whether that's still too few. Its fields are its
// entity's breakableMonitor (game/entity.h).

struct EntityAvatarBreakableMonitorParams : AvatarParams
{
    uint32_t bodyAsset;        // 0x1C0, the asset the body it watches came from
    int32_t requiredPartCount; // 0x1C4, how many of that one's parts have to leave the region
    uint32_t regionId;         // 0x1C8, the region's id
};
static_assert(sizeof(EntityAvatarBreakableMonitorParams) == 0x1CC);

void EntityAvatarBreakableMonitor_GetSize(ObjectSizes* sizes);                            // 0x823FA310
const ObjectClass* EntityAvatarBreakableMonitor_GetClass();                               // 0x823FA328
int32_t EntityAvatarBreakableMonitor_Init(Object* object, const ObjCreateParams* params); // 0x823FA3B8
void EntityAvatarBreakableMonitor_Destroy(Object* object);                                // 0x823FA468
void EntityAvatarBreakableMonitor_HandleMessage(Object* object, void* message);           // 0x823FA4D8
void EntityAvatarBreakableMonitor_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823FA650

// Its tracker's callbacks, for a part that comes into the region and one that's gone: part is really its body.
void EntityAvatarBreakableMonitor_RemoveFromList(Entity* entity, Entity* part); // 0x823FA8B8
void EntityAvatarBreakableMonitor_AddToList(Entity* entity, Entity* part);      // 0x823FA8F0
