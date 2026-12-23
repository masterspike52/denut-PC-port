#pragma once

#include <cstdint>

#include "game/vehicle_block_class.h"
#include "game/vehicle_block_sounds.h"

struct AvatarProjectile;
struct TargetBox;
struct LevelDisplay;

// The vehicle block classes that fire projectiles: vehicleBlockWeapon, type 278.

struct VehicleBlockWeaponParams : VehicleBlockParams
{
    AssetId projectileAsset; // 0x3C0, its projectiles' params
    float recoil;            // 0x3C4, its recoil
    float minShotDelay;      // 0x3C8, the least time between shots
    float maxShotDelay;      // 0x3CC, and the most, never below the least
    float ammoPerShot;       // 0x3D0, the ammo a shot takes
    int32_t unk3D4;          // 0x3D4
    int32_t disabledByEmp;   // 0x3D8, set, it won't fire while the vehicle has flag 1
    int32_t findsTargets;    // 0x3DC, set, it takes flag 2: it finds and fires at targets by itself
    float targetRange;       // 0x3E0, how far it looks for them
    int32_t firesWhileHeld;  // 0x3E4, set, it fires on while the trigger is held
    float maxBurstTime;      // 0x3E8, how long at the most
    float pitchOrigin[3]; // 0x3EC, the point its pitch is measured from
    float minPitch;   // 0x3F8, its least pitch in degrees, where it starts
    float maxPitch;   // 0x3FC, and most
    float yawSpeed;   // 0x400, how fast its yaw turns, in degrees
    float pitchSpeed; // 0x404, and its pitch
    Entity_1390_Record sounds[5]; // 0x408, its sounds
    int32_t weaponKind;           // 0x548, its kind; 10 gives flag 0x800
    int32_t spinsWhileFiring;     // 0x54C, set, its bones 77 and 78 spin while it fires
    float spinAcceleration;       // 0x550, how fast they speed up, in turns a minute
    float topSpinSpeed;           // 0x554, how fast at the most
    float spinDeceleration;       // 0x558, and stop
    int32_t spinsWithDriver;      // 0x55C, set, they spin while someone sits at the vehicle's kind 2 part
    float drivenSpinAcceleration; // 0x560, likewise
    float drivenTopSpinSpeed;     // 0x564
    float drivenSpinDeceleration; // 0x568
    float fireAnimationHoldTime;  // 0x56C, how long its firing animation is held
    int32_t bonesAim;             // 0x570, set, two bones pitch and the first yaws
    float shotHoldTime;           // 0x574, how long a shot waits, held on the block
    float aiAngle;                // 0x578, in degrees
    float aiRange;                // 0x57C
    int32_t firesAlongY;          // 0x580, set, it fires along its point's y axis
    int32_t unk584;               // 0x584, set, it takes flag 0x200: the vehicle's flag 2 doesn't stop it
    int32_t unk588;               // 0x588, and 0x400: nor does its probeIdFlags entry
    int32_t fitsFireAnimation;    // 0x58C, set, its firing animation plays in the time between shots
    int32_t aimsByCrosshair;      // 0x590, set, it takes flag 0x80 and its gunner aims it by the crosshair
    int32_t keepsOwnState;        // 0x594, set, its state is only its own to change
    int32_t opensToFire;          // 0x598, set, it opens before it fires and closes after
    AssetId shotRumble;           // 0x59C, a rumble for each shot
};
static_assert(sizeof(VehicleBlockWeaponParams) == 0x5A0);

// What turns a weapon's bone: the axis, 0 to 2, and the angle.
struct VehicleBlockWeaponBone
{
    int32_t axis;
    float angle; // 0x04
};

