#pragma once

#include <cstddef>
#include <cstdint>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/body_actions.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/specospy_action.h"
#include "game/vehicle_block_sounds.h"
#include "game/worlds.h"

class GravityModifierAction; // 0x8211579C
class SpecospyAction;        // 0x8211598C
struct AvatarProjectile;
struct CollisionContact;
struct Effect;

// The buggies: ready-made vehicles an actor drives, flown by the Spec-O-Spy's action. Type 54, which derives from
// props, has what they share, and types 55 to 59 are the kinds.

// Entity::buggyKind.
constexpr uint32_t kBuggyCar = 0;
constexpr uint32_t kBuggyPlane = 1;
constexpr uint32_t kBuggyPolice = 2;
constexpr uint32_t kBuggyBoat = 3;
constexpr uint32_t kBuggyTrain = 4;

// A buggy's engineSoundState: its engine's sound is to start, runs, is to stop, or is off.
constexpr int32_t kBuggySoundStart = 0;
constexpr int32_t kBuggySoundRuns = 1;
constexpr int32_t kBuggySoundStop = 2;
constexpr int32_t kBuggySoundOff = 3;

constexpr uint8_t kBuggyNoSurface = 25;
constexpr uint8_t kBuggyWaterSurface = 7;
constexpr size_t kSpecospyParamsSize = 0xB0; // what a SpecospyAction copies to its specospyParams

