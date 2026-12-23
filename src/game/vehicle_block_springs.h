#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

class HavokActionVehicleSpring;

// The blocks that push off what's near them: vehicleBlockBuffer and vehicleBlockSpring.

struct VehicleBlockBufferParams : VehicleBlockParams
{
    uint8_t unk3C0[0xC];
    float goInTime;  // 0x3CC to 0x3D8, the block's
    float goOutTime; // 0x3D0
    float outTime;   // 0x3D4
    float inTime;    // 0x3D8
    uint8_t unk3DC[8];
    Entity_1390_Record outSound;  // 0x3E4, the sound as it goes out
    Entity_1390_Record hitSound;  // 0x424, as it hits
    Entity_1390_Record backSound; // 0x464, and once it's back in
    int32_t hasDamageType;        // 0x4A4, set, its hits have the damage type hitDamageTypeName names
    char hitDamageTypeName[0x40]; // 0x4A8
    int32_t swings;               // 0x4E8 to 0x4F8, the block's
    float unk4EC;                 // 0x4EC
    float unk4F0;                 // 0x4F0
    float swingFrequency;         // 0x4F4
    float swingDistance;          // 0x4F8
    float direction[3];           // 0x4FC, the way it goes, scaled
    int32_t hasHatch;             // 0x508, set, it has a hatch
    float hatchOpenTime;          // 0x50C, how long that takes to open
    float hatchCloseTime;         // 0x510, and to close
    float hatchAngle;             // 0x514, its angle once open
    int32_t startsOut;            // 0x518, set, it starts out
    float unk51C;                 // 0x51C
    AssetId hitEffect;            // 0x520, its effect as it hits
};
static_assert(sizeof(VehicleBlockBufferParams) == 0x524);

// A buffer, 1552 bytes on the Xbox.
struct VehicleBlockBuffer : VehicleBlock
{
    float fullLength;   // 0x484, its length once out
    float length;       // 0x488, its length
    float targetLength; // 0x48C, the length it's going to
    float goInLength;   // 0x490, the length it was at as it began to go in
    int32_t state;       // 0x4B0, 0 its hatch opens, 1 it goes out, 2 in, 3 out, 4 its hatch closes, 5 in
    int32_t unk4B4;      // 0x4B4, nothing seen sets it
    int32_t padBone;     // 0x4B8, its bone of role 86, 255 for none
    int32_t unk4BC;      // 0x4BC, and of role 85
    float stateTimeLeft; // 0x4C0, the time left of its state
    float goInTime;      // 0x4C4, how long it takes to go in
    float goOutTime;     // 0x4C8, to go out
    float outTime;       // 0x4CC, how long it stays out
    float inTime;        // 0x4D0, and in
    int32_t staysOut;    // 0x4D4, set, it stays out
    float unk4D8;        // 0x4D8, its params' unk51C
    float strength;      // 0x4DC, 50000
    float unk4E0;        // 0x4E0
    Entity_1390_Handle* outSoundHandle;  // 0x4E4
    Entity_1390_Record outSound;         // 0x4E8
    Entity_1390_Handle* hitSoundHandle;  // 0x528
    Entity_1390_Record hitSound;         // 0x52C
    Entity_1390_Handle* backSoundHandle; // 0x56C
    Entity_1390_Record backSound;        // 0x570
    int32_t hasDamageType; // 0x5B0, its params'
    int32_t damageType;    // 0x5B4, the damage type its hits have, -2 for none
    int32_t unk5B8;        // 0x5B8
    Vec4 direction;        // 0x5C0, the way it goes
    AssetId hitEffect;     // 0x5D0
    int32_t swings;        // 0x5D4, set, its length swings while unk4B4 is set too
    float unk5D8;          // 0x5D8
    float unk5DC;          // 0x5DC
    float swingFrequency;  // 0x5E0, how often
    float swingDistance;   // 0x5E4, and how far
    float swingDecayTime;  // 0x5E8, over how long that dies down
    int32_t hasHatch;      // 0x5EC, its params', as are the hatch's times and angle
    float hatchOpenTime;   // 0x5F0
    float hatchCloseTime;  // 0x5F4
    int32_t hatchBone;     // 0x5F8, the hatch's bone, of role 31
    float hatchAngle;      // 0x5FC
};

struct VehicleBlockSpringParams : VehicleBlockParams
{
    float fullLength;             // 0x3C0, its length once out
    float strength;               // 0x3C4, its strength
    float damping;                // 0x3C8, its damping
    float goInTime;               // 0x3CC to 0x3DC, the block's
    float goOutTime;              // 0x3D0
    float outTime;                // 0x3D4
    float inTime;                 // 0x3D8
    float centreForceShare;       // 0x3DC
    int32_t onCompression;        // 0x3E0, its action's pushesWhenShort
    int32_t onExtension;          // 0x3E4, and pullsWhenLong
    float direction[3];           // 0x3E8, the way it goes
    Entity_1390_Record outSound;  // 0x3F4, the sound as it goes out
    Entity_1390_Record hitSound;  // 0x434, as it hits
    Entity_1390_Record backSound; // 0x474, and once it's back in
    AssetId hitEffect;            // 0x4B4, its effect as it hits
    float startPush;              // 0x4B8 to 0x4C0, the block's
    float endPush;                // 0x4BC
    float pushTime;               // 0x4C0
    float pushScales[4];          // 0x4C4
    AssetId hitRumble;            // 0x4D4, the driver's rumble as it hits
};
static_assert(sizeof(VehicleBlockSpringParams) == 0x4D8);

