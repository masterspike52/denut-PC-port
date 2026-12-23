#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

struct Effect;
class EffectInstance;

// Blocks that do one thing for their vehicle: vehicleBlockDetacher, Chameleon, SmokeSphere, Replenisher and
// LiquidSquirter.

struct VehicleBlockDetacherParams : VehicleBlockParams
{
    int32_t pointModelValue;        // 0x3C0, the block's
    float pushStrength;             // 0x3C4, likewise
    Entity_1390_Record detachSound; // 0x3C8, the sound as it lets go
    Entity_1390_Record emptySound;  // 0x408, and as it has nothing to
};
static_assert(sizeof(VehicleBlockDetacherParams) == 0x448);

// A detacher, 1328 bytes on the Xbox.
struct VehicleBlockDetacher : VehicleBlock
{
    int32_t pointModelValue; // 0x480, the model value of the point it lets go at
    float pushStrength;      // 0x484, how hard it pushes the two apart
    int32_t soundPlays;      // 0x488, set while its sound plays
    int32_t stepsUntilCheck; // 0x48C, the steps until it sees what came off
    int32_t pointIsJoined;   // 0x490, set while its point is joined
    VehicleBlock* detachedBlock;           // 0x494, the block it let go of
    Entity* detachedVehicle;               // 0x498, the vehicle that has it now
    VehicleBlockPoint* point;              // 0x49C, its point, or null
    Entity_1390_Handle* detachSoundHandle; // 0x4A0
    Entity_1390_Record detachSound;        // 0x4A4
    Entity_1390_Handle* emptySoundHandle;  // 0x4E4
    Entity_1390_Record emptySound;         // 0x4E8
};

struct VehicleBlockChameleonParams : VehicleBlockParams
{
    float chargeTime;                     // 0x3C0, how long its charge lasts
    Entity_1390_Record onSound;           // 0x3C4
    Entity_1390_Record offSound;          // 0x404
    Entity_1390_Record rechargeSound;     // 0x444
    Entity_1390_Record lightOnSounds[5];  // 0x484
    Entity_1390_Record lightOffSounds[5]; // 0x5C4
    float rechargeTime;                   // 0x704, how long it takes to come back
};
static_assert(sizeof(VehicleBlockChameleonParams) == 0x708);

// A chameleon, 2064 bytes on the Xbox.
struct VehicleBlockChameleon : VehicleBlock
{
    int32_t isOn;       // 0x480, set while it's on
    float charge;       // 0x484, its charge, up to 1
    float drainRate;    // 0x488, how fast that goes
    float rechargeRate; // 0x48C, and comes back
    Entity_1390_Handle* onSoundHandle;           // 0x490, while it's on
    Entity_1390_Handle* offSoundHandle;          // 0x494, as it goes off
    Entity_1390_Handle* rechargeSoundHandle;     // 0x498, as it recharges
    Entity_1390_Handle* lightOnSoundHandles[5];  // 0x49C, as each of its lights comes on
    Entity_1390_Handle* lightOffSoundHandles[5]; // 0x4B0, and goes out
    Entity_1390_Record onSound;                  // 0x4C4
    Entity_1390_Record offSound;                 // 0x504
    Entity_1390_Record rechargeSound;            // 0x544
    Entity_1390_Record lightOnSounds[5];         // 0x584
    Entity_1390_Record lightOffSounds[5];        // 0x6C4
    int32_t needsRecharge;                       // 0x804, set as it comes on, cleared as it's full
};

struct VehicleBlockSmokeSphereParams : VehicleBlockParams
{
    AssetId effectAsset;               // 0x3C0, its effect
    float effectTime;                  // 0x3C4, how long that lasts
    float rechargeTime;                // 0x3C8, how long it takes to recharge
    float effectOffset[3];             // 0x3CC, where on the block the effect is
    Entity_1390_Record smokeSound;     // 0x3D8
    Entity_1390_Record rechargeSound;  // 0x418
    Entity_1390_Record rechargedSound; // 0x458
    float spinAcceleration;            // 0x498 to 0x4A0, the block's, in turns a minute
    float topSpinSpeed;                // 0x49C
    float spinDeceleration;            // 0x4A0
};
static_assert(sizeof(VehicleBlockSmokeSphereParams) == 0x4A4);

