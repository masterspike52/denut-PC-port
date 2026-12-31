#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// The avatars of the CPU level (Logbox 720). Each keeps its fields in its entity's 0xAC0 union (game/entity.h).

struct EntityAvatarCPUBrightnessControlUnitParams : AvatarParams
{
    float brightnessChange; // 0x1C0, how much its bolt head takes off the world's record's 0x54
    uint32_t initialColour; // 0x1C4, its colour until then
};
static_assert(sizeof(EntityAvatarCPUBrightnessControlUnitParams) == 0x1C8);

const ObjectClass* EntityAvatarCPUBrightnessControlUnit_GetClass();                               // 0x823FFEC0
void EntityAvatarCPUBrightnessControlUnit_GetSize(ObjectSizes* sizes);                            // 0x823FFEA8
int32_t EntityAvatarCPUBrightnessControlUnit_Init(Object* object, const ObjCreateParams* params); // 0x823FFF48
void EntityAvatarCPUBrightnessControlUnit_Step(Entity* entity, GameWorld* world);                // 0x823FFF70
void EntityAvatarCPUBrightnessControlUnit_HandleMessage(Object* object, void* message);           // 0x82400058

struct EntityAvatarCPUBugZapperParams : AvatarParams
{
    float boxSizeX;            // 0x1C0, its box's sizes
    float boxSizeY;            // 0x1C4
    float boxSizeZ;            // 0x1C8
    char zappedTypeName[0x40]; // 0x1CC, the name of the object type it zaps
    float zapTime;             // 0x20C, how long a zap takes
    int32_t slotCount;         // 0x210, how many it zaps at once
};
static_assert(sizeof(EntityAvatarCPUBugZapperParams) == 0x214);

const ObjectClass* EntityAvatarCPUBugZapper_GetClass();                               // 0x824001F8
void EntityAvatarCPUBugZapper_GetSize(ObjectSizes* sizes);                            // 0x824001E0
int32_t EntityAvatarCPUBugZapper_Init(Object* object, const ObjCreateParams* params); // 0x82400288
void EntityAvatarCPUBugZapper_Destroy(Object* object);                                // 0x82400380
void EntityAvatarCPUBugZapper_Step(Entity* entity, GameWorld* world);                // 0x824003E8
void EntityAvatarCPUBugZapper_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82400538
void EntityAvatarCPUBugZapper_HandleMessage(Object* object, void* message);           // 0x82400870
void EntityAvatarCPUBugZapper_SetState(Entity* entity, int32_t state); // 0x824009B8, 0 turns it on and 1 off
void EntityAvatarCPUBugZapper_ShowEffects(Entity* entity, int32_t value); // 0x82400C10, hands the value to those effects

struct EntityAvatarCPUConsoleAccessHatchParams : AvatarParams
{
    uint32_t challengeBits; // 0x1C0, the bits of the challenges it moves for
    float movedPosition[3]; // 0x1C4, and where to
};
static_assert(sizeof(EntityAvatarCPUConsoleAccessHatchParams) == 0x1D0);

const ObjectClass* EntityAvatarCPUConsoleAccessHatch_GetClass();                               // 0x821E2FF0
void EntityAvatarCPUConsoleAccessHatch_GetSize(ObjectSizes* sizes);                            // 0x82400CB0
int32_t EntityAvatarCPUConsoleAccessHatch_Init(Object* object, const ObjCreateParams* params); // 0x82400CC8
void EntityAvatarCPUConsoleAccessHatch_HandleMessage(Object* object, void* message);           // 0x82400D18

struct EntityAvatarCPULiftParams : AvatarParams
{
    float travel;        // 0x1C0, how far it goes, down when negative
    float travelTime;    // 0x1C4, how long that takes
    float waitTime;      // 0x1C8, how long it waits at an end
    float motorDamping;  // 0x1CC, its motor's damping
    float motorStrength; // 0x1D0, and strength
    uint32_t unk1D4;     // 0x1D4, not read
    uint32_t moveCue;    // 0x1D8, the cue as it moves
    uint32_t stopCue;    // 0x1DC, and as it stops
    AssetId animation;   // 0x1E0, its animation
};
static_assert(sizeof(EntityAvatarCPULiftParams) == 0x1E4);

const ObjectClass* EntityAvatarCPULift_GetClass();                               // 0x824031E0
void EntityAvatarCPULift_GetSize(ObjectSizes* sizes);                            // 0x824031C8
int32_t EntityAvatarCPULift_Init(Object* object, const ObjCreateParams* params); // 0x82403270
void EntityAvatarCPULift_Step(Entity* entity, GameWorld* world);                // 0x82403430
void EntityAvatarCPULift_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82403498
void EntityAvatarCPULift_HandleMessage(Object* object, void* message);           // 0x82403540
void EntityAvatarCPULift_UpdateMotion(Entity* entity); // 0x824037A0, its animation and sound for where it is

struct EntityAvatarCPUSpinningDiskParams : AvatarParams
{
    float actSpeeds[7]; // 0x1C0, its speeds, by the act the level is played in
    uint32_t cue;       // 0x1DC, its cue
};
static_assert(sizeof(EntityAvatarCPUSpinningDiskParams) == 0x1E0);

const ObjectClass* EntityAvatarCPUSpinningDisk_GetClass();                               // 0x82403BB0
void EntityAvatarCPUSpinningDisk_GetSize(ObjectSizes* sizes);                            // 0x822EF468
int32_t EntityAvatarCPUSpinningDisk_Init(Object* object, const ObjCreateParams* params); // 0x82403C40
void EntityAvatarCPUSpinningDisk_Step(Entity* entity, GameWorld* world);                // 0x82403CB0
void EntityAvatarCPUSpinningDisk_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82403DE8
void EntityAvatarCPUSpinningDisk_HandleMessage(Object* object, void* message);           // 0x82403E38
