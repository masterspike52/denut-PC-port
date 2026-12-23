#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

// The blocks that hold a vehicle up: vehicleBlockAircushion, type 269, and vehicleBlockBalloon, type 270.

struct VehicleBlockAircushionParams : VehicleBlockParams
{
    float fullLength;      // 0x3C0 to 0x3E0, the block's
    float springStrength;  // 0x3C4
    float unk3C8;          // 0x3C8, its unk4AC
    float springFriction;  // 0x3CC
    float goDownTime;      // 0x3D0
    float fillTime;        // 0x3D4
    int32_t onCompression; // 0x3D8
    int32_t onExtension;   // 0x3DC
    int32_t unk3E0;        // 0x3E0, its unk4D4
};
static_assert(sizeof(VehicleBlockAircushionParams) == 0x3E4);

// An air cushion, 1296 bytes on the Xbox: eight springs that hold it off the ground while someone drives.
struct VehicleBlockAircushion : VehicleBlock
{
    alignas(16) Vec4 springDirection; // 0x490, the way its springs push from
    float fullLength;                 // 0x4A0, how long they are when full
    float springLength;               // 0x4A4, and are now
    float springStrength;             // 0x4A8, how strong they start out
    float unk4AC;
    float springFriction;    // 0x4B0, their friction
    float goDownTime;        // 0x4B4, how long it takes to go down
    float fillTime;          // 0x4B8, and to fill
    int32_t onCompression;   // 0x4BC, their unk40
    int32_t onExtension;     // 0x4C0, and their unk44
    uint32_t fillState;      // 0x4C4, 0 while it fills, 1 while it goes down, 2 full and 3 flat
    float fillStateTimeLeft; // 0x4CC, how long either still takes
    int32_t touchCountIndex; // 0x4D0, which of the vehicle's three counts of touching springs is its own, or -1
    int32_t unk4D4;
    int32_t soundSlot;      // 0x4D8, its sound slot, or -1
    int16_t springBones[8]; // 0x4DC, the bones that go down with each spring, 255 for none
    float springLengths[8]; // 0x4EC, how long each spring is
};

struct VehicleBlockBalloonParams : VehicleBlockParams
{
    float lift;                   // 0x3C0, the block's
    uint8_t wingEntry[0x4C];      // 0x3C4, likewise; the block sets its last field
    Entity_1390_Record sounds[4]; // 0x410, its sounds
    float fillTime;               // 0x510, how long it takes to fill
    float emptyTime;              // 0x514, and to empty
};
static_assert(sizeof(VehicleBlockBalloonParams) == 0x518);

// A balloon, 1632 bytes on the Xbox.
struct VehicleBlockBalloon : VehicleBlock
{
    alignas(16) Vec4 unk480;     // 0x480
    float lift;                  // 0x490, how much it lifts
    float liftShare;             // 0x494, how hard it was last asked to
    int32_t switchState;         // 0x498, set while it's switched on
    float fillRate;              // 0x49C, how much it fills a second
    float emptyRate;             // 0x4A0, and empties
    float changeRate;            // 0x4A4, how fast it changes now
    float fullness;              // 0x4A8, how full it is, 0 to 1
    int32_t balloonBone;         // 0x4AC, its bone, 255 for none
    alignas(16) Vec4 forcePoint; // 0x4B0, what the vehicle's flight gave last: vehicleBlockBalloon_util's outs
    Vec4 pointForce;             // 0x4C0, a force where it is
    Vec4 bodyForce;              // 0x4D0, a force on the whole vehicle
    Vec4 torque;                 // 0x4E0, a torque
    VehicleWingEntry wingEntry;  // 0x4F0, what it adds to the vehicle's physics
    Entity_1390_Handle* fillSoundHandle;     // 0x53C, as it fills
    Entity_1390_Handle* emptySoundHandle;    // 0x540, as it empties
    Entity_1390_Handle* fullSoundHandle;     // 0x544, once it's full
    Entity_1390_Handle* stayFullSoundHandle; // 0x548, while it stays so
    Entity_1390_Record sounds[4];            // 0x54C
    float endEmptyRate;                      // 0x64C, how fast it empties at its end
    int32_t isEdited;                        // 0x650, set while it's being edited
    float fuel;                              // 0x654, the fuel it holds
};

const ObjectClass* VehicleBlockAircushion_GetClass();                               // 0x825FED68
void vehicleBlockAircushion_InitClass(VehicleBlockTable* table);                    // 0x825FEDB0
void vehicleBlockAircushion_GetSize(ObjectSizes* sizes);                            // 0x825FED50
int32_t vehicleBlockAircushion_Init(Object* object, const ObjCreateParams* params); // 0x825FEE80
void vehicleBlockAircushion_HandleMessage(Object* object, void* message);           // 0x825FEF58
void vehicleBlockAircushion_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x825FF008
void vehicleBlockAircushion_InitClass_callback_825FF240(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world); // 0x825FF240, slot 9
void vehicleBlockAircushion_InitClass_callback_825FF2A8(VehicleBlock* block, Entity* vehicle,
                                                        float dt); // 0x825FF2A8, slot 8
void vehicleBlockAircushion_InitClass_callback_825FF688(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world); // 0x825FF688, slot 10
void vehicleBlockAircushion_InitClass_callback_825FF6F8(VehicleBlock* block,
                                                        VehiclePhysicsLists* lists); // 0x825FF6F8, slot 15

const ObjectClass* VehicleBlockBalloon_GetClass();                               // 0x82600F98
void vehicleBlockBalloon_InitClass(VehicleBlockTable* table);                    // 0x82600FE0
void vehicleBlockBalloon_GetSize(ObjectSizes* sizes);                            // 0x82600F80
int32_t vehicleBlockBalloon_Init(Object* object, const ObjCreateParams* params); // 0x826010D0
void vehicleBlockBalloon_HandleMessage(Object* object, void* message);           // 0x826011E0
int32_t vehicleBlockBalloon_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                            int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82601250
void vehicleBlockBalloon_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                           GameWorld* world);                    // 0x82601378
void vehicleBlockBalloon_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x82601450
void vehicleBlockBalloon_InitClass_callback_82602038(VehicleBlock* block, Entity* vehicle,
                                                     float dt); // 0x82602038, slot 8
void vehicleBlockBalloon_InitClass_callback_82602328(VehicleBlock* block, Entity* vehicle); // 0x82602328
void vehicleBlock_Slot14_wrapper_826023D8(VehicleBlock* block, Entity* vehicle);            // 0x826023D8
void vehicleBlockBalloon_InitClass_callback_826023E8(VehicleBlock* block, Entity* vehicle,
                                                     int32_t index); // 0x826023E8, slot 18
void vehicleBlockBalloon_SetVolumeSlider(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                         Vec4* position); // 0x82602470
void vehicleBlockBalloon_SetDeflateSliders(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                           Vec4* position);         // 0x826024F8
void vehicleBlockBalloon_shared(VehicleBlockBalloon* block); // 0x82602620, stops its sounds
