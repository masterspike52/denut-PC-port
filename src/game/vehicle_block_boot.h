#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

class HavokActionSpring;

// vehicleBlockBootInABox: a boot on a spring that kicks what's in its way.

struct VehicleBlockBootInABoxParams : VehicleBlockParams
{
    float fullLength;                    // 0x3C0, its length once out
    float strength;                      // 0x3C4, its strength
    float damping;                       // 0x3C8, its damping
    float goInTime;                      // 0x3CC to 0x3D8, the block's
    float goOutTime;                     // 0x3D0
    float outTime;                       // 0x3D4
    float inTime;                        // 0x3D8
    int32_t onCompression;               // 0x3DC, its action's pushesWhenShort
    int32_t onExtension;                 // 0x3E0, and pullsWhenLong
    Entity_1390_Record outSound;         // 0x3E4, the sound as it goes out
    Entity_1390_Record hitSound;         // 0x424, as it hits
    Entity_1390_Record backSound;        // 0x464, once it's back in
    Entity_1390_Record retractSound;     // 0x4A4, as it starts back
    Entity_1390_Record worldSwingSound;  // 0x4E4, while it swings after a hit on the world
    Entity_1390_Record objectSwingSound; // 0x524, and after one on an object
    int32_t hasDamageType;               // 0x564, set, its hits have the damage type hitDamageTypeName names
    char hitDamageTypeName[0x40];        // 0x568
    int32_t swings;                      // 0x5A8 to 0x5BC, the block's
    float objectSwingTime;               // 0x5AC
    float worldSwingTime;                // 0x5B0
    float missedSwingTime;               // 0x5B4
    float swingFrequency;                // 0x5B8
    float swingDistance;                 // 0x5BC
    uint8_t unk5C0[0xC];
    float direction[3]; // 0x5CC, the way it goes
    float startDelay;   // 0x5D8, the block's
    float returnDelay;  // 0x5DC, likewise
    float unk5E0;       // 0x5E0, the block's unk6E0
    float boneLead;     // 0x5E4, the block's
    float radius;       // 0x5E8, its action's radius
    float forceShare;   // 0x5EC, and its share
    AssetId hitEffect;  // 0x5F0, its effect as it hits
    AssetId hitRumble;  // 0x5F4, the driver's rumble as it hits
};
static_assert(sizeof(VehicleBlockBootInABoxParams) == 0x5F8);

// A boot in a box, 1776 bytes on the Xbox.
struct VehicleBlockBootInABox : VehicleBlock
{
    HavokActionSpring* action; // 0x480, its action, on its vehicle's body while in a world
    float fullLength;      // 0x484, its length once out
    float length;          // 0x488, its length
    float targetLength;    // 0x48C, the length it's going to
    float hitLength;       // 0x490, the length it hit or goes in from
    Vec4 vehicleDirection; // 0x4A0, the way it goes, on its vehicle
    int32_t state;         // 0x4B0, 0 it waits to go, 1 it goes out, 2 in, 3 out, 4 it waits, 5 in
    int32_t hasHit;        // 0x4B4, set once it hit something, until it's back in
    int32_t isFullyOut;    // 0x4B8, set once all the way out
    int32_t bone;          // 0x4BC, its bone of role 86, 255 for none
    int32_t unk4C0;        // 0x4C0, -1
    float stateTimeLeft;   // 0x4C4, the time left of its state
    float goInTime;        // 0x4C8, how long it takes to go in
    float goOutTime;       // 0x4CC, to go out
    float outTime;         // 0x4D0, how long it stays out
    float inTime;          // 0x4D4, and in
    int32_t staysOut;      // 0x4D8, while set it stays out; nothing seen sets it
    float boneLead;        // 0x4DC, how far its bone is ahead of its length
    float strength;        // 0x4E0, its strength
    float unk4E4;          // 0x4E4
    Entity_1390_Handle* outSoundHandle;         // 0x4E8
    Entity_1390_Record outSound;                // 0x4EC
    Entity_1390_Handle* hitSoundHandle;         // 0x52C
    Entity_1390_Record hitSound;                // 0x530
    Entity_1390_Handle* backSoundHandle;        // 0x570
    Entity_1390_Record backSound;               // 0x574
    Entity_1390_Handle* retractSoundHandle;     // 0x5B4
    Entity_1390_Record retractSound;            // 0x5B8
    Entity_1390_Handle* worldSwingSoundHandle;  // 0x5F8
    Entity_1390_Record worldSwingSound;         // 0x5FC
    Entity_1390_Handle* objectSwingSoundHandle; // 0x63C
    Entity_1390_Record objectSwingSound;        // 0x640
    int32_t hasDamageType;   // 0x680, its params'
    int32_t damageType;      // 0x684, the damage type its hits have, or 0
    int32_t unk688;          // 0x688
    int32_t countsInVehicle; // 0x68C, while set it counts in the vehicle's activeCounts[1]
    Vec4 actionOffset;       // 0x690, where the action starts, from its bone
    Vec4 direction;          // 0x6A0, the way it goes, on the block
    AssetId hitEffect;       // 0x6B0
    AssetId hitRumble;       // 0x6B4
    int32_t swings;          // 0x6B8, set, it swings while out
    float objectSwingTime;   // 0x6BC, for how long once it hit an object
    float worldSwingTime;    // 0x6C0, and the world
    float missedSwingTime;   // 0x6C4, and what that adds when it hit nothing
    float swingFrequency;    // 0x6C8, how often
    float swingDistance;     // 0x6CC, and how far
    float swingDecayTime;    // 0x6D0, over how long that dies down
    float startDelay;        // 0x6D4, how long it waits to go
    float returnDelay;       // 0x6D8, and once back
    float unk6E0;            // 0x6E0
};

const ObjectClass* VehicleBlockBootInABox_GetClass();                                // 0x826040B8
void vehicleBlockBootInABox_InitClass(VehicleBlockTable* table);                     // 0x82604100
void vehicleBlockBootInABox_GetSize(ObjectSizes* sizes);                             // 0x826040A0
int32_t vehicleBlockBootInABox_Init(Object* object, const ObjCreateParams* params);  // 0x826041D8
void vehicleBlockBootInABox_HandleMessage(Object* object, void* message);            // 0x826045A8
int32_t vehicleBlockBootInABox_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                               int32_t rotation, uint32_t* shift, uint32_t flags); // 0x826046A0
void vehicleBlockBootInABox_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                              GameWorld* world);                    // 0x82604840
void vehicleBlockBootInABox_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x82604920
void vehicleBlockBootInABox_InitClass_callback_82604FB8(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world); // 0x82604FB8, slot 9
void vehicleBlockBootInABox_InitClass_callback_82605310(VehicleBlock* block, Entity* vehicle,
                                                        float dt); // 0x82605310, slot 8
void vehicleBlockBootInABox_InitClass_callback_826056A0(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world); // 0x826056A0, slot 10
void vehicleBlockBootInABox_InitClass_callback_82605740(VehicleBlock* block, Entity* vehicle,
                                                        int32_t index); // 0x82605740, slot 18
void vehicleBlockBootInABox_InitClass_callback_helper(VehicleBlock* block); // 0x826058B8, stops its sounds
