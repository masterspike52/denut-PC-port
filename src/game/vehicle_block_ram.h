#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

// VehicleBlockRam: hits harder once its vehicle is quick enough, and may push away what it touches.

struct VehicleBlockRamParams : VehicleBlockParams
{
    char onDamageTypeName[0x40]; // 0x3C0, the damage type its hits have while on
    int32_t usesSpeed;           // 0x400, the block's
    float onSpeed;               // 0x404, the speed that turns it on, in miles an hour
    float mostFastTime;          // 0x408, the block's
    float unk40C;                // 0x40C, and its unk49C
    BlockSoundRecord offSound; // 0x410, the sound as it goes off
    BlockSoundRecord onSound;  // 0x450, and on
    AssetId effects[6];          // 0x490, its effects
    float effectInterval;        // 0x4A8 to 0x4B0, the block's
    int32_t pushesAway;          // 0x4AC
    float pushStrength;          // 0x4B0
    float pushTilt;              // 0x4B4, the push's tilt in degrees
    float pushInterval;          // 0x4B8, the block's
};
static_assert(sizeof(VehicleBlockRamParams) == 0x4BC);

// A ram, 1424 bytes on the Xbox.
struct VehicleBlockRam : VehicleBlock
{
    int32_t usesSpeed;    // 0x480, set, it turns on by its speed
    float onSpeed;        // 0x484, that speed
    int32_t isOn;         // 0x48C, whether it's on
    int32_t wasOn;        // 0x490, and was a step before
    float fastTime;       // 0x494, how long it has been quick enough
    float mostFastTime;   // 0x498, the most of that
    float unk49C;         // 0x49C
    int32_t onDamageType; // 0x4A0, the damage type of its hits while on
    BlockSoundHandle* offSoundHandle; // 0x4A4
    BlockSoundHandle* onSoundHandle;  // 0x4A8
    BlockSoundRecord offSound;        // 0x4AC
    BlockSoundRecord onSound;         // 0x4EC
    AssetId weakHitEffect;       // 0x52C, the effect of a weak hit
    AssetId strongHitEffect;     // 0x530, and of a strong one
    AssetId unk534;              // 0x534
    AssetId surfaceEffect;       // 0x538, those on some surfaces
    AssetId secondSurfaceEffect; // 0x53C
    AssetId thirdSurfaceEffect;  // 0x540
    float effectInterval;        // 0x544, how long until either shows again
    float hitEffectDelay;        // 0x548, the time left of that for a hit's
    float surfaceEffectDelay;    // 0x54C, and for a surface's
    float pushInterval;          // 0x550
    float pushDelay;             // 0x554, the time left since it pushed
    int32_t pushesAway;          // 0x558, set, it pushes away what it touches
    float pushStrength;          // 0x55C, how hard
    float pushTilt;              // 0x560, the push's tilt about its x
    void* pushedBody;            // 0x564, the body to push, this step
    Vec4 pushDirection;          // 0x570, the push's direction
    Vec4 pushPoint;              // 0x580, and point
};

const ObjectClass* VehicleBlockRam_GetClass();                               // 0x82617560
void VehicleBlockRam_GetSize(ObjectSizes* sizes);                            // 0x82617548
int32_t VehicleBlockRam_Init(Object* object, const ObjCreateParams* params); // 0x82617608
void VehicleBlockRam_HandleMessage(Object* object, void* message);           // 0x82617818
int32_t VehicleBlockRam_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                              uint32_t* shift, uint32_t flags);              // 0x82617D20
void VehicleBlockRam_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82617DF0
void VehicleBlockRam_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82617E60
void VehicleBlockRam_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt);         // 0x826181C0
// Shows a hit's effects at the ram, by the surface hit and how hard.
void VehicleBlockRam_SpawnHitEffects(VehicleBlock* block, const Entity* vehicle, int32_t surface,
                                              float strength); // 0x826185E8