// An entityAvatarBuggy, 3712 bytes on the Xbox. buggyKind, driver, hasTouchedTarget and buggyParts are the
// entity's, and props its props class's; the rest follow it.
struct AvatarBuggy : Entity
{
    WorldPad* driverPad;                    // 0xBC4, its driver's pad
    int32_t activeState;                    // 0xBC8, its active state, 0 to 3; it flies in 1 and 2
    int32_t engineSoundState;               // 0xBCC, a kBuggySound
    Entity* thrownDriver;                   // 0xBD4, the driver just thrown off, until it's pushed away
    Entity* intendedDriver;                 // 0xBD8, the gruntbot that means to drive it
    int32_t countsUnmovableContacts;                         // 0xBDC, set, a contact with flag 1 sets hasHitSomething
    int32_t countsAnyContact;               // 0xBE0, set, any contact does
    int32_t hasHitSomething;                // 0xBE4, set once it hit something that isn't a type 54
    int32_t isHeldInPlace;                  // 0xBEC, set while its actuator holds it where it was, its driver away
    int32_t soundsFullThrottle;             // 0xBF0, set, a plane's engine sounds as if at full throttle
    int32_t leavesWithDriver;               // 0xBF4, set, it leaves the world along with its driver
    int32_t throwsDriver;                   // 0xBF8, set, its driver is thrown off
    Vec4 throwOrigin;                       // 0xC00, what a thrown driver is pushed away from
    int32_t killsThrownGruntbot;            // 0xC10, set, a gruntbot thrown off runs its death routine
    float deathRoutineTime;                 // 0xC14, that message's value
    float throwDamageShare;                 // 0xC18, the share of its health a hit takes to throw its driver
    float throwImpulseScale;                // 0xC1C, scales the push by hitStrength
    float hitStrength;                      // 0xC20, how hard it was hit
    float outOfControlTime;                 // 0xC24, how long it's still out of control
    float knockTime;                        // 0xC28, what a knock adds to that
    float flyingUprightStrength;            // 0xC2C, how hard it's turned upright while it flies
    float uprightStrength;                  // 0xC30, and otherwise
    SpecospyAction* flightAction;           // 0xC34, the action that flies it
    GravityModifierAction* gravityModifier; // 0xC3C, its gravity modifier
    int32_t breaksUpWhenStuck;              // 0xC40, set, it goes once it has moved and then stayed somewhere
    int32_t checksStuck;                    // 0xC44, set to check for that
    int32_t isBreakingUp;                   // 0xC48, set as it goes
    float stuckRadius;                      // 0xC4C, how far it must move
    float stuckTime;                        // 0xC50, for how long it must stay
    float stuckTimeLeft;                    // 0xC54, what is left of that
    Vec4 stuckPosition;                     // 0xC60, where it stayed
    Vec4 halfExtents;                       // 0xC70, half its box; its y is how far its ground rays go
    float unkC80;                           // 0xC80, its height times -0.4
    HavokAabbPhantom* groundPhantom;        // 0xC84, what overlaps the ground rays
    int32_t hasGround;                      // 0xC88, set, there's ground or water below it
    float groundDistance;                   // 0xC8C, how far
    Vec4 groundPoint;                       // 0xC90, the point there
    Vec4 groundNormal;                      // 0xCA0, and its normal, up without ground
    uint8_t groundMaterial;                 // 0xCB0, the surface's material
    Vec4 groundBox[2];                      // 0xCC0, groundPhantom's box
    Vec4 groundRayStarts[3];                // 0xCE0, where the ground rays start from, in its space
    float centreOfMassDrop;                 // 0xD10, how low its centre of mass is set
    float ramStrength;                      // 0xD14
    int32_t canFire;                        // 0xD18, set, it can fire
    int32_t wantsToFire;                    // 0xD1C, set while its driver wants it to
    int32_t isInBurst;                      // 0xD20, set during a burst
    AssetId projectileParams;               // 0xD24, its projectile
    int32_t burstShotsFired;                // 0xD28, the shots of this burst
    int32_t burstShotCount;                 // 0xD2C, the shots of a burst
    float shotInterval;                     // 0xD30, the time between two shots
    float shotTimeLeft;                     // 0xD34, what is left of it
    float burstInterval;                    // 0xD38, the time between two bursts
    float burstTimeLeft;                    // 0xD3C, what is left of it
    float aimAngle;                         // 0xD40, the angle to its target it fires within
    float aimedTime;                        // 0xD44, for how long it has been within it
    float unkD48;                           // 0xD48
    int32_t projectileCount;                // 0xD4C, how many projectiles it keeps
    float fireRangeSquared;                 // 0xD50, the square of how far it fires, 0 for any distance
    InlineArray projectiles;                // 0xD54, its AvatarProjectile pointers
    int32_t holdsNoCarry;                   // 0xD68, set while it has raised its noCarryCount
    float throttleCosines[4];               // 0xD70, the cosines entityMoveSpecOSpy_GetControls's throttle goes by
    float minSpeed;                         // 0xD80, its least speed
    float topSpeed;                         // 0xD84, its top speed
    float maxPitch;                         // 0xD88, how far it pitches
    float unkD8C;                           // 0xD8C
    float unkD90;                           // 0xD90
    float unkD94;                           // 0xD94
    uint8_t flightActionParams[kSpecospyParamsSize]; // 0xD98, its action's params
    BlockSounds* sounds;               // 0xE48, its engine's sounds
    float engineKneeThrottle;          // 0xE4C, the throttle the engine's rise slows down at
    float engineLevelAtRest;           // 0xE50, what is sent for a throttle of 0
    float engineLevelBelowKnee;        // 0xE54, for engineKneeThrottle
    float engineLevelAboveKnee;        // 0xE58, past it
    float engineLevelAtFull;           // 0xE5C, and at 1
    float throttleFollowRate;          // 0xE60, how quickly a police buggy's smoothedThrottle follows its throttle
    float smoothedThrottle;            // 0xE64, its throttle, smoothed
    float sentThrottle;                // 0xE68, the "engine_throttle" sent last
    const AssetId* groundEffectAssets; // 0xE6C, an effect per material for the ground below it, or null
    Effect* groundEffect;              // 0xE70, the one that runs
    uint8_t groundEffectMaterial;      // 0xE74, the material it's for
    float groundEffectDelay;           // 0xE78, how soon it may change
};
// buggyKind to hasTouchedTarget are used along with the props class's fields.
static_assert(offsetof(Entity, buggyKind) >= offsetof(Entity, props) + sizeof(EntityAvatarPropsState));

