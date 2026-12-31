#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

// The seats, vehicleBlockSeat, type 275, and the vehicleBlockEjectorSeat gadget that throws out who's in them.

struct VehicleBlockSeatParams : VehicleBlockParams
{
    uint32_t ejectCue;  // 0x3C0, the cue as it throws its rider out
    float unk3C4;
    float ejectSoundTime;    // 0x3C8, how long that plays
    float unk3CC;            // 0x3CC, the block's unk33C
    int32_t keepsRiderFromDrowning;          // 0x3D0, set, it takes flag 0x20
    int32_t isPassengerSeat; // 0x3D4, set, it's one for a passenger
    int32_t modelValues[8]; // 0x3D8, its model values from 0 on
    int32_t takenModelValue;       // 0x3F8, two model values that are 1 while somebody's in it, -1 for none
    int32_t secondTakenModelValue; // 0x3FC
    int32_t emptyModelValue;       // 0x400, and two that are 1 while nobody is
    int32_t secondEmptyModelValue; // 0x404
    uint32_t leaveCue;             // 0x408, the cue as its rider leaves
    uint32_t enterCue;             // 0x40C, and as one gets in
};
static_assert(sizeof(VehicleBlockSeatParams) == 0x410);

// A seat, 1232 bytes on the Xbox.
struct VehicleBlockSeat : VehicleSeat
{
    int32_t swingBone;             // 0x480, its bone of role 79, 255 for none
    uint32_t leaveCue;             // 0x484, its params'
    uint32_t enterCue;             // 0x488, likewise
    int32_t soundSlot;             // 0x48C, those sounds' slot
    uint32_t ejectCue;             // 0x490, its params'
    float unk494;                  // 0x494, their unk3C4
    float ejectSoundTime;          // 0x498, its params'
    float timeLeft;                // 0x49C, the time left of either below
    int32_t isEjecting;            // 0x4A0, set while it's about to throw its rider out
    int32_t ejectSoundPlays;       // 0x4A4, set while that sound plays
    int32_t ejectSoundSlot;        // 0x4A8, its slot
    int32_t isPassengerSeat;       // 0x4AC, its params'
    int32_t takenModelValue;       // 0x4B8 to 0x4C4, its params'
    int32_t secondTakenModelValue; // 0x4BC
    int32_t emptyModelValue;       // 0x4C0
    int32_t secondEmptyModelValue; // 0x4C4
};

struct VehicleBlockEjectorSeatParams : VehicleBlockParams
{
    float minWait;                        // 0x3C0, the least time it waits before it goes off by itself
    float maxWait;                        // 0x3C4, and the most
    float rechargeTime;                   // 0x3C8, how long it recharges
    BlockSoundRecord waitSound;         // 0x3CC, its sound as that wait starts
    BlockSoundRecord ejectSound;        // 0x40C, as it goes off
    BlockSoundRecord rechargeSounds[3]; // 0x44C, and as it's a third, two thirds and all recharged
};
static_assert(sizeof(VehicleBlockEjectorSeatParams) == 0x50C);

// An ejector seat, 1520 bytes on the Xbox.
struct VehicleBlockEjectorSeat : VehicleBlock
{
    Profile* player;                             // 0x480, the player its vehicle was then
    float minWait;                               // 0x484, its params'
    float maxWait;                               // 0x488, likewise
    float waitLeft;                              // 0x48C, the time until it goes off by itself
    float rechargeTime;                          // 0x490, its params'
    float rechargeLeft;                          // 0x494, what's left of its recharge
    BlockSoundHandle* waitSoundHandle;         // 0x498
    BlockSoundRecord waitSound;                // 0x49C
    BlockSoundHandle* ejectSoundHandle;        // 0x4DC
    BlockSoundRecord ejectSound;               // 0x4E0
    BlockSoundHandle* rechargeSoundHandles[3]; // 0x520
    BlockSoundRecord rechargeSounds[3];        // 0x52C
};

const ObjectClass* VehicleBlockSeat_GetClass();                                // 0x8261B328
void vehicleBlockSeat_InitClass(VehicleBlockTable* table);                     // 0x8261B370
void vehicleBlockSeat_GetSize(ObjectSizes* sizes);                             // 0x8261B310
int32_t vehicleBlockSeat_Init(Object* object, const ObjCreateParams* params);  // 0x8261B430
void vehicleBlockSeat_HandleMessage(Object* object, void* message);            // 0x821BFCE0
int32_t vehicleBlockSeat_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags);               // 0x8261B618
void vehicleBlockSeat_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261B668
void vehicleBlockSeat_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82242368
void vehicleBlockSeat_SecondUpdate(VehicleBlock* block, Entity* vehicle,
                                                  float dt); // 0x82242670
void vehicleBlockSeat_AddShapes(VehicleBlock* block, Entity* vehicle);            // 0x8261B738
void vehicleBlockSeat_OnDriverEntered(VehicleBlock* block, Entity* vehicle);            // 0x8261B830
void vehicleBlockSeat_OnDriverLeft(VehicleBlock* block, Entity* vehicle);            // 0x8261B8C8
void vehicleBlockSeat_AddToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists); // 0x8261B7E8
void vehicleBlockSeat_ShowTaken(VehicleBlock* block, int32_t taken); // 0x8261BCC0, its model's change with a rider
// The first getting in, or the last getting out.
void vehicleBlockSeat_ShowRiderChange(VehicleBlock* block, int32_t in); // 0x8261BA20

const ObjectClass* VehicleBlockEjectorSeat_GetClass();                                // 0x8260B7F8
void vehicleBlockEjectorSeat_InitClass(VehicleBlockTable* table);                     // 0x8260B840
void vehicleBlockEjectorSeat_GetSize(ObjectSizes* sizes);                             // 0x8260B7E0
int32_t vehicleBlockEjectorSeat_Init(Object* object, const ObjCreateParams* params);  // 0x8260B8F8
int32_t vehicleBlockEjectorSeat_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                                int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8260B9B8
void vehicleBlockEjectorSeat_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                               GameWorld* world);                    // 0x8260BA88
void vehicleBlockEjectorSeat_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x8260BB40
void vehicleBlockEjectorSeat_Refill(VehicleBlock* block,
                                                         Entity* vehicle); // 0x8260BF68
void vehicleBlockEjectorSeat_Fire(VehicleBlock* block, Entity* vehicle,
                                                         int32_t index); // 0x8260BF80
void vehicleBlockEjectorSeat_StopFire(VehicleBlock* block, Entity* vehicle,
                                                         int32_t index); // 0x8260C028
int32_t vehicleBlockEjectorSeat_CanFire(VehicleBlock* block,
                                                            Entity* vehicle); // 0x8260C038
void vehicleBlockEjectorSeat_SetRechargeSliders(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                                Vec4* position);              // 0x8260C070
void vehicleBlockEjectorSeat_Eject(Entity* vehicle, VehicleBlockEjectorSeat* block); // 0x8260C128, sets it off
