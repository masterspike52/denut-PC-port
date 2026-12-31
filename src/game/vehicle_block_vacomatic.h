#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

struct Array;

// A vacuum: it sucks up what's in front of it, and after a while blows it out of its other end.

struct VehicleBlockVacomaticParams : VehicleBlockParams
{
    char takeInCallout[0x40];         // 0x3C0, the callout as it takes something in
    char blowOutCallout[0x40];        // 0x400, and as it blows it out
    BlockSoundRecord onSound;       // 0x440, the block's sounds
    BlockSoundRecord secondOnSound; // 0x480
    BlockSoundRecord blockedSound;  // 0x4C0
    BlockSoundRecord offSound;      // 0x500
    float blowOutSpeed;               // 0x540, how fast what it blows out goes
    float unk544;                     // 0x544
    float pullBoxSize[3];             // 0x548, the size of the box what's in is pulled
    float takeInBoxSize[3];           // 0x554, and in is taken in
    float freeBoxSize[3];             // 0x560, and of the box that has to be free behind it
    float freeBoxDistance;            // 0x56C, how far behind that one is
    float holdTime;                   // 0x570, how long it keeps what it took in
};
static_assert(sizeof(VehicleBlockVacomaticParams) == 0x574);

// One of its heldEntities, what it took in.
struct VacomaticHeld
{
    Entity* entity; // 0x00
    float timeLeft; // 0x04, the time left until it's blown out
};

// One of its blowOutEffects, the effects of what it took in, 108 bytes on the Xbox.
struct VacomaticEffects
{
    CalloutEffects effects; // 0x00
    int32_t isRunning;      // 0x68, set while they run
};

// A vacomatic, 2096 bytes on the Xbox.
struct VehicleBlockVacomatic : VehicleBlock
{
    HavokReferencedObject* pullPhantom;      // 0x480, the phantom what's in is pulled
    HavokReferencedObject* takeInPhantom;    // 0x484, and in is taken in
    HavokReferencedObject* freePhantom;      // 0x488, and the one that has to be free
    HavokReferencedObject* pullShape;        // 0x48C, their shapes
    HavokReferencedObject* takeInShape;      // 0x490
    HavokReferencedObject* freeShape;        // 0x494
    int32_t takeInCallout;                   // 0x498, its params' callouts' ids
    int32_t blowOutCallout;                  // 0x49C
    int32_t suckPointKind;                   // 0x4A0, 19, the kind of its model's point it sucks at
    int32_t blowPointKind;                   // 0x4A4, 20, and the one it blows at
    Vec4 pullHalfSize;                       // 0x4B0, half of the shapes' sizes
    Vec4 takeInHalfSize;                     // 0x4C0
    Vec4 freeHalfSize;                       // 0x4D0
    Vec4 pullOffset;                         // 0x4E0, their middles from their points
    Vec4 takeInOffset;                       // 0x4F0
    Vec4 freeOffset;                         // 0x500
    Vec4 suckPosition;                       // 0x510, where point suckPointKind is
    Vec4 blowPosition;                       // 0x520, and blowPointKind
    Vec4 suckDirection;                      // 0x530, the ways they face
    Vec4 blowDirection;                      // 0x540
    BlockSoundHandle* onSoundHandle;       // 0x550, the sounds while it's on
    BlockSoundRecord onSound;              // 0x554
    BlockSoundHandle* secondOnSoundHandle; // 0x594
    BlockSoundRecord secondOnSound;        // 0x598
    BlockSoundHandle* blockedSoundHandle;  // 0x5D8, as it's blocked
    BlockSoundRecord blockedSound;         // 0x5DC
    BlockSoundHandle* offSoundHandle;      // 0x61C, as it's turned off
    BlockSoundRecord offSound;             // 0x620
    float blowOutSpeed;                      // 0x660, its params'
    float unk664;                            // 0x664, their unk544
    int32_t onRequests;                      // 0x668, how many turned it on
    Array* heldEntities;                     // 0x66C, VacomaticHeld entries
    float holdTime;                          // 0x670, its params'
    int32_t wasBlocked;                      // 0x674, isBlocked last step
    int32_t isBlocked;                       // 0x678, set while its other end is blocked
    float blockedVolume;                     // 0x67C, "vacuum_blocked_volume", in percent
    VacomaticEffects blowOutEffects[4];      // 0x680
};

const ObjectClass* VehicleBlockVacomatic_GetClass();                                // 0x82623198
void vehicleBlockVacomatic_InitClass(VehicleBlockTable* table);                     // 0x826231E0
void vehicleBlockVacomatic_GetSize(ObjectSizes* sizes);                             // 0x82623180
int32_t vehicleBlockVacomatic_Init(Object* object, const ObjCreateParams* params);  // 0x82623298
void vehicleBlockVacomatic_Destroy(Object* object);                                 // 0x826236D8
void vehicleBlockVacomatic_HandleMessage(Object* object, void* message);            // 0x82623828
int32_t vehicleBlockVacomatic_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags);               // 0x82623970
void vehicleBlockVacomatic_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82623A60
void vehicleBlockVacomatic_Update(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82623B08
void vehicleBlockVacomatic_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt);         // 0x82623D78
void vehicleBlockVacomatic_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82624820
void vehicleBlockVacomatic_LeaveWorld(VehicleBlock* block, Entity* vehicle,
                                  GameWorld* world);                     // 0x82624D28
void vehicleBlockVacomatic_OnDriverEntered(VehicleBlock* block, Entity* vehicle); // 0x82624DA8
void vehicleBlockVacomatic_OnDriverLeft(VehicleBlock* block, Entity* vehicle); // 0x82624E60
void vehicleBlockVacomatic_StopSounds(VehicleBlockVacomatic* vacomatic); // 0x82624F48, stops its sounds
