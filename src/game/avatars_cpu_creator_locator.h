#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// Type 68, a place in the CPU level that wants a vehicle of a shape, which it shows see-through and then holds.
// Its fields are its entity's cpuGamePlayCreatorLocator (game/entity.h).

struct EntityAvatarCPUGamePlayCreatorLocatorParams : AvatarParams
{
    uint32_t challengeBits; // 0x1C0, its challenges' bits
    uint32_t iconTexture;        // 0x1C4
    AssetId blueprint;      // 0x1C8, the blueprint it wants
    int32_t levelShape;     // 0x1CC, its level shape
    float holdTime;         // 0x1D0, how long it has to hold the vehicle
};
static_assert(sizeof(EntityAvatarCPUGamePlayCreatorLocatorParams) == 0x1D4);

const ObjectClass* EntityAvatarCPUGamePlayCreatorLocator_GetClass();                               // 0x824021C8
void EntityAvatarCPUGamePlayCreatorLocator_GetSize(ObjectSizes* sizes);                            // 0x824021B0
int32_t EntityAvatarCPUGamePlayCreatorLocator_Init(Object* object, const ObjCreateParams* params); // 0x82402258
void EntityAvatarCPUGamePlayCreatorLocator_Step(Entity* entity, GameWorld* world);                // 0x824022C0
void EntityAvatarCPUGamePlayCreatorLocator_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82402448
void EntityAvatarCPUGamePlayCreatorLocator_HandleMessage(Object* object, void* message);           // 0x82402910
void EntityAvatarCPUGamePlayCreatorLocator_ToggleState(Entity* entity);                            // 0x82402F68
void EntityAvatarCPUGamePlayCreatorLocator_SetActive(Entity* entity, int32_t active);              // 0x82403050
void EntityAvatarCPUGamePlayCreatorLocator_ShowEffects(Entity* entity, int32_t value);                               // 0x824030D8
