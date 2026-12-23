#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/actor_body_banjo.h"

// The params of an entityBodyHuman, type 133.
struct EntityBodyHumanParams : BanjoactorBodyParams
{
    float stepHeight;         // 0x3F0, how high a step it climbs
    float mass;               // 0x3F4, its mass
    float maxPushForce;       // 0x3F8, the most force it pushes with
    float maxSlopeDegrees;    // 0x3FC, the steepest slope it stands on, in degrees
    float pushDecay;          // 0x400, goes to EntityAC8_6F8::pushDecay
    int32_t forcesStepAssist; // 0x404, set, it has its flag ForceStepAssist
};
static_assert(sizeof(EntityBodyHumanParams) == 0x408);

const ObjectClass* EntityBodyHuman_GetClass();  // 0x82436F58
const ObjectClass* EntityBodyCamera_GetClass(); // 0x82436D60

void EntityBodyHuman_GetSize(ObjectSizes* sizes);                            // 0x82436F40
int32_t EntityBodyHuman_Init(Object* object, const ObjCreateParams* params); // 0x82437008
// The table's slots 3 and 5, and 7 and 8 together.
void EntityBodyHuman_GetClass_callback_82226380(Object* object, void* message); // 0x82226380
void EntityBodyHuman_GetClass_callback(Object* object, Entity* entity, GameWorld* world,
                                       WorldPad* pad); // 0x82221D38
int32_t EntityBodyHuman_GetClass_callback_8222C9C0(Object* object, Entity* entity,
                                                   GameWorld* world); // 0x8222C9C0
// Moves its capsule to where its entity is to stand, or without collide just puts both there.
void EntityBodyHuman_GetClass_callback_helper(EntityAC8* body, Entity* entity, int32_t collide); // 0x8222C628
// Its entity's wantedRotation, by its angles.
void EntityBodyHuman_GetClass_callback_helper_8222CAE0(const EntityAC8* body, Vec4* out); // 0x8222CAE0

void EntityBodyCamera_HandleMessage(Object* object, void* message);                         // 0x82436E00
void EntityBodyCamera_Slot6(Object* object, Entity* entity, GameWorld* world);    // 0x82436EF0
int32_t EntityBodyCamera_Slot7(Object* object, Entity* entity, GameWorld* world); // 0x82436E28
