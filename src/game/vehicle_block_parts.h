#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"

class EffectInstance;
struct Effect;

// The block classes with little of their own: VehicleBlockAmmo, type 311, VehicleBlockArmour, VehicleBlockAutopilot,
// VehicleBlockConnector, 308, VehicleBlockFuel, 310, VehicleBlockRemoteControl and VehicleBlockSpoiler.

struct VehicleBlockAmmoParams : VehicleBlockParams // a fuel block's too
{
    float startAmount; // 0x3C0, the block's keptAmount
    float capacity;    // 0x3C4, its capacity
    float unk3C8;      // 0x3C8, and its unk488
};
static_assert(sizeof(VehicleBlockAmmoParams) == 0x3CC);

// Ammo, 1168 bytes on the Xbox.
struct VehicleBlockAmmo : VehicleBlock
{
    float capacity;         // 0x480, the most it holds
    float keptAmount;       // 0x484, what it held as it left a vehicle
    float unk488;           // 0x488
    int32_t replenishShows; // 0x48C, whether its "replenish" effects show
};

// Fuel, 1200 bytes on the Xbox.
struct VehicleBlockFuel : VehicleBlockAmmo
{
    Effect* capsuleEffects[3];           // 0x490, its "fuelCapsule" effects
    EffectInstance* capsuleInstances[3]; // 0x49C, and what those run
};

struct VehicleBlockArmourParams : VehicleBlockParams
{
    int32_t unk3C0;
};
static_assert(sizeof(VehicleBlockArmourParams) == 0x3C4);

struct VehicleBlockSpoilerParams : VehicleBlockParams
{
    float unk3C0; // 0x3C0, the block's unk480
};
static_assert(sizeof(VehicleBlockSpoilerParams) == 0x3C4);

// A spoiler, 1168 bytes on the Xbox.
struct VehicleBlockSpoiler : VehicleBlock
{
    float unk480; // 0x480
};

const ObjectClass* VehicleBlockAmmo_GetClass(); // 0x825FF8F0
void VehicleBlockAmmo_GetSize(ObjectSizes* sizes); // 0x825FF8D8
int32_t VehicleBlockAmmo_GetClass_callback_825FF998(Object* object, const ObjCreateParams* params); // 0x825FF998, Init
int32_t VehicleBlockAmmo_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                         int32_t rotation, uint32_t* shift, uint32_t flags); // 0x825FF9C0
void VehicleBlockAmmo_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                        GameWorld* world); // 0x825FFA40
void UsesStr_replenish_8225B428(VehicleBlock* block, Entity* vehicle, float dt); // 0x8225B428, its slot 7
void VehicleBlockAmmo_callback(VehicleBlock* block, Entity* vehicle); // 0x8260DEB8, slot 17, fuel's too

const ObjectClass* VehicleBlockArmour_GetClass(); // 0x82600750
void VehicleBlockArmour_GetSize(ObjectSizes* sizes); // 0x82600738
int32_t VehicleBlockArmour_GetClass_callback_826007F0(Object* object, const ObjCreateParams* params); // 0x826007F0
void VehicleBlockArmour_HandleMessage(Object* object, void* message); // 0x82600930

const ObjectClass* VehicleBlockAutopilot_GetClass(); // 0x82600EA8
const ObjectClass* VehicleBlockConnector_GetClass(); // 0x82607990

const ObjectClass* VehicleBlockFuel_GetClass(); // 0x8260DB50
int32_t VehicleBlockFuel_Init(Object* object, const ObjCreateParams* params); // 0x8260DBF8
void VehicleBlockFuel_HandleMessage(Object* object, void* message); // 0x8260DCC8
int32_t VehicleBlockFuel_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                         int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8260DDC8
void VehicleBlockFuel_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                        GameWorld* world); // 0x8260DE48
void UsesStr_replenish(VehicleBlock* block, Entity* vehicle, float dt); // 0x82234468, its slot 7

const ObjectClass* VehicleBlockRemoteControl_GetClass(); // 0x82618A18
int32_t VehicleBlockRemoteControl_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                        int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82618AC0
void VehicleBlockRemoteControl_Slot6(VehicleBlock* block, Entity* vehicle,
                                     GameWorld* world); // 0x82618AF8

const ObjectClass* VehicleBlockSpoiler_GetClass(); // 0x8261E798
void VehicleBlockSpoiler_GetSize(ObjectSizes* sizes); // 0x8261E780
int32_t VehicleBlockSpoiler_Init(Object* object, const ObjCreateParams* params); // 0x8261E838
