#pragma once

#include <cstddef>
#include <cstdint>

#include "core/array.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/objects.h"
#include "game/worlds.h"

// Avatars that are many small things at once, only there to look at.

// Butterflies that fly between the models' nodes in a level shape.
struct EntityAvatarIncidentalButterflyParams : AvatarParams
{
    int32_t butterflyCount;  // 0x1C0, how many there are
    float sizeRange[2];      // 0x1C4, their least and greatest size
    float stepRange[2];      // 0x1CC, how far they go in a step, least and most
    float turnShare;         // 0x1D4, the share of the gap they turn by
    float turnSpeedRange[2]; // 0x1D8, the degrees they turn in a second, least and most
    float retargetInterval;  // 0x1E0, how often they pick another place to go to
    float retargetVariation; // 0x1E4, how much that varies by
};
static_assert(sizeof(EntityAvatarIncidentalButterflyParams) == 0x1E8);

// One of the models' nodes a butterfly can go to.
struct ButterflyTarget
{
    const ModelNode* node; // 0x00
    const Entity* entity;           // 0x04, whose node it is
};

const ObjectClass* EntityAvatarIncidentalButterfly_GetClass();                               // 0x82403F90
void EntityAvatarIncidentalButterfly_GetSize(ObjectSizes* sizes);                            // 0x82403F78
int32_t EntityAvatarIncidentalButterfly_Init(Object* object, const ObjCreateParams* params); // 0x82404020
void EntityAvatarIncidentalButterfly_Destroy(Object* object);                                // 0x82404198
void EntityAvatarIncidentalButterfly_Step(Entity* entity, GameWorld* world);                // 0x824041D8
void EntityAvatarIncidentalButterfly_HandleMessage(Object* object, void* message);           // 0x824042D8
WorldDrawEntry* EntityAvatarIncidentalButterfly_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                                    WorldDrawList* list); // 0x82404390
// One of the targets in the shape, at random; target stays as it is without one.
void EntityAvatarIncidentalButterfly_PickRandomTargetPoint(Entity* entity, Vec4* target); // 0x82404A60
// Leaves only the targets in the shape on the list, which moves.
void EntityAvatarIncidentalButterfly_KeepTargetsInShape(Array** targets, const LevelShape* shape); // 0x82404BA0
int32_t EntityAvatarIncidentalButterfly_CollectTargetNodes(void* entry, void* context);       // 0x82404C80
void EntityAvatarIncidentalButterfly_SteerButterfly(
    Entity* entity, EntityAvatarIncidentalButterflyState::Butterfly* butterfly); // 0x82404D70

// A swarm about a centre that moves in a level shape.
struct EntityAvatarIncidentalSwarmParams : AvatarParams
{
    int32_t memberCount;       // 0x1C0, how many there are
    float sizeRange[2];        // 0x1C4, their least and greatest size
    float stepRange[2];        // 0x1CC, how far they go in a step, least and most
    float swarmRadius;         // 0x1D4, how far from the centre they go
    float turnShare;           // 0x1D8, the share of the gap they turn by
    float turnSpeedRange[2];   // 0x1DC, the degrees they turn in a second, least and most
    float centreMoveInterval;  // 0x1E4, how often the centre moves
    float centreMoveVariation; // 0x1E8, how much that varies by
    int32_t unk1EC;            // 0x1EC, not read
    float unk1F0;              // 0x1F0
};
static_assert(sizeof(EntityAvatarIncidentalSwarmParams) == 0x1F4);

const ObjectClass* EntityAvatarIncidentalSwarm_GetClass();                               // 0x82404F08
void EntityAvatarIncidentalSwarm_GetSize(ObjectSizes* sizes);                            // 0x82404EF0
int32_t EntityAvatarIncidentalSwarm_Init(Object* object, const ObjCreateParams* params); // 0x82404F98
void EntityAvatarIncidentalSwarm_Destroy(Object* object);                                // 0x82405328
void EntityAvatarIncidentalSwarm_Step(Entity* entity, GameWorld* world);                // 0x82405370
void EntityAvatarIncidentalSwarm_HandleMessage(Object* object, void* message);           // 0x82405D48
WorldDrawEntry* EntityAvatarIncidentalSwarm_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                                WorldDrawList* list); // 0x82405E28
