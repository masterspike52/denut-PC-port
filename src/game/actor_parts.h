#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/objects.h"
#include "game/worlds.h"

class ActorNetObjVDTStateDefault;
struct Entity;
struct EntityAC8;
struct WorldPad;

// The class table of an actorState or actorMove: what its actor's body runs each step.
struct ActorPartClass : ObjectClass
{
    // 0x14, run by actorBody_Slot5
    void (*step)(Object* object, EntityAC8* body, Entity* entity, GameWorld* world, WorldPad* pad); // 0x14
    // 0x18, run by actorBody_Slot9
    void (*lateStep)(Object* object, EntityAC8* body, Entity* entity, GameWorld* world); // 0x18
};

// An actorState, type 9: what its actor's body is doing. 96 bytes on the Xbox.
struct ActorState : Object
{
    EntityAC8* body;         // 0x30, the body
    int32_t nextState;       // 0x34, the state to change to, 0 for none
    float runTime;           // 0x38, how long it has run
    int32_t unk3C;           // 0x3C, the body's medium, put back as it ends
    float savedGravityScale; // 0x40, and its gravityScale
    int32_t cameraMode;      // 0x44, its params'
    int32_t savedCameraMode; // 0x48, the body's, put back as it ends when cameraMode is set
    uint8_t unk4C[8];
    uint32_t noGravity; // 0x54, its params'
    uint32_t unk58;     // 0x58, and their unkA0
    uint8_t unk5C[4];
};
struct ActorStateParams : ObjCreateParams
{
    uint32_t body;      // 0x98, the body, as a 32-bit address
    uint32_t noGravity; // 0x9C, set, it runs without gravity
    uint32_t unkA0;     // 0xA0, with noGravity, set the body's medium
    uint8_t cameraMode; // 0xA4, the body's while it lasts, 0 to leave that alone
    uint8_t bodyMode;   // 0xA5, the body's mode
    uint8_t isTilted;   // 0xA6, the body's
    uint8_t unkA7;
};
static_assert(sizeof(ActorStateParams) == 0xA8);

// objMsgId_Actor_State_CreateNetSyncData: the state makes what its actor's net object sends for it.
struct WorldMessageStateNetSync : WorldMessage
{
    ActorNetObjVDTStateDefault* syncData; // 0x04
};

// An actorMove, type 10: how its actor's body moves. 60 bytes on the Xbox.
struct ActorMove : Object
{
    Entity* entity;  // 0x30, the body's entity
    EntityAC8* body; // 0x34, the body
    float runTime;   // 0x38, how long it has run
};
struct ActorMoveParams : ObjCreateParams
{
    uint32_t body; // 0x98, the body, as a 32-bit address
};
static_assert(sizeof(ActorMoveParams) == 0x9C);

struct EntityMoveXZGravityEx : ActorMove
{
    int32_t noGravityOnGround; // 0x3C, set, gravity is off while the body stands on something
    int32_t controlsVertical;  // 0x40, set, its velocity's y closes on the body's too
};
struct EntityMoveXZGravityExParams : ActorMoveParams
{
    uint8_t unk9C[8];
    int32_t noGravityOnGround; // 0xA4
    int32_t controlsVertical;  // 0xA8
};
static_assert(sizeof(EntityMoveXZGravityExParams) == 0xAC);

struct EntityMoveActuatorXYZnoG : ActorMove
{
    Vec4 velocity;         // 0x40, its velocity
    float targetAngles[3]; // 0x50, the angles its entity is to turn to
};

struct EntityMoveSpecOSpy : ActorMove
{
    uint8_t unk3C[0xC];
    uint32_t unk48;           // 0x48, its params' unkA0
    float noThrottleCosine;   // 0x4C, the cosines of their angles
    float fullThrottleCosine; // 0x50
    float fullBrakeCosine;    // 0x54
    float noBrakeCosine;      // 0x58
};
struct EntityMoveSpecOSpyParams : ActorMoveParams
{
    AssetId settingsAsset;   // 0x9C, copied to the body's mover
    uint32_t unkA0;          // 0xA0
    float fullThrottleAngle; // 0xA4, four angles
    float noThrottleAngle;   // 0xA8
    float fullBrakeAngle;    // 0xAC
    float noBrakeAngle;      // 0xB0
};
static_assert(sizeof(EntityMoveSpecOSpyParams) == 0xB4);

void actorState_GetSize(ObjectSizes* sizes);                            // 0x82462560
int32_t actorState_Init(Object* object, const ObjCreateParams* params); // 0x822742F8
void actorState_Destroy(Object* object);                                // 0x821B3AD0
void actorState_HandleMessage(Object* object, void* message);           // 0x8223A158
void actorState_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                      WorldPad* pad);     // 0x82462768
const ObjectClass* ActorState_GetClass(); // 0x82281A10

void actorMove_GetSize(ObjectSizes* sizes);                            // 0x8243ECB8
int32_t actorMove_Init(Object* object, const ObjCreateParams* params); // 0x821B3AB0
void actorMove_Slot6(Object* object, EntityAC8* body, Entity* entity, GameWorld* world); // 0x8227EA80
const ObjectClass* ActorMove_GetClass();                               // 0x8227EA10

