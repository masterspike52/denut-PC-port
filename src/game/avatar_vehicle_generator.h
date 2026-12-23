#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// Makes vehicles, with drivers or without, at the elements of its chain. Its fields are its entity's
// vehicleGenerator (game/entity.h).

struct EntityAvatarVehicleGeneratorParams : AvatarParams
{
    int32_t maxVehicles;    // 0x1C0, the most vehicles at once
    float firstDelay;       // 0x1C4, the time to the first
    float spawnInterval;    // 0x1C8, and between two
    float spawnSpeed;       // 0x1CC, the speed they get
    int32_t spawnsObject;   // 0x1D0, set when vehicleAsset is an object's asset instead of a blueprint
    AssetId vehicleAsset;   // 0x1D4, the vehicle
    AssetId driverAsset;    // 0x1D8, its driver
    AssetId driverStrategy; // 0x1DC, what the driver gets
    float unk1E0[4];        // 0x1E0
};
static_assert(sizeof(EntityAvatarVehicleGeneratorParams) == 0x1F0);

const ObjectClass* EntityAvatarVehicleGenerator_GetClass();                               // 0x8242EFE0
void EntityAvatarVehicleGenerator_GetSize(ObjectSizes* sizes);                            // 0x8242EFC8
int32_t EntityAvatarVehicleGenerator_Init(Object* object, const ObjCreateParams* params); // 0x8242F070
void EntityAvatarVehicleGenerator_Destroy(Object* object);                                // 0x8242F108
void EntityAvatarVehicleGenerator_Slot5(Entity* entity, GameWorld* world);                // 0x8242F110
void EntityAvatarVehicleGenerator_HandleMessage(Object* object, void* message);           // 0x8242F778
