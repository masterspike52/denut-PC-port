#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/objects.h"
#include "game/worlds.h"

struct Entity;
struct ActorBody;
struct TargetBox;
struct TargetShape;
struct GameWorld;
struct WorldPad;

// The class table of an actorBody, type 6; the object is an ActorBody.
struct ActorBodyClass : ObjectClass
{
    void (*step)(Object* body, Entity* entity, GameWorld* world, WorldPad* pad); // 0x14
    void (*endStep)(Object* body, Entity* entity, GameWorld* world);             // 0x18
    int32_t (*move)(Object* body, Entity* entity, GameWorld* world);             // 0x1C
    int32_t (*moveUncollided)(Object* body, Entity* entity, GameWorld* world);   // 0x20
    void (*lateStep)(Object* body, Entity* entity, GameWorld* world);            // 0x24
    // Each gives an actorBodyStateId_ index for the body to change to, or 0.
    int32_t (*getStandState)(Object* body);         // 0x28
    int32_t (*getWalkState)(Object* body);          // 0x2C
    int32_t (*getStunnedState)(Object* body);       // 0x30
    int32_t (*getDizzyState)(Object* body);         // 0x34
    int32_t (*getCheerState)(Object* body);         // 0x38
    int32_t (*getCringeState)(Object* body);        // 0x3C
    int32_t (*getShuffleState)(Object* body);       // 0x40
    int32_t (*getKnockDownState)(Object* body);     // 0x44
    int32_t (*getDroneWaitState)(Object* body);     // 0x48
    int32_t (*getDroneCheerState)(Object* body);    // 0x4C
    int32_t (*getBurstFromWallState)(Object* body); // 0x50
};

struct ActorBodyParams : ObjCreateParams
{
    AssetId statesAsset;            // 0x98, its states
    AssetId hitReactionsAsset;      // 0x9C, the asset ActorBody::hitReactions points to
    char startStateName[0x40];      // 0xA0, the name of the state it starts in
    char airStartStateName[0x40];   // 0xE0, and of its airStartState
    char waterStartStateName[0x40]; // 0x120, and waterStartState
    float scaleVariation;           // 0x160
    float height;                   // 0x164, its height
    float radius;                   // 0x168, its radius
    float reachPastRadius;          // 0x16C
    float effectRadiusScale;        // 0x170
    float unk174;                   // 0x174
    float unk178;                   // 0x178
    int32_t targetFlags;            // 0x17C
    uint8_t hasTargetBox;           // 0x180
    uint8_t sizeKind;               // 0x181
    uint8_t physicsKind;            // 0x182, 1 for a body that is its entity's own rigidBody
    uint8_t unk183;                 // 0x183
    char fxObjectType[0x40];        // 0x184, an object type's name, or empty for the entity's own
    uint32_t entity;                // 0x1C4, its entity, as a 32-bit address
    int32_t unk1C8;                 // 0x1C8
    int32_t unk1CC;                 // 0x1CC
    uint8_t unk1D0[4];
    float counterHoldTime;            // 0x1D4
    int32_t checksDeepWater;          // 0x1D8
    float deepWaterDepth;             // 0x1DC
    float floatDepth;                 // 0x1E0
    AssetId eventParticles;           // 0x1E4
    AssetId underwaterEventParticles; // 0x1E8
    AssetId dizzyEffectTexture;       // 0x1EC
    float springStrength;                     // 0x1F0
    float turnStrength;               // 0x1F4
    float turnDamping;                // 0x1F8
    float avoidanceSettings[11];      // 0x1FC, copied to g_avoidanceSettings
    int32_t hasSphere;                // 0x228, set for a sphere added to its shape
    float sphereCentre[3];            // 0x22C, where
    float sphereRadius;               // 0x238, and its radius
    uint8_t unk23C[0x54];
    int32_t spinAxis; // 0x290, the axis a bone spins about, 0 for no spinning
    int16_t spinBone; // 0x294, the bone, by its place in the model's table
    uint8_t unk296[2];
    float spinsPerSecond;      // 0x298, how many turns a second
};
static_assert(sizeof(ActorBodyParams) == 0x29C);

