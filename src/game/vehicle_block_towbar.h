#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

class GravityGunBeam;
struct RopeEnd;

// A magnet at the edge of the vehicle that joins with another vehicle's towbar.

struct VehicleBlockTowbarParams : VehicleBlockParams
{
    int32_t magnetTurn;             // 0x3C0, the kBlockTurns entry the magnet faces by
    float magnetReach;              // 0x3C4, how far it reaches
    float magnetRadius;             // 0x3C8, and its radius
    BlockSoundRecord joinedSound; // 0x3CC, the sound once it has joined
    BlockSoundRecord partSound;   // 0x40C, as it parts
    BlockSoundRecord joinSound;   // 0x44C, and as it joins
};
static_assert(sizeof(VehicleBlockTowbarParams) == 0x48C);

// A towbar, 1408 bytes on the Xbox.
struct VehicleBlockTowbar : VehicleBlock
{
    int32_t magnetPointKind; // 0x480, 19, the kind of its model's point the magnet is at
    RopeEnd* magnet;         // 0x484, its magnet, a kind 1 end; null while g_isOnline is set
    int32_t buttonIsHeld;    // 0x488, set while its button is held, which lets go
    int32_t unk48C;          // 0x48C
    int32_t showsJoined;     // 0x490, set while its beam and sound show it's joined
    float joinedSoundDelay;  // 0x494, the time left until the sound of that
    GravityGunBeam* beam; // 0x498, the beam to the other one
    int32_t magnetTurn;       // 0x49C, its params'
    BlockSoundHandle* joinedSoundHandle; // 0x4A0
    BlockSoundRecord joinedSound;        // 0x4A4
    BlockSoundHandle* partSoundHandle;   // 0x4E4
    BlockSoundRecord partSound;          // 0x4E8
    BlockSoundHandle* joinSoundHandle;   // 0x528
    BlockSoundRecord joinSound;          // 0x52C
    int32_t facesOwnTowbar; // 0x56C, set while it faces another towbar of its own vehicle in an editor
    Vec4 facedPosition;     // 0x570, where that one is, else where it is itself
};

const ObjectClass* VehicleBlockTowbar_GetClass();                                // 0x82621C40
void vehicleBlockTowbar_InitClass(VehicleBlockTable* table);                     // 0x82621C88
void vehicleBlockTowbar_GetSize(ObjectSizes* sizes);                             // 0x82621C28
int32_t vehicleBlockTowbar_Init(Object* object, const ObjCreateParams* params);  // 0x82621D48
void vehicleBlockTowbar_Destroy(Object* object);                                 // 0x82621E00
void vehicleBlockTowbar_HandleMessage(Object* object, void* message);            // 0x82621E70
int32_t vehicleBlockTowbar_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags);               // 0x826222C8
void vehicleBlockTowbar_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82622388
void vehicleBlockTowbar_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82622410
void vehicleBlockTowbar_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82622700
void vehicleBlockTowbar_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x82622AD8
void vehicleBlockTowbar_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82622C50
void vehicleBlockTowbar_Fire(VehicleBlock* block, Entity* vehicle, int32_t index);    // 0x82622CB8
void vehicleBlockTowbar_StopFire(VehicleBlock* block, Entity* vehicle, int32_t index);    // 0x82622CC8
// In an editor, the towbar of the vehicle this one faces, or null; keeps what it finds in facesOwnTowbar and
// facedPosition.
VehicleBlock* vehicleBlockTowbar_FindFacedTowbar(VehicleBlockTowbar* towbar, Entity* vehicle); // 0x82622CD8