struct AvatarBuggyParams : AvatarParams
{
    uint8_t propsParams[0xEC];   // 0x1C0, the props class's
    AssetId driverParams;        // 0x2AC, its driver, or 0
    AssetId driverStrategy;      // 0x2B0, what World_SpawnObjectFromAssetUnscaled takes with it, or 0
    int32_t killsThrownGruntbot; // 0x2B4
    float deathRoutineTime;      // 0x2B8
    float throwDamageShare;      // 0x2BC
    float throwImpulseScale;     // 0x2C0
    float knockTime;             // 0x2C4
    int32_t canFire;             // 0x2C8
    AssetId flightParams;        // 0x2CC, how it flies: ten floats, then its action's params
    float centreOfMassDrop;      // 0x2D0
    float flyingUprightStrength; // 0x2D4
    float uprightStrength;       // 0x2D8
    AssetId projectileParams;    // 0x2DC
    float fireRange;             // 0x2E0, how far it fires
    int32_t burstShotCount;      // 0x2E4
    float shotInterval;          // 0x2E8
    float burstInterval;         // 0x2EC
    float aimAngle;              // 0x2F0
    float unk2F4;                // 0x2F4, unkD48
    int32_t breaksUpWhenStuck;   // 0x2F8
    float stuckRadius;           // 0x2FC
    float stuckTime;             // 0x300
    AssetId groundEffectAssets;  // 0x304, or 0
};
static_assert(sizeof(AvatarBuggyParams) == 0x308);

inline AvatarBuggy* AsBuggy(Entity* entity)
{
    return static_cast<AvatarBuggy*>(entity);
}

const AvatarClass* EntityAvatarBuggy_GetClass();                               // 0x823FAA18
void entityAvatarBuggy_InitClass(AvatarClass* objectClass);                    // 0x823FAA60
void entityAvatarBuggy_GetSize(ObjectSizes* sizes);                            // 0x823FAA00
int32_t entityAvatarBuggy_Init(Object* object, const ObjCreateParams* params); // 0x823FAAE0
void entityAvatarBuggy_Destroy(Object* object);                                // 0x823FAD18
void entityAvatarBuggy_HandleMessage(Object* object, void* message);           // 0x823FAD90
MultiplayerObject* entityAvatarBuggy_CreateNetObject(MultiplayerSession* party);         // 0x823FD100
void entityAvatarBuggy_Step(Entity* entity, GameWorld* world);                // 0x821F4410
void entityAvatarBuggy_StepAfterPhysics(Entity* entity, GameWorld* world); // 0x8222BD18, its step 6