// Sets the entity's velocity when it's local, or whenever force is set.
void Actor_SetVelocity(EntityAC8* body, const Vec4* velocity, bool force); // 0x822399D8
// How far the entity's animation root moved it this step, scaled; false when it has no moving root.
bool Common_util_helper_8222F8C8(const Entity* entity, Vec4* out); // 0x8222F8C8
using ActorMoveDeltaCallback = void (*)(ActorMove* move, EntityAC8* body, Vec4* delta);
// Moves the body's entity by its velocity or its animation's root, the callback given the step first.
void Common_util_8222F988(ActorMove* move, EntityAC8* body, Entity* entity, ActorMoveDeltaCallback callback,
                          int32_t noGravityOnGround); // 0x8222F988
// Brings the velocity toward the target over the world's ticks: the gap times rate, held within maxAcceleration.
void Common_util_82239818(Vec4* velocity, const Vec4* target, float rate, float maxAcceleration,
                          const GameWorld* world); // 0x82239818
// The entity's angles turned toward its wantedRotation by the body's turn records; false when it has none to turn by.
bool EntityBodyHuman_util(EntityAC8* body, float* out); // 0x822105C0

const ObjectClass* EntityMoveKnockDown_GetClass(); // 0x821C11C8
void entityMoveKnockDown_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                               WorldPad* pad);   // 0x8243ECD0
const ObjectClass* EntityMoveXYZnoG_GetClass(); // 0x822F0328
void entityMoveXYZnoG_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                            WorldPad* pad); // 0x822F0398

// With a set gravity is off while the body stands on something; with b clear the velocity's y is left alone.
void entityMoveXZGravity_util(EntityAC8* body, int32_t a, int32_t b); // 0x822398C8
void sub_823A4900(ActorMove* move, EntityAC8* body, Vec4* delta);     // 0x823A4900
const ObjectClass* EntityMoveXZGravity_GetClass();                    // 0x822F0430
void entityMoveXZGravity_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                               WorldPad* pad); // 0x822F04A0
void entityMoveXZGravity_Slot6(Object* object, EntityAC8* body, Entity* entity, GameWorld* world); // 0x822F04C8

const ObjectClass* EntityMoveXZGravityEx_GetClass();                                // 0x82205BE0
void entityMoveXZGravityEx_GetSize(ObjectSizes* sizes);                             // 0x8243ED78
int32_t entityMoveXZGravityEx_Init(Object* object, const ObjCreateParams* params);  // 0x8243ED90
void entityMoveXZGravityEx_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                                 WorldPad* pad); // 0x8243EDB0
void entityMoveXZGravityEx_Slot6(Object* object, EntityAC8* body, Entity* entity,
                                 GameWorld* world); // 0x8243EDD8

const ObjectClass* EntityMoveActuatorXYZnoG_GetClass();     // 0x822EFAC0
void entityMoveActuatorXYZnoG_GetSize(ObjectSizes* sizes);  // 0x822EFAA8
void entityMoveActuatorXYZnoG_Destroy(Object* object);      // 0x822EFB30
void entityMoveActuatorXYZnoG_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                                    WorldPad* pad); // 0x822EFB60
void entityMoveActuatorXYZnoG_Slot5_helper(EntityAC8* body, const EntityMoveActuatorXYZnoG* move); // 0x822EFC18

const ObjectClass* EntityMoveSpecOSpy_GetClass();                               // 0x822F0118
void entityMoveSpecOSpy_GetSize(ObjectSizes* sizes);                            // 0x822F0100
int32_t entityMoveSpecOSpy_Init(Object* object, const ObjCreateParams* params); // 0x822F0188
void entityMoveSpecOSpy_Slot6(Object* object, EntityAC8* body, Entity* entity, GameWorld* world); // 0x822F0218
// Turns the pad, or the direction when given, into a throttle, roll, lift, yaw and pitch for the entity.
// noThrottleCosine to fullBrakeCosine shape the throttle, between minSpeed and maxSpeed; reversed backs off.
void entityMoveSpecOSpy_util(Entity* entity, const WorldPad* pad, const Vec4* direction, float noThrottleCosine, float fullThrottleCosine,
                             float noBrakeCosine, float fullBrakeCosine, float minSpeed, float maxSpeed, float maxPitch, float maxLift,
                             int32_t reversed, int32_t level, float* throttle, float* roll, float* lift, float* yaw,
                             float* pitch); // 0x823A9890
float entityMoveSpecOSpy_GetClampedPitchDelta(Entity* entity, const Vec4& direction,
                                              float maxPitch);                    // 0x823A9E38
float entityMoveSpecOSpy_GetYawDeltaToDir(Entity* entity, const Vec4& direction); // 0x823A9F80
// Pushes the entity's body back to the top speed its mode allows when it's past it.
void entityMoveSpecOSpy_util_82548470(Entity* entity); // 0x82548470