// A spring, 1552 bytes on the Xbox.
struct VehicleBlockSpring : VehicleBlock
{
    HavokActionVehicleSpring* action; // 0x480, its action, on its vehicle's body while in a world
    float fullLength;       // 0x484, its length once out
    float length;           // 0x488, its length
    float targetLength;     // 0x48C, the length it's going to
    float hitLength;        // 0x490, the length it goes in from once it hit
    float centreForceShare; // 0x494, how much of its force acts at the vehicle's centre
    Vec4 vehicleDirection;  // 0x4A0, the way it goes, on its vehicle
    Vec4 direction;         // 0x4B0, and on the block
    int32_t state;          // 0x4C0, 0 it goes out, 1 in, 2 out, 3 in
    int32_t hasHit;         // 0x4C4, set once it hit something, until it's back in
    int32_t padBone;        // 0x4C8, its bone of role 86, 255 for none
    float perturbationTime; // 0x4CC, how long its "jumpPerturbation" locator has shown
    float stateTimeLeft;    // 0x4D0, the time left of its state
    float goInTime;         // 0x4D4, how long it takes to go in
    float goOutTime;        // 0x4D8, to go out
    float outTime;          // 0x4DC, how long it stays out
    float inTime;           // 0x4E0, and in
    float strength;         // 0x4E4, its params'
    Entity_1390_Handle* outSoundHandle;  // 0x4E8
    Entity_1390_Record outSound;         // 0x4EC
    Entity_1390_Handle* hitSoundHandle;  // 0x52C
    Entity_1390_Record hitSound;         // 0x530
    Entity_1390_Handle* backSoundHandle; // 0x570
    Entity_1390_Record backSound;        // 0x574
    AssetId hitEffect;       // 0x5B4
    int32_t unk5B8;          // 0x5B8
    int32_t countsInVehicle; // 0x5BC, set while it counts in the vehicle's activeCounts[0]
    int32_t facesDown;       // 0x5C0, set while it faces down on its vehicle
    int32_t isPushing;       // 0x5C4, set while it pushes and counts in the vehicle's pushingSpringCount
    int32_t buttonReleased;  // 0x5C8, set as its button is let go
    float startPush;         // 0x5CC, the push at its start
    float endPush;           // 0x5D0, and at its end
    float pushTime;          // 0x5D4, how long it lasts
    float pushTimeLeft;      // 0x5D8, the time left of it
    Vec4 pushDirection;      // 0x5E0, its direction
    float pushScales[4]; // 0x5F0, its scale for 1, 2, 3 or more springs pushing at once
    AssetId hitRumble; // 0x600
};

const ObjectClass* VehicleBlockBuffer_GetClass();                                // 0x826059D0
void vehicleBlockBuffer_InitClass(VehicleBlockTable* table);                     // 0x82605A18
void vehicleBlockBuffer_GetSize(ObjectSizes* sizes);                             // 0x826059B8
int32_t vehicleBlockBuffer_Init(Object* object, const ObjCreateParams* params);  // 0x82605B00
void vehicleBlockBuffer_HandleMessage(Object* object, void* message);            // 0x82605D28
int32_t vehicleBlockBuffer_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82605D98
void vehicleBlockBuffer_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                          GameWorld* world);                    // 0x82605E78
void vehicleBlockBuffer_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x82605F00
void vehicleBlockBuffer_InitClass_callback_82606440(VehicleBlock* block, Entity* vehicle,
                                                    float dt); // 0x82606440, slot 8
void vehicleBlockBuffer_InitClass_callback_82606710(VehicleBlock* block, Entity* vehicle,
                                                    int32_t index); // 0x82606710, slot 18
void vehicleBlockBuffer_InitClass_callback_826067C8(VehicleBlock* block,
                                                    VehiclePhysicsLists* lists); // 0x826067C8, slot 15

const ObjectClass* VehicleBlockSpring_GetClass();                                // 0x8261EE00
void vehicleBlockSpring_InitClass(VehicleBlockTable* table);                     // 0x8261EE48
void vehicleBlockSpring_GetSize(ObjectSizes* sizes);                             // 0x8261EDE8
int32_t vehicleBlockSpring_Init(Object* object, const ObjCreateParams* params);  // 0x8261EF20
void vehicleBlockSpring_HandleMessage(Object* object, void* message);            // 0x821B3EB8
int32_t vehicleBlockSpring_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags);               // 0x8261F160
void vehicleBlockSpring_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261F230
void UsesStr_jumpPerturbation(VehicleBlock* block, Entity* vehicle, float dt); // 0x8226F938, slot 7
void vehicleBlockSpring_InitClass_callback_821B8500(VehicleBlock* block, Entity* vehicle,
                                                    float dt); // 0x821B8500, slot 8
void vehicleBlockSpring_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world);  // 0x8261F2C8
void vehicleBlockSpring_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261F6B0
void vehicleBlockSpring_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index);    // 0x8261F7C8
void vehicleBlockSpring_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index);    // 0x8261F898
