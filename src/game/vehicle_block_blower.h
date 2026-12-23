#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

class WindFunnelEffect;

// A fan that blows away or sucks in what's in front of it.

struct VehicleBlockBlowerParams : VehicleBlockParams
{
    float funnelStartRadius;         // 0x3C0, the block's, as are the others up to recoil
    float pushStartRadius;           // 0x3C4
    float endRadius;                 // 0x3C8
    float reach;                     // 0x3CC
    float suckPush;                  // 0x3D0
    float suckFadeTime;              // 0x3D4
    float suckKindTime;              // 0x3D8
    Entity_1390_Record suckSound;    // 0x3DC
    Entity_1390_Record suckEndSound; // 0x41C
    int32_t suckPushKind;            // 0x45C
    float suckDirectShare;           // 0x460
    float blowPush;                  // 0x464
    float blowFadeTime;              // 0x468
    float blowKindTime;              // 0x46C
    Entity_1390_Record blowSound;    // 0x470
    Entity_1390_Record blowEndSound; // 0x4B0
    int32_t blowPushKind;            // 0x4F0
    float recoil;                    // 0x4F4
    float fanRpm;                    // 0x4F8, its fan's speed in turns a minute
    float fanSpinUpTime;             // 0x4FC, how long that takes to come up
    float fanSpinDownTime;           // 0x500, and to die down
};
static_assert(sizeof(VehicleBlockBlowerParams) == 0x504);

// A blower, 1616 bytes on the Xbox.
struct VehicleBlockBlower : VehicleBlock
{
    LevelPusher* pusher; // 0x480, what pushes for it, from its first time in a world on
    float funnelStartRadius; // 0x484, its funnel's radius at the start
    float pushStartRadius;   // 0x488, the radius it pushes in there
    float endRadius;         // 0x48C, both radii at the end
    float reach;             // 0x490, how far it reaches
    float currentPush;       // 0x494, its push now, negative to suck
    float suckPush;          // 0x498, its push while it sucks
    float suckFadeTime;      // 0x49C, how long that takes to die down
    float suckKindTime;      // 0x4A0, how long it has suckPushKind on
    Entity_1390_Handle* suckSoundHandle;    // 0x4A4, while it sucks
    Entity_1390_Handle* suckEndSoundHandle; // 0x4A8, as that ends
    int32_t suckPushKind;  // 0x4AC, goes to pusher's nextSpreads
    float suckDirectShare; // 0x4B0, goes to pusher's straightPushShare
    float blowPush;        // 0x4B4, suckPush to suckPushKind for while it blows
    float blowFadeTime;    // 0x4B8
    float blowKindTime;    // 0x4BC
    Entity_1390_Handle* blowSoundHandle;    // 0x4C0
    Entity_1390_Handle* blowEndSoundHandle; // 0x4C4
    int32_t blowPushKind;  // 0x4C8
    float recoil;          // 0x4CC, how much of its push its own vehicle gets back
    float kindTimeLeft;    // 0x4D0, the time left of suckKindTime or blowKindTime
    float fadeTimeLeft;    // 0x4D4, the time left of its dying down
    int32_t isOn;          // 0x4D8, set while it's on
    int32_t isBlowing;     // 0x4DC, 0 to suck, 1 to blow
    int32_t wasBlowing;    // 0x4E0, isBlowing a step ago
    int32_t hasPushed;     // 0x4E4, set while it has pushed since it came on
    float freeReach;       // 0x4E8, the part of its reach that's free, followed slowly
    Vec4 localPosition;    // 0x4F0, where its point of kind 19 is on the vehicle, a metre on
    Vec4 localDirection;   // 0x500, the way that faces
    Vec4 localRotation;    // 0x510, and its rotation
    float fanTopSpeed;     // 0x520, its fan's top speed, in radians
    float fanAcceleration; // 0x524, how fast it takes that up
    float fanDeceleration; // 0x528, and slows down
    float fanSpeed;        // 0x52C, its speed
    int16_t fanBone;       // 0x530, its bone of role 78, 255 for none
    float fanAngle;        // 0x534, that one's angle
    int16_t secondFanBone; // 0x538, and of role 77
    float secondFanAngle;  // 0x53C
    Entity_1390_Record suckSound;    // 0x540
    Entity_1390_Record suckEndSound; // 0x580
    Entity_1390_Record blowSound;    // 0x5C0
    Entity_1390_Record blowEndSound; // 0x600
    WindFunnelEffect* funnels; // 0x640, its funnels, or null
    int32_t showsBubbles;      // 0x644, set while it shows its "bubbles" in place of those
};

const ObjectClass* VehicleBlockBlower_GetClass();                                // 0x826026F0
void vehicleBlockBlower_InitClass(VehicleBlockTable* table);                     // 0x82602738
void vehicleBlockBlower_GetSize(ObjectSizes* sizes);                             // 0x826026D8
int32_t vehicleBlockBlower_Init(Object* object, const ObjCreateParams* params);  // 0x82602820
void vehicleBlockBlower_HandleMessage(Object* object, void* message);            // 0x82602AE0
int32_t vehicleBlockBlower_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82602B80
void vehicleBlockBlower_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                          GameWorld* world);                    // 0x82602CC0
void vehicleBlockBlower_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x82602DD8
void vehicleBlockBlower_InitClass_callback_826032E0(VehicleBlock* block, Entity* vehicle,
                                                    float dt); // 0x826032E0, slot 8
void vehicleBlockBlower_InitClass_callback_82603628(VehicleBlock* block, Entity* vehicle,
                                                    GameWorld* world); // 0x82603628, slot 9
void vehicleBlockBlower_InitClass_callback_82603760(VehicleBlock* block, Entity* vehicle,
                                                    GameWorld* world); // 0x82603760, slot 10
void vehicleBlockBlower_InitClass_callback_826037E8(VehicleBlock* block, Entity* vehicle,
                                                    int32_t index); // 0x826037E8, slot 18
void vehicleBlockBlower_InitClass_callback_826038A0(VehicleBlock* block, Entity* vehicle,
                                                    int32_t index); // 0x826038A0, slot 19
void vehicleBlockBlower_InitClass_callback_826038A8(VehicleBlock* block, Entity* vehicle,
                                                    int32_t* pair); // 0x826038A8, slot 21
void vehicleBlockBlower_InitClass_callback_826038D0(VehicleBlock* block, Entity* vehicle,
                                                    int32_t* pair); // 0x826038D0, slot 20
// Shows its funnels, or its bubbles under water.
void vehicleBlockBlower_shared(VehicleBlock* block, GameWorld* world); // 0x826038D8
// Ends either; fades has the funnels fade out first.
void vehicleBlockBlower_shared_82603B28(VehicleBlock* block, GameWorld* world,
                                        int32_t fades); // 0x82603B28
void vehicleBlockBlower_shared_82603BA0(VehicleBlock* block, int32_t mode); // 0x82603BA0, 2 for off
void vehicleBlockBlower_UpdateFanRotation(VehicleBlock* block, float dt);   // 0x82603E88
