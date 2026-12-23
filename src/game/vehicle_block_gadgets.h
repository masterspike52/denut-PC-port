#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

struct Array;

// The block classes a button works that move nothing: vehicleBlockHorn, type 290, vehicleBlockStereo,
// vehicleBlockGyroscope and vehicleBlockSpotlight.

struct VehicleBlockHornParams : VehicleBlockParams
{
    Entity_1390_Record sound; // 0x3C0, its sound
    float hearingRange;       // 0x400, how far it's heard
};
static_assert(sizeof(VehicleBlockHornParams) == 0x404);

// A horn, 1232 bytes on the Xbox.
struct VehicleBlockHorn : VehicleBlock
{
    Entity_1390_Handle* soundHandle; // 0x480
    Entity_1390_Record sound;        // 0x484
    float hearingRange;              // 0x4C4, how far it's heard
};

struct VehicleBlockStereoParams : VehicleBlockParams
{
    float messageInterval;  // 0x3C0, the block's
    float unk3C4;
    AssetId trackList; // 0x3C8, its tracks
};
static_assert(sizeof(VehicleBlockStereoParams) == 0x3CC);

struct VehicleBlockStereoTrack
{
    AssetId cue;   // 0x00, its cue
    int32_t unk04; // 0x04, what the message to those near says
};
static_assert(sizeof(VehicleBlockStereoTrack) == 8);

// A stereo, 1200 bytes on the Xbox.
struct VehicleBlockStereo : VehicleBlock
{
    int32_t soundSlot;     // 0x480, its sound slot, -1 for none
    int32_t trackIndex;    // 0x484, the track it's on
    int32_t isOn;          // 0x488, set while it plays
    Array* tracks;         // 0x48C, its tracks, or null
    int32_t buttonIsHeld;  // 0x490, set while its button is held
    float buttonHeldTime;  // 0x494, for how long it has been
    int32_t pressIsUsed;   // 0x498, set once that press has turned it on or off, so it doesn't change the track
    float messageDelay;    // 0x49C, the time until it tells those near again
    float messageInterval; // 0x4A0, the time between
    float hearingRange;    // 0x4A4, how near they must be; the Xbox never sets it
};

struct VehicleBlockGyroscopeParams : VehicleBlockParams
{
    float rollStrength;       // 0x3C0, what it adds to the vehicle's airRollStrength
    float pitchStrength;      // 0x3C4, and to its airPitchStrength
    int32_t usesButton;       // 0x3C8, set, a button works it
    int32_t worksWhileHeld;   // 0x3CC, set, it works only while that's held
    Entity_1390_Record sound; // 0x3D0, its sound
};
static_assert(sizeof(VehicleBlockGyroscopeParams) == 0x410);

// A gyroscope, 1280 bytes on the Xbox.
struct VehicleBlockGyroscope : VehicleBlock
{
    float rollStrength;     // 0x480, its params'
    float pitchStrength;    // 0x484, likewise
    float unk488;           // 0x488
    int32_t wantsSpin;      // 0x48C, set while it's to spin
    int32_t usesButton;     // 0x490, its params'
    int32_t worksWhileHeld; // 0x494, likewise
    int32_t isSpinning;     // 0x498, set while it does
    int32_t shownSpinning;  // 0x49C, as its model shows it
    float spinAngle;        // 0x4A0, its bone's angle
    float spinSpeed;        // 0x4A4, how fast that turns
    int32_t spinBone;       // 0x4A8, the bone, 255 for none
    Entity_1390_Handle* soundHandle; // 0x4B0
    Entity_1390_Record sound;        // 0x4B4
};

struct VehicleBlockSpotlightParams : VehicleBlockParams
{
    Entity_1390_Record onSound;  // 0x3C0, its sound as it goes on
    Entity_1390_Record offSound; // 0x400, and off
    int32_t isAlwaysOn;          // 0x440, set, it's always on
};
static_assert(sizeof(VehicleBlockSpotlightParams) == 0x444);

// A spotlight, 1312 bytes on the Xbox.
struct VehicleBlockSpotlight : VehicleBlock
{
    int32_t unk480;       // 0x480
    int32_t buttonIsHeld; // 0x484, set while its button is held
    int32_t isOn;         // 0x488, set while it's on
    int32_t isAlwaysOn;   // 0x48C, set, it always is
    Entity_1390_Handle* onSoundHandle;  // 0x490
    Entity_1390_Record onSound;         // 0x494
    Entity_1390_Handle* offSoundHandle; // 0x4D4
    Entity_1390_Record offSound;        // 0x4D8
};

