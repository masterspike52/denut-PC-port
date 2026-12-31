#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/garage_update.h"
#include "game/objects.h"
#include "game/vehicle_editor.h"

// The pit stop, which owns the garage (challenges.h) and steps it. Its field is its entity's pitStop
// (game/entity.h).

struct EntityAvatarPitStopParams : AvatarParams
{
    ChallengesParams garageParams;     // 0x1C0, its garage's
    VehicleEditorParams editorParams; // 0x23C, and its editors'
};
static_assert(offsetof(EntityAvatarPitStopParams, editorParams) == 0x23C);
static_assert(sizeof(EntityAvatarPitStopParams) == 0x26C);

const ObjectClass* EntityAvatarPitStop_GetClass();                               // 0x8240CDD0
void EntityAvatarPitStop_GetSize(ObjectSizes* sizes);                            // 0x8240CDB8
int32_t EntityAvatarPitStop_Init(Object* object, const ObjCreateParams* params); // 0x8240CE60
void EntityAvatarPitStop_Destroy(Object* object);                                // 0x8240CF18
void EntityAvatarPitStop_Step(Entity* entity, GameWorld* world);                // 0x8240CF58
void EntityAvatarPitStop_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8240CFA8
void EntityAvatarPitStop_HandleMessage(Object* object, void* message);           // 0x8240CFF8