// A weapon, 2160 bytes on the Xbox. What other code reads of it, aimOrigin to remoteProjectiles, is in VehicleBlock.
struct VehicleBlockWeapon : VehicleBlock
{
    AssetId projectileAsset; // 0x480, its params'
    int32_t weaponKind;      // 0x484, its kind
    float recoil;            // 0x488, its recoil
    int32_t triggerIsHeld;   // 0x48C, set while its trigger is held
    int32_t shotLeftToOther; // 0x490, set when a shot was left to another machine
    int32_t unk494;          // 0x494
    int32_t disabledByEmp;   // 0x498
    Entity_1390_Record sounds[5]; // 0x49C, its sounds
    Entity_1390_Handle* shotSoundHandle;      // 0x5DC, a shot's
    Entity_1390_Handle* emptySoundHandle;     // 0x5E0, having nothing to fire
    Entity_1390_Handle* turnSoundHandle;      // 0x5E4, its turning
    Entity_1390_Handle* explosionSoundHandle; // 0x5E8, its projectiles' explosions
    Entity_1390_Handle* readySoundHandle;     // 0x5EC, played while someone could fire it
    float emptySoundDelay;    // 0x5F0, how long until emptySoundHandle plays again
    float turnSoundTimeLeft;  // 0x5F4, how long turnSoundHandle plays on
    float smoothedYawSpeed;   // 0x5F8, how fast its yaw turns, smoothed
    float smoothedPitchSpeed; // 0x5FC, and its pitch
    alignas(16) Vec4 explosionPosition; // 0x600, where a projectile exploded
    float explosionSoundTimeLeft;  // 0x610, how long explosionSoundHandle plays on
    uint32_t spinBone;             // 0x614, a bone that spins, 255 for none
    uint32_t secondSpinBone;       // 0x618, and a second
    float spinSpeed;               // 0x61C, how fast
    float spinAcceleration;        // 0x620
    float topSpinSpeed;            // 0x624
    float spinDeceleration;        // 0x628
    float spinAngle;               // 0x630, how far
    uint32_t drivenSpinBone;       // 0x634, the bones that spin with a driver
    uint32_t secondDrivenSpinBone; // 0x638
    float drivenSpinSpeed;         // 0x63C
    float drivenSpinAcceleration;  // 0x640
    float drivenTopSpinSpeed;      // 0x644
    float drivenSpinDeceleration;  // 0x648
    float drivenSpinAngle;         // 0x64C
    uint32_t pitchBone;            // 0x660, the bone that pitches
    uint32_t secondPitchBone;      // 0x664, a second that does
    uint32_t yawBone;              // 0x66C, and the one that yaws
    alignas(16) Vec4 pitchOrigin; // 0x680, its params'
    float ammoPerShot;      // 0x698, the ammo a shot takes
    float shotDelay;        // 0x69C, how long until it can fire again
    float minShotDelay;     // 0x6A0
    float maxShotDelay;     // 0x6A4
    float heldShotTimeLeft; // 0x6A8, how long until the held shot leaves
    TargetBox* heldShotTarget; // 0x6AC, that shot's target
    float shotHoldTime;    // 0x6B0
    AvatarProjectile* heldProjectile; // 0x6B4, the projectile held for it
    int32_t givesRecoil;  // 0x6BC, set for the next step to give the recoil
    alignas(16) Vec4 recoilImpulse; // 0x6C0, that impulse
    Vec4 recoilPoint;  // 0x6D0, and where
    float targetRange; // 0x6E0
    TargetBox* target; // 0x6E4, its target
    int32_t firesWhileHeld; // 0x6EC
    float maxBurstTime;     // 0x6F0
    float burstTime;        // 0x6F4, how long it has fired on
    VehicleBlockWeaponBone yawHook;       // 0x778, yawBone's
    VehicleBlockWeaponBone pitchHook;     // 0x780, pitchBone's
    VehicleBlockWeaponBone lowPitchHook;  // 0x788, pitchBone's with secondPitchBone set: the pitch below 0
    VehicleBlockWeaponBone highPitchHook; // 0x790, and secondPitchBone's: that above
    float fireAnimationHoldTime; // 0x7A0
    float fireAnimationTimeLeft; // 0x7A4, how long its firing animation is still held
    int32_t firesAlongY;         // 0x7A8
    float aiAngle;               // 0x7AC
    float aiRange;               // 0x7B0
    int32_t fitsFireAnimation;   // 0x7B4
    int32_t keepsOwnState;       // 0x7B8
    int32_t opensToFire;         // 0x7BC
    int32_t aimsByCrosshair;     // 0x7C0
    Entity* crosshairAimer;      // 0x7C4, who aims it by the crosshair
    int32_t hasCrosshairPoint;   // 0x7C8, set while crosshairPoint is where that points
    alignas(16) Vec4 crosshairPoint; // 0x7D0
    Vec4 muzzlePosition;      // 0x7E0, where its shots leave from
    Vec4 muzzleDirection;     // 0x7F0, the way they go
    Vec4 muzzleRotation;      // 0x800, and their rotation
    Vec4 lastMuzzlePosition;  // 0x810, the three a step ago
    Vec4 lastMuzzleDirection; // 0x820
    Vec4 lastMuzzleRotation;  // 0x830
    Vec4 muzzleVelocity;      // 0x840, muzzlePosition's velocity
    int32_t hasMuzzle;        // 0x850, set when its model has the point
    int32_t muzzleWasSought;  // 0x854, set once it was looked for
    AssetId shotRumble;       // 0x860, its params'
};

