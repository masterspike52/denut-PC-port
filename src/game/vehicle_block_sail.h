#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

// VehicleBlockSail: a wing that pushes the way it faces, its vanes turned by servos.

struct VehicleBlockSailParams : VehicleBlockParams
{
    float fullPush;               // 0x3C0, the block's
    uint8_t thrusterEntry[0x4C];      // 0x3C4, likewise; the block sets its last field
    BlockSoundRecord sounds[3]; // 0x410, its sounds
};
static_assert(sizeof(VehicleBlockSailParams) == 0x4D0);

// A sail, 1616 bytes on the Xbox.
struct VehicleBlockSail : VehicleBlock
{
    alignas(16) Vec4 forceOffset;     // 0x480
    Vec4 localDirection;         // 0x490, the way it pushes, on the block
    float fullPush;              // 0x4A0, how hard
    float pushShare;             // 0x4A4, how much of that it was last asked for
    alignas(16) Vec4 forcePoint; // 0x4B0, Vehicle_RequestBlockForce's outs: where it pushes
    Vec4 pointForce;             // 0x4C0, a force there
    Vec4 bodyForce;              // 0x4D0, a force on the whole vehicle
    Vec4 torque;                 // 0x4E0, a torque
    VehicleThrusterEntry thrusterEntry;  // 0x4F0, what it adds to the vehicle's physics
    BlockSoundHandle* pushSoundHandle;       // 0x53C, while it pushes
    BlockSoundRecord pushSound;              // 0x540
    BlockSoundHandle* secondPushSoundHandle; // 0x580, likewise
    BlockSoundRecord secondPushSound;        // 0x584
    BlockSoundHandle* servoSoundHandle;      // 0x5C4, while its servos turn
    BlockSoundRecord servoSound;             // 0x5C8
    int16_t vaneBones[4];                      // 0x60C, its vanes' bones, of roles 79, 80, 81 and 72, 255 for none
    float vaneDirections[4];                   // 0x614, the way each last set off, by its sign
    float vaneDelays[4];                       // 0x624, how long until each does
    float vaneAngles[4];                       // 0x634, their angles
    float fuel;                                // 0x644, the fuel it holds
    float vaneSpeed;                           // 0x648, how fast they turn, smoothed
    int32_t pushesVertically;                  // 0x64C, set while it pushes up or down the vehicle
};

const ObjectClass* VehicleBlockSail_GetClass();                               // 0x8261A268
void VehicleBlockSail_GetSize(ObjectSizes* sizes);                            // 0x8261A250
int32_t VehicleBlockSail_Init(Object* object, const ObjCreateParams* params); // 0x8261A318
void VehicleBlockSail_HandleMessage(Object* object, void* message);           // 0x8261A490
int32_t VehicleBlockSail_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags);              // 0x8261A4E8
void VehicleBlockSail_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261A5E8
void VehicleBlockSail_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x8261A6A0
void VehicleBlockSail_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt);         // 0x8261AAE0
void VehicleBlockSail_AddShapes(VehicleBlock* block, Entity* vehicle);                  // 0x8261AEE0
// The way it pushes, on the block; 0 when it faces back, where that's turned round.
int32_t VehicleBlockSail_GetPushDirection(VehicleBlockSail* block, Vec4* direction); // 0x8261B090
void VehicleBlockSail_StopSounds(VehicleBlockSail* block, Entity* vehicle);                      // 0x8261B1E8
void VehicleBlockSail_UpdateServoYawProp(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                         Vec4* position); // 0x8261B280
