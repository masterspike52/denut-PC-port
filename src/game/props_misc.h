#pragma once

#include <cstddef>
#include <cstdint>

#include "game/entity.h"
#include "game/objects.h"
#include "game/props.h"
#include "game/worlds.h"

// The props no level owns, but for the CPU level's (game/props_cpu.h).

// EntityPropsCollectable, type 236: taken by whoever of its type comes near.
struct EntityPropsCollectableParams : PropsParams
{
    float collectDistance;        // 0x2AC, how near
    char collectorTypeName[0x40]; // 0x2B0, the type's name
};
static_assert(sizeof(EntityPropsCollectableParams) == 0x2F0);

const ObjectClass* EntityPropsCollectable_GetClass();                               // 0x82253320
void EntityPropsCollectable_GetSize(ObjectSizes* sizes);                            // 0x82440060
int32_t EntityPropsCollectable_Init(Object* object, const ObjCreateParams* params); // 0x82440078
void EntityPropsCollectable_Step(Entity* entity, GameWorld* world);                // 0x824400C0
void EntityPropsCollectable_HandleMessage(Object* object, void* message);           // 0x82440170

// EntityPropsHover: rocks in its place until something knocks it down.
struct EntityPropsHoverParams : PropsParams
{
    float fallImpulse; // 0x2AC, the impulse that does, 0 for none
    float rockForce;   // 0x2B0, how hard it rocks
    float rockOffset;  // 0x2B4, and how far out
    uint8_t unk2B8[4];
    int32_t hovers; // 0x2BC, set, it hovers; clear, it's only put back in its place
};
static_assert(sizeof(EntityPropsHoverParams) == 0x2C0);

const ObjectClass* EntityPropsHover_GetClass();                               // 0x82441558
void EntityPropsHover_GetSize(ObjectSizes* sizes);                            // 0x82441540
int32_t EntityPropsHover_Init(Object* object, const ObjCreateParams* params); // 0x824415E8
void EntityPropsHover_Step(Entity* entity, GameWorld* world);                // 0x82441690
void EntityPropsHover_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82441710
void EntityPropsHover_HandleMessage(Object* object, void* message);           // 0x82441C48

// EntityPropsJiggy: a jiggy that comes out of an object, to be carried off or to go on its own.
struct EntityPropsJiggyParams : PropsParams
{
    int32_t timesOut; // 0x2AC, set, it goes on its own
    uint32_t maker;   // 0x2B0, the object it's over, through Caff_Pointer, or 0
    uint8_t unk2B4[4];
};
static_assert(sizeof(EntityPropsJiggyParams) == 0x2B8);

const ObjectClass* EntityPropsJiggy_GetClass();                               // 0x82441E28
void EntityPropsJiggy_GetSize(ObjectSizes* sizes);                            // 0x82441E10
int32_t EntityPropsJiggy_Init(Object* object, const ObjCreateParams* params); // 0x82441EB0
void EntityPropsJiggy_HandleMessage(Object* object, void* message);           // 0x82442020
void EntityPropsJiggy_Step(Entity* entity, GameWorld* world);                // 0x824420D0
void EntityPropsJiggy_Disintegrate(Entity* entity); // 0x82442160, it breaks up into squares and goes
// Shows its indicator while the player neither carries it nor has it in their vehicle.
void EntityPropsJiggy_UpdateIndicator(Entity* entity, GameWorld* world); // 0x824421F0

// EntityPropsRespawner: makes another like itself once it's collected or destroyed.
const ObjectClass* EntityPropsRespawner_GetClass();                               // 0x82442CE0
void EntityPropsRespawner_GetSize(ObjectSizes* sizes);                            // 0x82442CC8
int32_t EntityPropsRespawner_Init(Object* object, const ObjCreateParams* params); // 0x82442D70
void EntityPropsRespawner_HandleMessage(Object* object, void* message);           // 0x82442DC8

// EntityPropsTarget: turns in the air, shown as the player comes near or as a challenge has it.
struct EntityPropsTargetParams : PropsParams
{
    uint8_t unk2AC[4];
    float spin[3];         // 0x2B0, how it turns
    float showDistance;    // 0x2BC, how near the player has to be, 0 to always show
    float unk2C0;          // 0x2C0
    uint32_t startsHidden; // 0x2C4, set, it starts hidden
};
static_assert(sizeof(EntityPropsTargetParams) == 0x2C8);

const ObjectClass* EntityPropsTarget_GetClass();                               // 0x82442EF0
void EntityPropsTarget_GetSize(ObjectSizes* sizes);                            // 0x82442ED8
int32_t EntityPropsTarget_Init(Object* object, const ObjCreateParams* params); // 0x82442F80
void EntityPropsTarget_Step(Entity* entity, GameWorld* world);                // 0x82443090
void EntityPropsTarget_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82443178
void EntityPropsTarget_HandleMessage(Object* object, void* message);           // 0x82443220
void EntityPropsTarget_SetVisible(Entity* entity, int32_t visible);            // 0x824433A0

// EntityPropsTerroriumGerm: floats about, thrown by what hits it, and divides once it's out of health.
struct EntityPropsTerroriumGermParams : PropsParams
{
    int32_t floats;       // 0x2AC, set to float
    float floatParams[4]; // 0x2B0, how: its speed left across and up and down, its bobs per second and their size
    float hitStrength;    // 0x2C0, how hard a hit throws it, by its mass
};
static_assert(sizeof(EntityPropsTerroriumGermParams) == 0x2C4);

const ObjectClass* EntityPropsTerroriumGerm_GetClass();                               // 0x824434A0
void EntityPropsTerroriumGerm_GetSize(ObjectSizes* sizes);                            // 0x82443488
int32_t EntityPropsTerroriumGerm_Init(Object* object, const ObjCreateParams* params); // 0x82443530
void EntityPropsTerroriumGerm_Step(Entity* entity, GameWorld* world);                // 0x82443570
void EntityPropsTerroriumGerm_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x824436E8
void EntityPropsTerroriumGerm_HandleMessage(Object* object, void* message);           // 0x82443848
