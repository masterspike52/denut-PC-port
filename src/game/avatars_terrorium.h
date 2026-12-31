#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/avatars_world_of_sport.h"
#include "game/entity.h"
#include "game/objects.h"

// The Terrorium avatars.

// A button that sinks in while it's pressed, and tells the switch it works.
struct EntityAvatarTerroriumButtonParams : AvatarParams
{
    AssetId spawnedAsset; // 0x1C0, what it makes where it is
    float stayInTime;     // 0x1C4, how long it stays in
    float travel;         // 0x1C8, how far in it goes
    uint8_t switchId;     // 0x1CC, the switch it works
    uint8_t unk1CD[3];
    int32_t tellsOnlySpawned; // 0x1D0, set, it only tells what it made
    float requiredPush;       // 0x1D4, the push that presses it
};
static_assert(sizeof(EntityAvatarTerroriumButtonParams) == 0x1D8);

const ObjectClass* EntityAvatarTerroriumButton_GetClass();                               // 0x8242BE80
void EntityAvatarTerroriumButton_GetSize(ObjectSizes* sizes);                            // 0x8242BE68
int32_t EntityAvatarTerroriumButton_Init(Object* object, const ObjCreateParams* params); // 0x8242BF10
void EntityAvatarTerroriumButton_Step(Entity* entity, GameWorld* world);                // 0x8242C038
void EntityAvatarTerroriumButton_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242C360
void EntityAvatarTerroriumButton_HandleMessage(Object* object, void* message);           // 0x8242C438

// A floatberry's seed, which heat ripens and cold puts back; it floats while it's cold and grows as it ripens.
struct EntityAvatarTerroriumFloatberrySeedParams : AvatarParams
{
    int32_t initialState;       // 0x1C0, its state at first: 0 to 2, 1 while it can change
    int32_t startsHot;          // 0x1C4, set to start hot
    float waterChangeTime;      // 0x1C8, the seconds to change over by each cause, as in HeatState
    float liquidHitChangeTime;  // 0x1CC
    float flamesChangeTime;     // 0x1D0
    float breathChangeTime;     // 0x1D4
    float burnOutTime;          // 0x1D8
    float selfHeatTime;         // 0x1DC
    float recoverTime;          // 0x1E0
    int32_t hotColour;             // 0x1E4
    float unk1E8;               // 0x1E8
    int32_t coldColour;             // 0x1EC
    float glowStrength;               // 0x1F0
    float coldScale;            // 0x1F4, its scale when cold
    float hotScale;             // 0x1F8, and hot
    float pulseTime;               // 0x1FC
    int32_t endsWhenCold;       // 0x200, set, it goes once it's cold again
    int32_t isDoneWhenHot;      // 0x204, set, it's done once it's hot
    int32_t staysOnceCollected; // 0x208, set, nothing works on it once it's collected
    float floatHeight;          // 0x20C, how high it floats, 0 for not at all
    float floatHeightRange;     // 0x210, how much higher it may be
    float freeingDamage;        // 0x214, the damage that frees it, 0 to start free
};
static_assert(sizeof(EntityAvatarTerroriumFloatberrySeedParams) == 0x218);

const ObjectClass* EntityAvatarTerroriumFloatberrySeed_GetClass();                               // 0x8242C688
void EntityAvatarTerroriumFloatberrySeed_GetSize(ObjectSizes* sizes);                            // 0x8242C670
int32_t EntityAvatarTerroriumFloatberrySeed_Init(Object* object, const ObjCreateParams* params); // 0x8242C718
void EntityAvatarTerroriumFloatberrySeed_Step(Entity* entity, GameWorld* world);                // 0x8242CB90
void EntityAvatarTerroriumFloatberrySeed_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242CC38
void EntityAvatarTerroriumFloatberrySeed_HandleMessage(Object* object, void* message);           // 0x8242D170
void EntityAvatarTerroriumFloatberrySeed_StepHeat(Entity* entity);          // 0x8242C8E0, a step of its heat and what shows it
void EntityAvatarTerroriumFloatberrySeed_OnHeatChanged(Entity* entity); // 0x8242D450, it has changed over
void EntityAvatarTerroriumFloatberrySeed_SetUpHeatHaze(Entity* entity); // 0x8242D5D8, sets its hazes up

// A flower that opens a while after its challenge starts, rustling more and more until then.
struct EntityAvatarTerroriumFlowerHeadParams : AvatarParams
{
    float openDelay; // 0x1C0, how long that is
    uint8_t unk1C4[4];
};
static_assert(sizeof(EntityAvatarTerroriumFlowerHeadParams) == 0x1C8);