const ObjectClass* VehicleBlockHorn_GetClass();                               // 0x8260F790
void vehicleBlockHorn_InitClass(VehicleBlockTable* table);                    // 0x8260F7D8
void vehicleBlockHorn_GetSize(ObjectSizes* sizes);                            // 0x8260F778
int32_t vehicleBlockHorn_Init(Object* object, const ObjCreateParams* params); // 0x8260F880
void vehicleBlockHorn_HandleMessage(Object* object, void* message);           // 0x8260F8D8
int32_t vehicleBlockHorn_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags); // 0x8260F948
void vehicleBlockHorn_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8260F9C8
void vehicleBlockHorn_Slot7(VehicleBlock* block, Entity* vehicle, float dt);       // 0x8260FA28
void vehicleBlockHorn_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8260FA90

const ObjectClass* VehicleBlockStereo_GetClass();                               // 0x8261F8C0
void vehicleBlockStereo_InitClass(VehicleBlockTable* table);                    // 0x8261F908
int32_t vehicleBlockStereo_Init(Object* object, const ObjCreateParams* params); // 0x8261F9D8
void Mem_Free_thunk_8261FA98(Object* object);                                   // 0x8261FA98, frees its tracks
void vehicleBlockStereo_HandleMessage(Object* object, void* message);           // 0x8261FAB0
int32_t vehicleBlockStereo_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags); // 0x8261FB30
void vehicleBlockStereo_Slot7(VehicleBlock* block, Entity* vehicle, float dt);       // 0x8261FB60
void vehicleBlockStereo_Slot13(VehicleBlock* block, Entity* vehicle);                // 0x8261FD50
void vehicleBlockStereo_Slot14(VehicleBlock* block, Entity* vehicle);                // 0x8261FDA0
void vehicleBlockStereo_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261FE38
void vehicleBlockStereo_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261FEA8
void vehicleBlockStereo_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x8261FF70
void vehicleBlockStereo_shared(VehicleBlockStereo* block, Entity* vehicle); // 0x82620008, plays the track it's on
void vehicleBlockStereo_shared_82620128(VehicleBlockStereo* block);         // 0x82620128, turns it off

const ObjectClass* VehicleBlockGyroscope_GetClass();                               // 0x8260E9B0
void vehicleBlockGyroscope_InitClass(VehicleBlockTable* table);                    // 0x8260E9F8
void vehicleBlockGyroscope_GetSize(ObjectSizes* sizes);                            // 0x8260E998
int32_t vehicleBlockGyroscope_Init(Object* object, const ObjCreateParams* params); // 0x8260EAA0
void vehicleBlockGyroscope_HandleMessage(Object* object, void* message);           // 0x8260EB60
int32_t vehicleBlockGyroscope_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                              int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8260EBD0
void vehicleBlockGyroscope_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                             GameWorld* world);                    // 0x8260EC50
void vehicleBlockGyroscope_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x8260ECE0
void vehicleBlockGyroscope_InitClass_callback_8260EED8(VehicleBlock* block, Entity* vehicle,
                                                       int32_t index); // 0x8260EED8, slot 18
void vehicleBlockGyroscope_InitClass_callback_8260EF10(VehicleBlock* block, Entity* vehicle,
                                                       int32_t index); // 0x8260EF10, slot 19
void vehicleBlockGyroscope_SetSpinSlider(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                         Vec4* position); // 0x8260EF38

const ObjectClass* VehicleBlockSpotlight_GetClass();                               // 0x8261E888
void vehicleBlockSpotlight_InitClass(VehicleBlockTable* table);                    // 0x8261E8D0
void vehicleBlockSpotlight_GetSize(ObjectSizes* sizes);                            // 0x8261E870
int32_t vehicleBlockSpotlight_Init(Object* object, const ObjCreateParams* params); // 0x8261E9C0
void vehicleBlockSpotlight_InitClass_callback_82265DA0(Object* object, void* message); // 0x82265DA0, its messages
int32_t vehicleBlockSpotlight_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags); // 0x8261EA30
void vehicleBlockSpotlight_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261EAD0
void vehicleBlockSpotlight_Slot7(VehicleBlock* block, Entity* vehicle, float dt); // 0x821C0070
void vehicleBlockSpotlight_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x8261EB40
void vehicleBlockSpotlight_Slot10(VehicleBlock* block, Entity* vehicle,
                                  GameWorld* world); // 0x8261EB98
void vehicleBlockSpotlight_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261EBF8
void vehicleBlockSpotlight_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261EC40
void vehicleBlockSpotlight_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x8261EC50
// Turns it on or off, with a sound when that changes it and sound is set.
void vehicleBlockSpotlight_SetOn(VehicleBlockSpotlight* block, Entity* vehicle, bool on, bool sound); // 0x8261EC88