void entityAvatarBuggy_CreateSounds(AvatarBuggy* buggy); // 0x823FEDA0, makes its sounds
// Spawns its driver where entityAvatarBuggy_GetDriverSeat has it.
void entityAvatarBuggy_SpawnDriver(AvatarBuggy* buggy, const AvatarBuggyParams* params); // 0x823FB328
// Where its driver sits, relative to the buggy, and the angles there when asked for.
void entityAvatarBuggy_GetDriverSeat(const Entity* buggy, Vec4* position, float* angles);           // 0x823FB140
void entityAvatarBuggy_SetActiveState(Entity* buggy, int32_t state);                     // 0x823FB228
void entityAvatarBuggy_ThrowDriver(AvatarBuggy* buggy); // 0x823FB408, throws its driver off
void entityAvatarBuggy_PushThrownDriver(AvatarBuggy* buggy); // 0x823FB4B8, pushes the driver thrown off away
void entityAvatarBuggy_CreateObjectsFromTemplate(AvatarBuggy* buggy, GameWorld* world); // 0x823FB660
int32_t entityAvatarBuggy_Fire(AvatarBuggy* buggy); // 0x823FB758, fires; 0 when it can't
// Its muzzle's place and rotation, and the direction it fires in.
bool entityAvatarBuggy_GetMuzzle(const Entity* buggy, Vec4* position, Vec4* rotation, Vec4* direction); // 0x823FB8E8
void entityAvatarBuggy_UpdateFiring(AvatarBuggy* buggy);             // 0x823FBA28, fires at its driver's target
int32_t entityAvatarBuggy_HasClearShot(AvatarBuggy* buggy); // 0x823FBD28, whether nothing is in the way of its shots
void entityAvatarBuggy_CheckContacts(AvatarBuggy* buggy); // 0x823FBF58, tells its driver of the hardest contact
void entityAvatarBuggy_TurnUpright(AvatarBuggy* buggy);         // 0x823FC090, turns it toward the ground's normal
void entityAvatarBuggy_CreatePhantom(AvatarBuggy* buggy, GameWorld* world); // 0x823FC270
void entityAvatarBuggy_FindGround(AvatarBuggy* buggy);              // 0x823FC410, finds the ground below it
void entityAvatarBuggy_UpdateStuck(AvatarBuggy* buggy); // 0x823FCB38
void entityAvatarBuggy_UpdateGroundEffect(AvatarBuggy* buggy); // 0x823FCC40, the ground's effect
void entityAvatarBuggy_GetGroundBox(Vec4* out, const Entity* buggy); // 0x823FCE48, its world box moved down
void entityAvatarBuggy_ReleaseWorldObjects(AvatarBuggy* buggy, GameWorld* world); // 0x823FCFB8

// Its box's size along z, x and y, scaled.
void Entity_GetScaledBoxSize(const Entity* entity, float* z, float* x, float* y); // 0x8229E630

// What the kinds share.
void entityAvatarBuggy_SteerByDriverPad(AvatarBuggy* buggy); // 0x822392D0, hands its driver's pad to its action
// Sets its gravity by its height, from c at a to d at b; whether it's higher than a.
int32_t entityAvatarBuggy_SetHoverGravity(AvatarBuggy* buggy, float a, float b, float c, float d);        // 0x82209AD8
int32_t Entity_TurnBone(Entity* entity, uint16_t bone, const Vec4& axis, float angle); // 0x8229B938
void entityAvatarBuggy_ReleaseSound(AvatarBuggy* buggy, BlockSoundHandle* handle); // 0x823FEEB8, stops it and drops one use
void entityAvatarBuggy_GetSoundPosition(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                Vec4* position); // 0x823FEF10
void entityAvatarBuggy_UpdateEngineThrottleVar(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                               Vec4* position); // 0x823FEF28