// A smoke sphere, 1440 bytes on the Xbox.
struct VehicleBlockSmokeSphere : VehicleBlock
{
    Effect* effect;      // 0x480, its effect while it lasts
    AssetId effectAsset; // 0x484
    float effectTime;    // 0x488, how long that lasts
    float rechargeTime;  // 0x48C, how long it takes to recharge
    float timeLeft;      // 0x490, what is left of the two
    alignas(16) Vec4 effectOffset; // 0x4A0, where on the block the effect is
    int32_t buttonIsHeld; // 0x4B0, set while its button is held
    Entity_1390_Handle* smokeSoundHandle;     // 0x4B4, as it smokes
    Entity_1390_Record smokeSound;            // 0x4B8
    Entity_1390_Handle* rechargeSoundHandle;  // 0x4F8, as it recharges
    Entity_1390_Record rechargeSound;         // 0x4FC
    Entity_1390_Handle* rechargedSoundHandle; // 0x53C, once it has
    Entity_1390_Record rechargedSound;        // 0x540
    int32_t spinBone;       // 0x580, its bone of role 77, 255 for none
    float spinAcceleration; // 0x584, how fast that takes up its turning, in radians
    float topSpinSpeed;     // 0x588, its top speed
    float spinDeceleration; // 0x58C, how fast it slows down
    float spinSpeed;        // 0x590, its speed
    float spinAngle;        // 0x594, its angle
};

struct VehicleBlockReplenisherParams : VehicleBlockParams
{
    float refillShare;        // 0x3C0, both the block's, in percent
    float startBelowShare;    // 0x3C4
    float unk3C8;             // 0x3C8, its unk488
    Entity_1390_Record sound; // 0x3CC
};
static_assert(sizeof(VehicleBlockReplenisherParams) == 0x40C);

// A bone a replenisher turns: what its hook takes.
struct VehicleBlockReplenisherBone
{
    uint16_t bone; // 255 for none
    int32_t axis;  // 0x04, as Matrix_RotationAxis takes it
    float angle;   // 0x08
    float speed;   // 0x0C
};

// A replenisher, 1296 bytes on the Xbox.
struct VehicleBlockReplenisher : VehicleBlock
{
    float refillShare;     // 0x480, the part of a full load it gives back a second
    float startBelowShare; // 0x484, the part fuel or ammo must be under for it to start
    float unk488;          // 0x488, its params' unk3C8
    float turnTimeLeft;    // 0x48C, how long its bones still turn, 1 while it gives any
    int32_t unk490;        // 0x490, 3
    int32_t givesAmmo;     // 0x494, set while it gives ammo
    int32_t givesFuel;     // 0x498, set while it gives fuel
    Entity_1390_Handle* soundHandle; // 0x49C
    Entity_1390_Record sound;        // 0x4A0
    VehicleBlockReplenisherBone firstBone;  // 0x4E0, of role 77
    VehicleBlockReplenisherBone secondBone; // 0x4F0, of role 78
    int32_t bonesTurn; // 0x500, set in the state its bones turn in
};

struct VehicleBlockLiquidSquirterParams : VehicleBlockParams
{
    float minSquirtTime; // 0x3C0 to 0x3C8, the block's
    float tankTime;      // 0x3C4
    float tankShowTime;  // 0x3C8
    int32_t unk3CC;      // 0x3CC, the block's unk480
    Entity_1390_Record squirtSound; // 0x3D0
    Entity_1390_Record fillSound;   // 0x410
    Entity_1390_Record landSound;   // 0x450
    Entity_1390_Record emptySound;  // 0x490
    float reach;     // 0x4D0, the block's
    float hitRadius; // 0x4D4, likewise
};
static_assert(sizeof(VehicleBlockLiquidSquirterParams) == 0x4D8);

// A liquid squirter, 1536 bytes on the Xbox.
struct VehicleBlockLiquidSquirter : VehicleBlock
{
    int32_t unk480;       // 0x480
    float liquid;         // 0x488, the liquid left, up to 1
    float shownLiquid;    // 0x48C, that as its tank shows it
    float shownFillRate;  // 0x490, how fast shownLiquid follows
    int32_t switchState;  // 0x498, set while its button is held
    float squirtTime;     // 0x49C, how long it has squirted
    float minSquirtTime;  // 0x4A0, the least it does so for
    float tankTime;       // 0x4A4, how long a full tank lasts
    float drainRate;      // 0x4A8, 1 over that
    float tankShowTime;   // 0x4AC, how long the tank takes to show full
    float reach;          // 0x4B0, how far it reaches
    float hitRadius;      // 0x4B4, the radius it hits in
    int32_t isInFlubber;  // 0x4B8, set while it's in flubber
    Effect* liquidEffect; // 0x4BC, its first "liquidEffect"
    Entity_1390_Handle* squirtSoundHandle; // 0x4C0, as it squirts
    Entity_1390_Handle* fillSoundHandle;   // 0x4C4, as it fills up
    Entity_1390_Handle* landSoundHandle;   // 0x4C8, where the liquid lands
    Entity_1390_Handle* emptySoundHandle;  // 0x4CC, as it's pressed empty
    Entity_1390_Record squirtSound;        // 0x4D0
    Entity_1390_Record fillSound;          // 0x510
    Entity_1390_Record landSound;          // 0x550
    Entity_1390_Record emptySound;         // 0x590
    float landSoundTimeLeft;   // 0x5D0, how long landSoundHandle plays on
    alignas(16) Vec4 landPosition; // 0x5E0, where the liquid landed
    Effect* tankEffect; // 0x5F0, its "liquidTank"
    EffectInstance* tankInstance; // 0x5F4, that one's instance
};