const ObjectClass* VehicleBlockWeapon_GetClass();                           // 0x82625018
void vehicleBlockWeapon_InitClass(VehicleBlockTable* table);                // 0x82625060
void vehicleBlockWeapon_GetSize(ObjectSizes* sizes);                        // 0x82625000
int32_t vehicleBlockWeapon_Init(Object* object, const ObjCreateParams* params); // 0x826251E8
void vehicleBlockWeapon_Destroy(Object* object);                            // 0x826257A0
void vehicleBlockWeapon_InitClass_callback_82260C08(Object* object, void* message); // 0x82260C08, its messages
MultiplayerObject* vehicleBlockWeapon_Slot4(MultiplayerSession* party);         // 0x82625130
int32_t vehicleBlockWeapon_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags);          // 0x82625810
void vehicleBlockWeapon_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world); // 0x82625B40
void vehicleBlockWeapon_InitClass_callback(VehicleBlock* block, Entity* vehicle, float dt); // 0x821D0B30, slot 7
void vehicleBlockWeapon_Slot8(VehicleBlock* block, Entity* vehicle, float dt); // 0x82625E28
void vehicleBlockWeapon_Slot13(VehicleBlock* block, Entity* vehicle); // 0x82625D50
void vehicleBlockWeapon_Slot14(VehicleBlock* block, Entity* vehicle); // 0x82625DD0
void vehicleBlockWeapon_Slot18(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x82625F18
void vehicleBlockWeapon_Slot19(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x82625F28
int32_t vehicleBlockWeapon_Slot24(VehicleBlock* block, Entity* vehicle); // 0x82625F38

void UsesStr_servo_yaw_826261A0(Entity_1390_Handle* handle, int32_t index, VehicleBlock* block,
                                Vec4* position); // 0x826261A0
void vehicleBlockWeapon_InitClass_callback_821D0B20(Entity_1390_Handle* handle, int32_t index,
                                                    VehicleBlock* block, Vec4* position); // 0x821D0B20

bool vehicleBlockWeapon_shared(const VehicleBlockWeapon* block); // 0x82625FD0, whether it can fire now
bool vehicleBlockWeapon_shared_826265B0(Entity* vehicle, VehicleBlockWeapon* block,
                                        float dt); // 0x826265B0, fires it, or holds a projectile for shotHoldTime
void vehicleBlockWeapon_shared_helper(MultiplayerObject* net); // 0x826282B8, counts the shot for the other machines
// Moves the field's value one on, going round past its greatest.
void Common_util_826171E8(class NetField* field); // 0x826171E8
AvatarProjectile* vehicleBlockWeapon_shared_826266E8(Entity* vehicle, VehicleBlockWeapon* block, float dt,
                                                     bool held); // 0x826266E8, null when nothing left
AvatarProjectile* vehicleBlockWeapon_shared_helper_82626268(VehicleBlockWeapon* block, Entity* vehicle,
                                                            TargetBox* target, int32_t online,
                                                            const Vec4& position, const Vec4& rotation,
                                                            const Vec4& direction,
                                                            const Vec4& velocity); // 0x82626268, launches one
void vehicleBlockWeapon_shared_helper_82626E08(Entity* vehicle, VehicleBlockWeapon* block, AvatarProjectile* projectile,
                                               float dt, bool held, const Vec4& position,
                                               const Vec4& direction); // 0x82626E08, a shot's effects and recoil
void UsesStr_fireParticles(Entity* vehicle, VehicleBlock* block); // 0x826270A8
void vehicleBlockWeapon_shared_82626FF8(Entity* vehicle, VehicleBlockWeapon* block,
                                        const Vec4* position);      // 0x82626FF8, it had nothing to fire
void vehicleBlockWeapon_shared_82627230(VehicleBlockWeapon* block); // 0x82627230, its firing animation
void vehicleBlockWeapon_CreateProjectiles(VehicleBlockWeapon* block, Entity* vehicle); // 0x82627368, once
void vehicleBlockWeapon_InitClass_callback_helper_82627508(Entity* vehicle, VehicleBlockWeapon* block,
                                                           float dt);  // 0x82627508, its firing spin
void vehicleBlockWeapon_InitClass_callback_helper_82627688(VehicleBlockWeapon* block, float dt); // 0x82627688
void vehicleBlockWeapon_InitClass_callback_helper_82627788(VehicleBlockWeapon* block, float dt); // 0x82627788
// Where a weapon's shots leave from, by the next of its points 19 to 22 its model has from firePoint on.
int32_t entityMindHuman_util_8225E700(VehicleBlock* block, Vec4* position, Vec4* direction, Vec4* rotation,
                                      const Vec4* axis);                              // 0x8225E700
void vehicleBlockWeapon_InitClass_callback_helper_826278E0(VehicleBlockWeapon* block); // 0x826278E0, places aimOrigin
void vehicleBlockWeapon_shared_82627B40(Entity* vehicle, VehicleBlockWeapon* block);   // 0x82627B40, stops its sounds
void vehicleBlockWeapon_InitClass_callback_helper_82627BD8(Entity* vehicle,
                                                           VehicleBlockWeapon* block); // 0x82627BD8, by the crosshair
// The player's shown cursor on screen; with centred set, from its middle and over its height.
int32_t vehicleBlockWeapon_InitClass_callback_helper_8255A700(const LevelDisplay* cursors,
                                                              const Entity* player, float* out,
                                                              int32_t centred); // 0x8255A700
void vehicleBlockWeapon_InitClass_callback_helper_82628038(Entity* vehicle,
                                                           VehicleBlockWeapon* block); // 0x82628038, sets crosshairPoint
void vehicleBlockWeapon_InitClass_callback_helper_823A8320(const float* point, float depth,
                                                           Vec4* out); // 0x823A8320, a screen point in the world
bool vehicleBlockWeapon_InitClass_callback_helper(VehicleBlock* block); // 0x82550120, whether it hits its own vehicle
