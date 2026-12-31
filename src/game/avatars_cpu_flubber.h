#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// The CPU level's flubber avatars. Each keeps its fields in its entity's 0xAC0 union (game/entity.h).

struct EntityAvatarCPUFlubberFallParams : AvatarParams
{
    float halfExtents[3]; // 0x1C0, half its box's size
    float boxOffset[3];   // 0x1CC, and where that is against it
};
static_assert(sizeof(EntityAvatarCPUFlubberFallParams) == 0x1D8);

const ObjectClass* EntityAvatarCPUFlubberFall_GetClass();                               // 0x82400DD8
void EntityAvatarCPUFlubberFall_GetSize(ObjectSizes* sizes);                            // 0x82400DC0
int32_t EntityAvatarCPUFlubberFall_Init(Object* object, const ObjCreateParams* params); // 0x82400E68
void EntityAvatarCPUFlubberFall_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82400F30
void EntityAvatarCPUFlubberFall_HandleMessage(Object* object, void* message);           // 0x82400FE8

struct EntityAvatarCPUFlubberSpongeParams : AvatarParams
{
    float ropeLength;            // 0x1C0, its rope's length
    float challengeRopeLength;   // 0x1C4, and in its challenges
    float respawnDepth;          // 0x1C8, how far below itself it puts the sponge back
    float calloutRange;          // 0x1CC, how near a player gets for its callout
    float releaseForce;          // 0x1D0, how hard the rope pulls before it lets go of a sponge on a sticky ball
    uint32_t challengeBits;      // 0x1D4, its challenges' bits
    float unk1D8;                // 0x1D8
    float ropeAnchorOnMount[3];  // 0x1DC, where the rope is on what the sponge hangs from
    float ropeAnchorOnSponge[3]; // 0x1E8, and on the sponge
    float unk1F4;                // 0x1F4
    AssetId ropeAsset;           // 0x1F8, the rope
    AssetId mountAsset;          // 0x1FC, what the sponge hangs from
    AssetId spongeAsset;         // 0x200, the sponge
};
static_assert(sizeof(EntityAvatarCPUFlubberSpongeParams) == 0x204);

const ObjectClass* EntityAvatarCPUFlubberSponge_GetClass();                               // 0x824010B8
void EntityAvatarCPUFlubberSponge_GetSize(ObjectSizes* sizes);                            // 0x824010A0
int32_t EntityAvatarCPUFlubberSponge_Init(Object* object, const ObjCreateParams* params); // 0x82401148
void EntityAvatarCPUFlubberSponge_Destroy(Object* object);                                // 0x82401270
void EntityAvatarCPUFlubberSponge_Step(Entity* entity, GameWorld* world);                // 0x824012F0
void EntityAvatarCPUFlubberSponge_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x824013C8
void EntityAvatarCPUFlubberSponge_HandleMessage(Object* object, void* message);           // 0x824015E0
void EntityAvatarCPUFlubberSponge_CreateRope(Entity* entity); // 0x824018B8, makes the rope

struct EntityAvatarCPUFlubberSpongeSpongeParams : AvatarParams
{
    float fillTime;      // 0x1C0, how long it takes to fill
    uint32_t fullColour; // 0x1C4, its colour once it has
};
static_assert(sizeof(EntityAvatarCPUFlubberSpongeSpongeParams) == 0x1C8);

const ObjectClass* EntityAvatarCPUFlubberSpongeSponge_GetClass();                               // 0x824019A8
void EntityAvatarCPUFlubberSpongeSponge_GetSize(ObjectSizes* sizes);                            // 0x8242D688
int32_t EntityAvatarCPUFlubberSpongeSponge_Init(Object* object, const ObjCreateParams* params); // 0x82401A38
void EntityAvatarCPUFlubberSpongeSponge_Step(Entity* entity, GameWorld* world);                // 0x82401A70
void EntityAvatarCPUFlubberSpongeSponge_HandleMessage(Object* object, void* message);           // 0x82401B90

struct EntityAvatarCPUFlubberUnitParams : AvatarParams
{
    uint8_t unk1C0[0x4C];
    int32_t startsWithTablet; // 0x20C, set to have a tablet from the start
    AssetId tabletAsset;      // 0x210, the tablet
};
static_assert(sizeof(EntityAvatarCPUFlubberUnitParams) == 0x214);

const ObjectClass* EntityAvatarCPUFlubberUnit_GetClass();                               // 0x82401CE0
void EntityAvatarCPUFlubberUnit_GetSize(ObjectSizes* sizes);                            // 0x82401CC8
int32_t EntityAvatarCPUFlubberUnit_Init(Object* object, const ObjCreateParams* params); // 0x82401D70
void EntityAvatarCPUFlubberUnit_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82401D98
void EntityAvatarCPUFlubberUnit_HandleMessage(Object* object, void* message);           // 0x82401EB8
int32_t EntityAvatarCPUFlubberUnit_GetTabletLocator(Entity* entity, Vec4* position); // 0x82402098, 0 without one
void EntityAvatarCPUFlubberUnit_ShowTabletLocator(Entity* entity, int32_t shown);                  // 0x82402128