const ObjectClass* VehicleBlockDetacher_GetClass();                                // 0x8260A0A8
void vehicleBlockDetacher_InitClass(VehicleBlockTable* table);                     // 0x8260A0F0
void vehicleBlockDetacher_GetSize(ObjectSizes* sizes);                             // 0x8260A090
int32_t vehicleBlockDetacher_Init(Object* object, const ObjCreateParams* params);  // 0x8260A198
void vehicleBlockDetacher_HandleMessage(Object* object, void* message);            // 0x8260A358
int32_t vehicleBlockDetacher_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                             int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8260A468
void vehicleBlockDetacher_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                            GameWorld* world);                    // 0x8260A508
void vehicleBlockDetacher_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x8260A578
void vehicleBlockDetacher_InitClass_callback_8260A900(VehicleBlock* block, Entity* vehicle,
                                                      float dt); // 0x8260A900, slot 8
void vehicleBlockDetacher_InitClass_callback_8260AAB8(VehicleBlock* block, Entity* vehicle,
                                                      int32_t index); // 0x8260AAB8, slot 18
int32_t vehicleBlockDetacher_InitClass_callback_8260AB68(VehicleBlock* block,
                                                         Entity* vehicle); // 0x8260AB68, slot 24

const ObjectClass* VehicleBlockChameleon_GetClass();                               // 0x826069A8
void vehicleBlockChameleon_InitClass(VehicleBlockTable* table);                    // 0x826069F0
void vehicleBlockChameleon_GetSize(ObjectSizes* sizes);                            // 0x82606990
int32_t vehicleBlockChameleon_Init(Object* object, const ObjCreateParams* params); // 0x82606AC8
void vehicleBlockChameleon_HandleMessage(Object* object, void* message);           // 0x82606BC8
int32_t vehicleBlockChameleon_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                              int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82606C80
void vehicleBlockChameleon_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                             GameWorld* world);                    // 0x82606D98
void vehicleBlockChameleon_Update(VehicleBlock* block, Entity* vehicle, float dt); // 0x82606E78
void vehicleBlockChameleon_InitClass_callback_82607140(VehicleBlock* block,
                                                       Entity* vehicle); // 0x82607140, slot 17
void vehicleBlockChameleon_InitClass_callback_826071A8(VehicleBlock* block, Entity* vehicle,
                                                       int32_t index); // 0x826071A8, slot 18
void vehicleBlockChameleon_InitClass_callback_826071F0(VehicleBlock* block, Entity* vehicle,
                                                       int32_t* pair); // 0x826071F0, slot 20
void vehicleBlockChameleon_InitClass_callback_826073A8(VehicleBlock* block, Entity* vehicle,
                                                       int32_t* pair); // 0x826073A8, slot 21
int32_t vehicleBlockChameleon_InitClass_callback_826071B0(VehicleBlock* block,
                                                          Entity* vehicle); // 0x826071B0, slot 24
void vehicleBlockChameleon_shared(VehicleBlock* block, Entity* vehicle); // 0x826073C0, puts it on when full
void vehicleBlockChameleon_SetRechargeSliders(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                              Vec4* position); // 0x82607560
int32_t vehicleBlockChameleon_shared_82607608(VehicleBlock* block, Entity* vehicle,
                                              uint32_t unk); // 0x82607608, off; 0 if it wasn't on
void vehicleBlockChameleon_shared_helper(VehicleBlock* block, Entity* vehicle); // 0x826076C0

const ObjectClass* VehicleBlockSmokeSphere_GetClass();                               // 0x8261C9E0
void vehicleBlockSmokeSphere_InitClass(VehicleBlockTable* table);                    // 0x8261CA28
void vehicleBlockSmokeSphere_GetSize(ObjectSizes* sizes);                            // 0x8261C9C8
int32_t vehicleBlockSmokeSphere_Init(Object* object, const ObjCreateParams* params); // 0x8261CAE8
void vehicleBlockSmokeSphere_HandleMessage(Object* object, void* message);           // 0x8261CC08
int32_t vehicleBlockSmokeSphere_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                      int32_t rotation, uint32_t* shift, uint32_t flags); // 0x8261CCA0
void vehicleBlockSmokeSphere_Slot6(VehicleBlock* block, Entity* vehicle,
                                   GameWorld* world);                                     // 0x8261CD68