// objMsgId_Avatar_MoveToPosition, as the bodies read it; 96 bytes on the Xbox.
struct ActorMoveToMessage : WorldMessage
{
    Vec4 position;            // 0x10, the position
    float angles[3];          // 0x20, the angles
    Vec4 velocity;            // 0x30, the velocity
    Vec4 angularVelocity;     // 0x40, and how it turns
    int32_t movesResetPlace;  // 0x50, set: a reset puts it there too
    int32_t cameraGroup;      // 0x54
    int32_t keepsCameraGroup; // 0x58
};

const ObjectClass* ActorBody_GetClass(); // 0x822797D8
// Fills the table with the actorBody steps, which the derived bodies' getters then change.
void actorBody_InitClass(ActorBodyClass* table); // 0x82279820

void actorBody_GetSize(ObjectSizes* sizes);                            // 0x822797C0
int32_t actorBody_Init(Object* object, const ObjCreateParams* params); // 0x8227BBF8
void actorBody_Destroy(Object* object);                                // 0x8227BF60
void actorBody_HandleMessage(Object* object, void* message);           // 0x82227060
// Shows it dizzy and damaged, then runs its state and its move with the pad.
void actorBody_Step(Object* object, Entity* entity, GameWorld* world, WorldPad* pad); // 0x82227D40
void actorBody_EndStep(Object* object, Entity* entity, GameWorld* world); // 0x822100E8, its grid box and timers
void actorBody_LateStep(Object* object, Entity* entity, GameWorld* world); // 0x82205C50
int32_t actorBody_GetStandState(Object* object); // 0x8227C960, 119 with a target and nothing against it, else 118
int32_t actorBody_GetWalkState(Object* object); // 0x8227C9E8, 147 likewise, else 146
int32_t actorBody_GetStunnedState(Object* object); // 0x8227CA70, 121
int32_t actorBody_GetDizzyState(Object* object); // 0x8227CA78, 30
int32_t actorBody_GetCheerState(Object* object); // 0x8227CA80, 16 when it has it
int32_t actorBody_GetCringeState(Object* object); // 0x8227CAC8, 23 when it has it
int32_t actorBody_GetShuffleState(Object* object); // 0x8227CB10, 111 when it has it
int32_t actorBody_GetKnockDownState(Object* object); // 0x8227CB60, 89
int32_t actorBody_GetDroneWaitState(Object* object); // 0x826E0D08, 42; the Xbox shares it with other code
int32_t actorBody_GetBurstFromWallState(Object* object); // 13, the Xbox's 0x828B0D88, which it shares too
int32_t actorBody_GetDroneCheerState(Object* object); // 0x8227CB58, 41

// Its entity's box and scales, from its model's bounds and its own height and radius.
void actorBody_InitCapsuleBounds(ActorBody* body);                                // 0x8227C0F8
void actorBody_LoadStates(ActorBody* body, const ActorBodyParams* params); // 0x8227C638, takes its states
void actorBody_InitSpinningBone(ActorBody* body, const ActorBodyParams* params); // 0x8227CB68, its spinning bone
// The shape of its grid box: its height and radius from its place; gives the shape's unk04.
int32_t actorBody_GetTargetShape(const ActorBody* body, TargetShape* shape); // 0x82235430
void actorBody_UpdateIsUnderwater(ActorBody* body, Entity* entity); // 0x82227B68, sets isUnderwater while it's deep in it
// Gives its entity's model the two textures and the value its pixel constant 69 is built from.
void Entity_SetModelOverlay(Entity* entity, const void* overlay, const void* normalMap, float value); // 0x8227AD48
void actorBody_SetFreezePhase(ActorBody* body, int32_t state); // 0x8227ADC8, 1 freezes it, 3 thaws it, 0 it has
void actorBody_UpdateFreezing(ActorBody* body, Entity* entity, GameWorld* world); // 0x82206948, a step of those
void actorBody_OnSceneInsert(ActorBody* body); // 0x8227C298, its entity has gone into a world
void actorBody_DropStateAndMove(ActorBody* body);                     // 0x8227C768, drops its state and its move
// Puts the body in its world's target list as a box of the entity's 0xBE3 kind.
TargetBox* actorBody_AddTargetBox(ActorBody* body); // 0x82279710
// Moves the entity to the position and the angles.
void Entity_SetPositionAndAngles(Entity* entity, const Vec4* position, const float* angles); // 0x821CD310
