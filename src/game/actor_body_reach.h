#pragma once

#include <cstdint>

#include "core/math.h"

struct Entity;
struct InlineArray;
struct GameWorld;

// ActorReachRecord::flags.
enum ActorReachFlag : uint32_t
{
    kActorReachFree = 0x1,        // it isn't hidden or held
    kActorReachLocalAvatar = 0x2, // the world's avatar
    kActorReachHidden = 0x4,      // a vehicle with its entity's noCarryCount set, online
    kActorReachVehicle = 0x8,     // a vehicle's body
    kActorReachSmaller = 0x20,    // it fits on what is held rather than the other way round
    kActorReachInView = 0x40,
    kActorReachFixed = 0x80,      // a body that never moves
    kActorReachNoAttach = 0x100,  // it can't take what is held
    kActorReachHeld = 0x200,      // the body held
    kActorReachNoEdit = 0x400,
    kActorReach800 = 0x800,       // the Havok property 0x2022 is set
    kActorReach1000 = 0x1000,     // it has the property 0x200B
    kActorReach2000 = 0x2000,     // and 0x2024
    kActorReach4000 = 0x4000,     // and 0x2025
};

// A body in an actor's reach, 96 bytes on the Xbox; an actor's reachableBodies and reachableVehicles hold them.
struct ActorReachRecord
{
    void* body;                 // 0x00, the body
    Entity* entity;             // 0x04, its entity
    int32_t bodyId;             // 0x08, the value of its property 0x201B, or -1
    uint32_t flags;             // 0x0C, ActorReachFlag
    float boxMin[3];            // 0x10, its box, min
    float boxMax[3];            // 0x1C, and max
    float angleFromBest;        // 0x28, how far round from the best one it is, 0 to 2 pi
    float turnToIt;             // 0x2C, how far the entity would have to turn to it
    float heightAbove;          // 0x30, how far over the entity its middle is
    float groundDistance;       // 0x34, and how far off across the ground
    uint16_t blockAnswer;       // 0x38, a vehicle's answers to objMsgId_Avatar_InteractiveObjectQuery
    uint16_t vehicleBlockCount; // 0x3A
    int32_t reattachAnswer;     // 0x40, a vehicle's answer to objMsgId_Banjo_Avatar_Grab_CanCarriedBeReattached
    uint32_t reattachCell;      // 0x44, the packed position it gave
    Vec4 reattachRotation;      // 0x50, and the rotation
};

// Finds what the entity can reach with its phantom, for it to use, pick up or attach what it holds to.
void banjoactorBody_Slot9_helper(Entity* entity, GameWorld* world); // 0x82205CC0

// The box its phantom takes and that box's kind: 2 round its ride, 1 as it holds a body, else 0.
void banjoactorBody_util_823CF3D8(Vec4* out, Entity* entity, int32_t* kind); // 0x823CF3D8
// Whether something is picked, into out; without one, the best that will do is picked.
bool banjoactor_util_823CEEA8(Entity* entity, ActorReachRecord* out); // 0x823CEEA8
int32_t banjoactor_util_82274000(void* body); // 0x82274000, the value of its property 0x201B, or -1

// How well a record will do, higher is better.
float banjoactorBody_Slot9_helper_823CF258(const ActorReachRecord* record, int32_t vehicles, int32_t holding,
                                           int32_t heldId, float range); // 0x823CF258
// Sorts the records by how far round from the best one they are.
void banjoactorBody_Slot9_helper_823CF4E0(InlineArray* records, int32_t vehicles, int32_t holding, int32_t heldId,
                                          float range); // 0x823CF4E0
void banjoactorBody_Slot9_helper_823CF6A0(Entity* entity); // 0x823CF6A0, picks the next one its pickStep's way

// qsort comparisons of two records: by angleFromBest; what is held next to its like, then angleFromBest; and by
// turnToIt.
int banjoactorBody_Slot9_callback(const void* a, const void* b);          // 0x823CF190
int banjoactorBody_Slot9_callback_823CF1C0(const void* a, const void* b); // 0x823CF1C0
int banjoactorBody_Slot9_callback_823CF228(const void* a, const void* b); // 0x823CF228
