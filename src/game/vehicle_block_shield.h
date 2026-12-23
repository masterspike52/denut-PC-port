#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

struct Profile;

// vehicleBlockEnergyShield: takes the vehicle's damage off its own charge until that's gone.

struct VehicleBlockEnergyShieldParams : VehicleBlockParams
{
    float fullCharge;            // 0x3C0, its charge
    Entity_1390_Record hitSound; // 0x3C4, the sound as it's hit
    float spinRate;              // 0x404, how many turns a second its bone goes to
    float spinUpTime;            // 0x408, the time to get there
    float spinDownTime;          // 0x40C, and back to rest
    int32_t passesFlaggedDamage; // 0x410, set, damage with flag 1 passes it by
};
static_assert(sizeof(VehicleBlockEnergyShieldParams) == 0x414);

// An energy shield, 1264 bytes on the Xbox.
struct VehicleBlockEnergyShield : VehicleBlock
{
    Profile* player;             // 0x480, its vehicle's player
    float charge;                // 0x484, the charge left
    float fullCharge;            // 0x488, the whole of it
    int32_t passesFlaggedDamage; // 0x48C
    float topSpinSpeed;          // 0x490, the bone's most speed
    float spinAcceleration;      // 0x494, how fast it gets there
    float spinDeceleration;      // 0x498, and back to rest
    int16_t spinBone;            // 0x49C, the bone that turns, or 255
    float spinAngle;             // 0x4A0, its angle
    float spinSpeed;             // 0x4A4, its speed
    float spinTimeLeft;          // 0x4A8, how long it still turns for
    Entity_1390_Handle* hitSoundHandle; // 0x4AC
    Entity_1390_Record hitSound;        // 0x4B0
};

const ObjectClass* vehicleBlockEnergyShield_GetClass();                               // 0x8260C270
void vehicleBlockEnergyShield_InitClass(VehicleBlockTable* table);                    // 0x8260C2B8
void vehicleBlockEnergyShield_GetSize(ObjectSizes* sizes);                            // 0x8260C258
int32_t vehicleBlockEnergyShield_Init(Object* object, const ObjCreateParams* params); // 0x8260C370
void vehicleBlockEnergyShield_HandleMessage(Object* object, void* message);           // 0x8260C578
int32_t vehicleBlockEnergyShield_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                                 int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8260C5D8
void vehicleBlockEnergyShield_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                                GameWorld* world);                    // 0x8260C710
void vehicleBlockEnergyShield_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x8260C7F0
void vehicleBlockEnergyShield_InitClass_callback_8260CB98(VehicleBlock* block, Entity* vehicle,
                                                          int32_t* pair); // 0x8260CB98, slot 20
void vehicleBlockEnergyShield_InitClass_callback_8260CBB8(VehicleBlock* block, Entity* vehicle,
                                                          int32_t* pair); // 0x8260CBB8, slot 21
void vehicleBlockEnergyShield_InitClass_callback_8260CBE8(VehicleBlock* block,
                                                          Entity* vehicle);        // 0x8260CBE8, slot 23
void vehicleBlockEnergyShield_RestoreCharge(VehicleBlock* block, Entity* vehicle); // 0x8260CC08, slot 17
// Has the vehicle's energy shield block take the damage.
void vehicleBlockEnergyShield_AbsorbDamage(VehicleBlock* shield, Entity* vehicle, float damage,
                                           int32_t damageFlags); // 0x8260CCA8
// Lights the vehicle's shield effect up by the damage, making it when there is none.
void vehicleBlockEnergyShield_util(Entity* vehicle, GameWorld* world, float damage); // 0x825E9128