// The kinds' own fields come after the buggy's; the train has none.
struct AvatarBuggyBoat : AvatarBuggy // 3872 bytes on the Xbox
{
    float engineThrottle;                     // 0xE80, its throttle, smoothed
    BlockSoundHandle* engineSound;          // 0xE84, its engine
    BlockSoundHandle* engineStopSound;      // 0xE88, and as it stops
    BlockSoundRecord engineSoundRecord;     // 0xE8C, engineSound's
    BlockSoundRecord engineStopSoundRecord; // 0xECC, engineStopSound's
    float sentEngineThrottle;                 // 0xF0C, the "engine_throttle" sent last
    int32_t propellerBone;                    // 0xF10, its propeller's bone, 255 for none
    float propellerSpeed;                     // 0xF14, how fast that turns
    float propellerAngle;                     // 0xF18, how far it has
};
struct AvatarBuggyCar : AvatarBuggy // 3872 bytes on the Xbox
{
    float hoverNearDistance;                  // 0xE80 to 0xE8C, what entityAvatarBuggy_SetHoverGravity takes
    float hoverFarDistance;                   // 0xE84
    float hoverNearGravity;                   // 0xE88
    float hoverFarGravity;                    // 0xE8C
    BlockSoundHandle* engineSound;          // 0xE94, its engine
    BlockSoundHandle* engineStopSound;      // 0xE98, and as it stops
    BlockSoundRecord engineSoundRecord;     // 0xE9C, engineSound's
    BlockSoundRecord engineStopSoundRecord; // 0xEDC, engineStopSound's
};
struct AvatarBuggyPlane : AvatarBuggy // 3904 bytes on the Xbox
{
    float engineThrottle;                     // 0xE80, its throttle, smoothed
    BlockSoundHandle* engineSound;          // 0xE84, its engine
    BlockSoundHandle* engineStopSound;      // 0xE88, and as it stops
    BlockSoundRecord engineSoundRecord;     // 0xE8C, engineSound's
    BlockSoundRecord engineStopSoundRecord; // 0xECC, engineStopSound's
    float sentBankAngle;                      // 0xF0C, the "engine_prop_bankangle" sent last
    float sentPitchAngle;                     // 0xF10, the "engine_prop_pitchangle"
    float sentPropThrottle;                   // 0xF14, the "engine_throttle_prop"
    float smoothedYaw;                        // 0xF18, its yaw, smoothed
    float smoothedPitch;                      // 0xF1C, its pitch, smoothed
    int32_t yawBone;                          // 0xF20, the bone its yaw turns, 255 for none
    float yawBoneAngle;                       // 0xF24, how far
    int32_t pitchBone;                        // 0xF28, and two its pitch turns
    float pitchBoneAngle;                     // 0xF2C
    int32_t secondPitchBone;                  // 0xF30
    float secondPitchBoneAngle;               // 0xF34
};
struct AvatarBuggyPolice : AvatarBuggy // 3840 bytes on the Xbox
{
    float hoverNearDistance;              // 0xE80 to 0xE8C, what entityAvatarBuggy_SetHoverGravity takes
    float hoverFarDistance;               // 0xE84
    float hoverNearGravity;               // 0xE88
    float hoverFarGravity;                // 0xE8C
    float crimeSpeed;                     // 0xE90, how fast a vehicle it rams must go
    BlockSoundHandle* engineSound;      // 0xE94, its engine
    BlockSoundRecord engineSoundRecord; // 0xE98, engineSound's
    float onSideTimeLeft;                 // 0xED8, how long it may lie on its side before it pushes itself off
    Entity* rammedVehicle;                // 0xEDC, the vehicle it rammed, until its next step after the physics
    Vec4 ramPoint;                        // 0xEE0, where
    Vec4 ramImpulse;                      // 0xEF0, the impulse that gives it
};

struct AvatarBuggyBoatParams : AvatarBuggyParams
{
    BlockSoundRecord engineSoundRecord;     // 0x308
    BlockSoundRecord engineStopSoundRecord; // 0x348
};
static_assert(sizeof(AvatarBuggyBoatParams) == 904);
struct AvatarBuggyCarParams : AvatarBuggyParams
{
    float hoverSettings[4];                   // 0x308, hoverNearDistance to hoverFarGravity
    BlockSoundRecord engineSoundRecord;     // 0x318
    BlockSoundRecord engineStopSoundRecord; // 0x358
};
static_assert(sizeof(AvatarBuggyCarParams) == 920);
struct AvatarBuggyPlaneParams : AvatarBuggyParams
{
    BlockSoundRecord engineSoundRecord;     // 0x308
    BlockSoundRecord engineStopSoundRecord; // 0x348
};
static_assert(sizeof(AvatarBuggyPlaneParams) == 904);
struct AvatarBuggyPoliceParams : AvatarBuggyParams
{
    float hoverAndCrimeSettings[5];       // 0x308, hoverNearDistance to crimeSpeed
    BlockSoundRecord engineSoundRecord; // 0x31C
};
static_assert(sizeof(AvatarBuggyPoliceParams) == 860);