void vehicleBlockSmokeSphere_Slot7(VehicleBlock* block, Entity* vehicle, float dt);       // 0x8261CE08
void vehicleBlockSmokeSphere_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261D0D0
void vehicleBlockSmokeSphere_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8261D0E0
void vehicleBlockSmokeSphere_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x8261D128
void vehicleBlockSmokeSphere_Slot21(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x8261D1E0
int32_t vehicleBlockSmokeSphere_Slot24(VehicleBlock* block, Entity* vehicle);             // 0x8261D0F0
void Group8261D1F8(const VehicleBlock* block, Vec4* position, Vec4* direction); // 0x8261D1F8, its effect's
void UsesStr_smokeSphere_callback(Effect* effect, void* context); // 0x8261D578, as its effect ends
void vehicleBlockSmokeSphere_SpawnSmoke(VehicleBlock* block, GameWorld* world); // 0x8261D688
void vehicleBlockSmokeSphere_UpdateRechargeProp(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                                Vec4* position); // 0x8261D770
void UsesStr_internalSmoke_helper(VehicleBlock* block, Entity* vehicle);         // 0x8261D828
void vehicleBlockSmokeSphere_RemoveSmoke(VehicleBlock* block, GameWorld* world); // 0x8261D8F8

const ObjectClass* VehicleBlockReplenisher_GetClass();                               // 0x82618B20
void VehicleBlockReplenisher_GetSize(ObjectSizes* sizes);                            // 0x82618B08
int32_t VehicleBlockReplenisher_Init(Object* object, const ObjCreateParams* params); // 0x82618BC8
int32_t VehicleBlockReplenisher_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                      int32_t rotation, uint32_t* shift, uint32_t flags); // 0x82618DE0
void VehicleBlockReplenisher_Slot6(VehicleBlock* block, Entity* vehicle,
                                   GameWorld* world);                                 // 0x82618EB0
void VehicleBlockReplenisher_Slot7(VehicleBlock* block, Entity* vehicle, float dt);   // 0x82618F70
void VehicleBlockReplenisher_Slot17(VehicleBlock* block, Entity* vehicle);            // 0x826191A8
void VehicleBlockReplenisher_GetClass_callback_helper(VehicleBlock* block, float dt); // 0x826191B8, its bones

const ObjectClass* VehicleBlockLiquidSquirter_GetClass();                               // 0x82614298
void vehicleBlockLiquidSquirter_InitClass(VehicleBlockTable* table);                    // 0x826142E0
void vehicleBlockLiquidSquirter_GetSize(ObjectSizes* sizes);                            // 0x82614280
int32_t vehicleBlockLiquidSquirter_Init(Object* object, const ObjCreateParams* params); // 0x826143E0
void vehicleBlockLiquidSquirter_HandleMessage(Object* object, void* message);           // 0x826144F0
int32_t vehicleBlockLiquidSquirter_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                         int32_t rotation, uint32_t* shift, uint32_t flags); // 0x826145E8
void vehicleBlockLiquidSquirter_Slot6(VehicleBlock* block, Entity* vehicle,
                                      GameWorld* world);                                     // 0x826146D8
void vehicleBlockLiquidSquirter_Slot7(VehicleBlock* block, Entity* vehicle, float dt);       // 0x82614B90
void vehicleBlockLiquidSquirter_Slot8(VehicleBlock* block, Entity* vehicle, float dt);       // 0x82614780
void vehicleBlockLiquidSquirter_Slot17(VehicleBlock* block, Entity* vehicle);                // 0x82614D50
void vehicleBlockLiquidSquirter_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x82614D68
void vehicleBlockLiquidSquirter_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x82614D78
void vehicleBlockLiquidSquirter_Slot21(VehicleBlock* block, Entity* vehicle, int32_t* pair); // 0x82614DD0
int32_t vehicleBlockLiquidSquirter_Slot24(VehicleBlock* block, Entity* vehicle);             // 0x82614D88
void vehicleBlockLiquidSquirter_UpdateLiquidEffect(Entity* vehicle, VehicleBlock* block);    // 0x82614E68
void UsesStr_water_squirter_refill_amount(Entity* vehicle, VehicleBlock* block);             // 0x826150E8
void vehicleBlockLiquidSquirter_InitClass_callback_82615290(Entity_1390_Handle* handle, int32_t index,
                                                            VehicleBlock* block,
                                                            Vec4* position); // 0x82615290