const ObjectClass* EntityAvatarTerroriumFlowerHead_GetClass();                               // 0x8242D6A0
void EntityAvatarTerroriumFlowerHead_GetSize(ObjectSizes* sizes);
int32_t EntityAvatarTerroriumFlowerHead_Init(Object* object, const ObjCreateParams* params); // 0x8242D730
void EntityAvatarTerroriumFlowerHead_Step(Entity* entity, GameWorld* world);                // 0x8242D788
void EntityAvatarTerroriumFlowerHead_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242DB08
void EntityAvatarTerroriumFlowerHead_HandleMessage(Object* object, void* message);           // 0x8242DB68
void EntityAvatarTerroriumFlowerHead_SetState(Entity* entity, uint32_t state);               // 0x8242D918

// A ball of fungus that gets heavier the higher it's taken, and bursts once it's high enough.
struct EntityAvatarTerroriumFungusBallParams : AvatarParams
{
    int32_t startsActive; // 0x1C0, set, it's active before its challenge
    int32_t unk1C4;       // 0x1C4
    float unk1C8;         // 0x1C8
    float maxAddedMass;   // 0x1CC, the most mass it gains
    float maxMassHeight;  // 0x1D0, how high it gains that by
    float burstHeight;    // 0x1D4, how high it bursts
};
static_assert(sizeof(EntityAvatarTerroriumFungusBallParams) == 0x1D8);

const ObjectClass* EntityAvatarTerroriumFungusBall_GetClass();                               // 0x8242DC58
void EntityAvatarTerroriumFungusBall_GetSize(ObjectSizes* sizes);                            // 0x8242DC40
int32_t EntityAvatarTerroriumFungusBall_Init(Object* object, const ObjCreateParams* params); // 0x8242DCE8
void EntityAvatarTerroriumFungusBall_Step(Entity* entity, GameWorld* world);                // 0x8242DD78
void EntityAvatarTerroriumFungusBall_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242DE10
void EntityAvatarTerroriumFungusBall_HandleMessage(Object* object, void* message);           // 0x8242DEC8

// A squirter a switch turns on and off.
struct EntityAvatarTerroriumLiquidSquirterParams : AvatarParams
{
    int32_t projectileAsset;   // 0x1C0
    float unk1C4[16]; // 0x1C4
    uint8_t switchId; // 0x204, the switch that works it
    uint8_t unk205[3];
};
static_assert(sizeof(EntityAvatarTerroriumLiquidSquirterParams) == 0x208);

const ObjectClass* EntityAvatarTerroriumLiquidSquirter_GetClass();                               // 0x8242E040
void EntityAvatarTerroriumLiquidSquirter_GetSize(ObjectSizes* sizes);                            // 0x8242E028
int32_t EntityAvatarTerroriumLiquidSquirter_Init(Object* object, const ObjCreateParams* params); // 0x8242E0D0
void EntityAvatarTerroriumLiquidSquirter_Step(Entity* entity, GameWorld* world);                // 0x8242E128
void EntityAvatarTerroriumLiquidSquirter_HandleMessage(Object* object, void* message);           // 0x8242E218

// A ball that is a mud monster: it has one animation in water and another out of it.
struct EntityAvatarTerroriumMudMonsterParams : EntityAvatarBallParams
{
    AssetId landAnimation;  // 0x1FC, the one out of it
    AssetId waterAnimation; // 0x200, and in it
};
static_assert(sizeof(EntityAvatarTerroriumMudMonsterParams) == 0x204);

const ObjectClass* EntityAvatarTerroriumMudMonster_GetClass();                               // 0x8242E2B0
void EntityAvatarTerroriumMudMonster_GetSize(ObjectSizes* sizes);                            // 0x8242E298
int32_t EntityAvatarTerroriumMudMonster_Init(Object* object, const ObjCreateParams* params); // 0x8242E340
void EntityAvatarTerroriumMudMonster_Step(Entity* entity, GameWorld* world);                // 0x8242E378
void EntityAvatarTerroriumMudMonster_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242E380
void EntityAvatarTerroriumMudMonster_HandleMessage(Object* object, void* message);           // 0x8242E410

// A model whose "polySurface1" turns on its hinge.
struct EntityAvatarTerroriumRotatorParams : AvatarParams
{
    float turnSpeed; // 0x1C0, how fast
};
static_assert(sizeof(EntityAvatarTerroriumRotatorParams) == 0x1C4);

const ObjectClass* EntityAvatarTerroriumRotator_GetClass();                               // 0x8242E4A8
void EntityAvatarTerroriumRotator_GetSize(ObjectSizes* sizes);                            // 0x8242E490
int32_t EntityAvatarTerroriumRotator_Init(Object* object, const ObjCreateParams* params); // 0x8242E538
void EntityAvatarTerroriumRotator_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242E558
void EntityAvatarTerroriumRotator_HandleMessage(Object* object, void* message);           // 0x8242E5B0