const ObjectClass* EntityAvatarBuggyBoat_GetClass();                               // 0x823FD190
void EntityAvatarBuggyBoat_GetSize(ObjectSizes* sizes);                            // 0x823FD178
int32_t EntityAvatarBuggyBoat_Init(Object* object, const ObjCreateParams* params); // 0x823FD220
void EntityAvatarBuggyBoat_HandleMessage(Object* object, void* message);           // 0x823FD5A0
void EntityAvatarBuggyBoat_Step(Entity* entity, GameWorld* world);                // 0x823FD2D0
void EntityAvatarBuggyBoat_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823FD4D0
void EntityAvatarBuggyBoat_UpdateEngineThrottle(BlockSoundHandle* handle, int32_t index, VehicleBlock* block,
                                                Vec4* position); // 0x823FD698

const ObjectClass* EntityAvatarBuggyCar_GetClass();                               // 0x823FD780
void EntityAvatarBuggyCar_GetSize(ObjectSizes* sizes);                            // 0x823FD768
int32_t EntityAvatarBuggyCar_Init(Object* object, const ObjCreateParams* params); // 0x823FD810
void EntityAvatarBuggyCar_HandleMessage(Object* object, void* message);           // 0x823FDA70
void EntityAvatarBuggyCar_Step(Entity* entity, GameWorld* world);                // 0x823FD898
void EntityAvatarBuggyCar_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823FD998

const ObjectClass* EntityAvatarBuggyPlane_GetClass();                               // 0x823FDD08
void EntityAvatarBuggyPlane_GetSize(ObjectSizes* sizes);                            // 0x823FDCF0
int32_t EntityAvatarBuggyPlane_Init(Object* object, const ObjCreateParams* params); // 0x823FDD98
void EntityAvatarBuggyPlane_HandleMessage(Object* object, void* message);           // 0x823FE1B8
void EntityAvatarBuggyPlane_Step(Entity* entity, GameWorld* world);                // 0x823FDEA0
void EntityAvatarBuggyPlane_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823FE0E0
void EntityAvatarBuggyPlane_UpdateEngineAudioVars(BlockSoundHandle* handle, int32_t index,
                                                  VehicleBlock* block, Vec4* position); // 0x823FE2B0

const ObjectClass* EntityAvatarBuggyPolice_GetClass();                               // 0x8222D960
void EntityAvatarBuggyPolice_GetSize(ObjectSizes* sizes);                            // 0x823FE500
int32_t EntityAvatarBuggyPolice_Init(Object* object, const ObjCreateParams* params); // 0x823FE518
// The class's Destroy: gives the player its achievement when it goes with no health left.
void EntityAvatarBuggyPolice_Destroy(Object* object);                       // 0x823FE5D0
void EntityAvatarBuggyPolice_HandleMessage(Object* object, void* message);       // 0x823FE8E0
void EntityAvatarBuggyPolice_Step(Entity* entity, GameWorld* world);            // 0x823FE600
void EntityAvatarBuggyPolice_StepAfterPhysics(Entity* entity, GameWorld* world);            // 0x823FE6E8
void EntityAvatarBuggyPolice_CheckContacts(AvatarBuggyPolice* buggy); // 0x823FEA80, its contacts
// Takes note of ramming a vehicle for its driver; 1 once that breaks the law.
int32_t EntityAvatarBuggyPolice_CheckVehicleContact(AvatarBuggyPolice* buggy,
                                                                  const CollisionContact* contact); // 0x823FEB38
// Posts an objMsgId_Banjo_ShowdownTown_LawBroken with the values to the entity's world, except for id 1748. Gives
// whether it was answered.
int32_t Entity_ReportCrime(int32_t id, Entity* entity, Entity* victim, Entity* officer,
                                     TargetBox* box); // 0x82542458

const ObjectClass* EntityAvatarBuggyTrain_GetClass();                               // 0x823FF030
int32_t EntityAvatarBuggyTrain_Init(Object* object, const ObjCreateParams* params); // 0x823FF0C0
void EntityAvatarBuggyTrain_Step(Entity* entity, GameWorld* world);                  // 0x823FF0D8, its step 5
void EntityAvatarBuggyTrain_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823FF0E0
void EntityAvatarBuggyTrain_HandleMessage(Object* object, void* message);              // 0x823FF0E8
