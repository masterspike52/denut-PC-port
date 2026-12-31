#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/vehicle_block_class.h"

// vehicleBlockSpecospy: launches a small flyer the driver steers.

struct VehicleBlockSpecospyParams : VehicleBlockParams
{
    AssetId flyerAsset; // 0x3C0, the flyer
    AssetId cue;        // 0x3C4, its sound
};
static_assert(sizeof(VehicleBlockSpecospyParams) == 0x3C8);

// A Spec-O-Spy's block, 1200 bytes on the Xbox.
struct VehicleBlockSpecospy : VehicleBlock
{
    Entity* flyer;        // 0x480, its flyer, made in its first step
    AssetId flyerAsset;   // 0x484
    int32_t state;        // 0x488, 0 ready, 1 its flyer is off, 3 an EMP has the vehicle
    int32_t stateChanged; // 0x48C, set as that changes
    AssetId cue;          // 0x490
    int32_t soundSlot;    // 0x494, the sound slot it plays in, -1 for none
    float unk498;         // 0x498
    float unk49C;         // 0x49C
    int32_t buttonIsHeld; // 0x4A0, set while its button is held
    HavokReferencedObject* phantom; // 0x4A4, a sphere phantom kept where the block is
};

const ObjectClass* VehicleBlockSpecospy_GetClass();                                // 0x8261D9C0
void vehicleBlockSpecospy_InitClass(VehicleBlockTable* table);                     // 0x8261DA08
void vehicleBlockSpecospy_GetSize(ObjectSizes* sizes);                             // 0x8261D9A8
int32_t vehicleBlockSpecospy_Init(Object* object, const ObjCreateParams* params);  // 0x8261DAC0
void vehicleBlockSpecospy_Destroy(Object* object);                                 // 0x8261DBD0
void vehicleBlockSpecospy_HandleMessage(Object* object, void* message);            // 0x8261DC10
int32_t vehicleBlockSpecospy_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                   uint32_t* shift, uint32_t flags);               // 0x8261DC98
void vehicleBlockSpecospy_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261DCE0
void vehicleBlockSpecospy_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x8261DD50
void vehicleBlockSpecospy_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt); // 0x8261DE58
void vehicleBlockSpecospy_OnDriverLeft(VehicleBlock* block, Entity* vehicle);          // 0x8261E010
void vehicleBlockSpecospy_Fire(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261E060
void vehicleBlockSpecospy_StopFire(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261E170
void vehicleBlockSpecospy_EndFlight(VehicleBlockSpecospy* block, Entity* vehicle); // 0x8261E180, ends its flight
void vehicleBlockSpecospy_UpdateFlight(VehicleBlockSpecospy* block, Entity* vehicle); // 0x8261E268
void vehicleBlockSpecospy_StartSound(VehicleBlockSpecospy* block);         // 0x8261E468
void vehicleBlockSpecospy_UpdateSoundSliders(VehicleBlockSpecospy* block, const Vec4* position,
                                             const Vec4* velocity); // 0x8261E530
