#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/entity_phantom.h"
#include "game/objects.h"

class BasketballHoopAction; // 0x821155D8

// Spiral Mountain's own avatars. Each one's fields go on from its entity's.

// The dumpster, which is filled once an object of its type lies still in it.
struct EntityAvatarSpiralMountainDumpsterParams : AvatarParams
{
    float boxSize[3];          // 0x1C0, the size of the box it looks in
    char wantedTypeName[0x40]; // 0x1CC, the name of the object type
    float maxSpeed;            // 0x20C, the speed the object has to be under
};
static_assert(sizeof(EntityAvatarSpiralMountainDumpsterParams) == 0x210);
struct EntityAvatarSpiralMountainDumpster : Entity // 3008 bytes on the Xbox
{
    EntityPhantom box;  // 0xAC0, the box it looks in
    int32_t wantedType; // 0xB94, the object type
    float maxSpeed;     // 0xB98, the speed the object has to be under
    Vec4 boxSize;       // 0xBA0, the box's size
    int32_t hasObject;  // 0xBB0, set while there is one in it
};

const ObjectClass* EntityAvatarSpiralMountainDumpster_GetClass();                               // 0x8226E288
void EntityAvatarSpiralMountainDumpster_GetSize(ObjectSizes* sizes);                            // 0x8242B770
int32_t EntityAvatarSpiralMountainDumpster_Init(Object* object, const ObjCreateParams* params); // 0x8242B788
void EntityAvatarSpiralMountainDumpster_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242B808
void EntityAvatarSpiralMountainDumpster_HandleMessage(Object* object, void* message);           // 0x8242B930

// The honeycomb, which spins in the air until something touches it. It's a prop.
struct EntityAvatarSpiralMountainHoneyCombParams : AvatarParams
{
    uint8_t propsParams[0xEC]; // 0x1C0, the props class's
    float spinSpeed;           // 0x2AC, the speed it spins at
};
static_assert(sizeof(EntityAvatarSpiralMountainHoneyCombParams) == 0x2B0);
struct EntityAvatarSpiralMountainHoneyComb : Entity // 3168 bytes on the Xbox
{
    float spinSpeed;              // 0xBC0, the speed it spins at
    Vec4 startPosition;           // 0xBD0, where it was made
    BasketballHoopAction* vortex; // 0xBE0, what swirls it, or null
    int32_t isSpinning;           // 0xBE4, set while it spins
    int32_t wasTouched;           // 0xBE8, set once something touched it
    CalloutEffects effects;       // 0xBEC, its effects
};

const ObjectClass* EntityAvatarSpiralMountainHoneyComb_GetClass();                               // 0x8242BA20
void EntityAvatarSpiralMountainHoneyComb_GetSize(ObjectSizes* sizes);                            // 0x8242BA08
int32_t EntityAvatarSpiralMountainHoneyComb_Init(Object* object, const ObjCreateParams* params); // 0x8242BAB0
void EntityAvatarSpiralMountainHoneyComb_Step(Entity* entity, GameWorld* world);                // 0x8242BAE0
void EntityAvatarSpiralMountainHoneyComb_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242BB90
void EntityAvatarSpiralMountainHoneyComb_HandleMessage(Object* object, void* message);           // 0x8242BCD0
