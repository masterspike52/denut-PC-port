#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

struct ModelInstance;
struct PhysicsRope;
struct RopeAttachBlock;
struct RopeEnd;

// A rope's params, 652 bytes. What an end is goes by its kind, 0 to 2.
struct RopeParams : AvatarParams
{
    AssetId segmentModelAsset; // 0x1C0, the model each segment is drawn with, when usesOneModel is 0
    int32_t unk1C4;            // 0x1C4
    int32_t usesOneModel;      // 0x1C8, 0 for a model a segment, else one model with a bone a segment
    float segmentMass;         // 0x1CC, a segment's mass
    float segmentLength;       // 0x1D0, its length
    float segmentRadius;       // 0x1D4, its radius
    float angularDamping;      // 0x1D8, PhysicsRopeParams', as the rest to chainMaxError
    float linearDamping;       // 0x1DC
    float inertiaScale;        // 0x1E0
    float chainTau;            // 0x1E4
    float chainDamping;        // 0x1E8
    float chainMaxError;       // 0x1EC
    int32_t unk1F0;            // 0x1F0
    int32_t unk1F4;            // 0x1F4
    int32_t unk1F8;            // 0x1F8
    float unk1FC;              // 0x1FC
    uint32_t rattleCue;        // 0x200, the cue its rattle plays
    int32_t limitsTurn;        // 0x204, set to limit how far neighbours turn
    int32_t alternatesPlanes;  // 0x208, set to alternate the limits' plane axes
    float coneLimit;           // 0x20C, the limits
    float planeLimit;          // 0x210
    float twistLimit;          // 0x214
    float unk218;              // 0x218
    AssetId magnetModelAsset;  // 0x21C, a kind 1 end's model
    float magnetLength;        // 0x220, its segment's length, radius, mass and pivot length
    float magnetRadius;        // 0x224
    float magnetMass;          // 0x228
    float magnetPivotLength;   // 0x22C
    AssetId ballModelAsset;    // 0x230, a kind 2 end's, in the same order
    float ballLength;          // 0x234
    float ballRadius;          // 0x238
    float ballMass;            // 0x23C
    float ballPivotLength;     // 0x240
    AssetId stickCue;          // 0x244, the cue it plays when it sticks
    AssetId letGoCue;          // 0x248, and when it lets go
    float phantomHalfSize;     // 0x24C, half its phantom's size
    float pull;                // 0x250, how hard it's pulled to a body near
    AssetId wholeModelAsset;   // 0x254, the one model, when usesOneModel is set
    int32_t segmentCount;      // 0x258, how many segments that has
    float ropeLength;          // 0x25C, the length, when it isn't
    float endPosition[3];      // 0x260, where it ends
    int32_t startKind;         // 0x26C, the start's kind
    int32_t endKind;           // 0x270, and the end's
    uint32_t startAttachBlock; // 0x274, the address of a kind 0 start's RopeAttachBlock, or 0
    uint32_t endAttachBlock;   // 0x278, and of the end's
    int32_t limitsActiveCount; // 0x27C, set to have only activeCount segments from the end in the world
    int32_t activeCount;       // 0x280
    int32_t limitsLastActive;  // 0x284, set to have the last one there be lastActive
    int32_t lastActive;        // 0x288
};
static_assert(sizeof(RopeParams) == 0x28C);

// A rope, type 266: an avatar whose model hangs on the bodies of its PhysicsRope; 3344 bytes on the Xbox.
// Its fields from 0xAC4 on hide what other types have there in Entity.
struct Rope : Entity
{
    static constexpr int32_t kMaxBones = 32;

    int32_t unkAC4;              // 0xAC4, from its params' unk1C4
    ModelInstance* segmentModel; // 0xAC8, a segment's model, only with usesOneModel 0
    int32_t usesOneModel;        // 0xAD0, 0 for a model a segment, else model has a bone a segment
    float ropeLength;            // 0xAD4, its length
    Vec4 endPosition;            // 0xAE0, where it ends
    float segmentMass;           // 0xAF0, a segment's mass
    float segmentLength;         // 0xAF4, its length
    float segmentRadius;         // 0xAF8, its radius
    float angularDamping;        // 0xAFC, PhysicsRopeParams', as the rest to chainMaxError
    float linearDamping;         // 0xB00
    float inertiaScale;          // 0xB04
    float chainTau;              // 0xB08
    float chainDamping;          // 0xB0C
    float chainMaxError;         // 0xB10
    int32_t unkB14;              // 0xB14
    int32_t unkB18;              // 0xB18
    int32_t unkB1C;              // 0xB1C
    float unkB20;                // 0xB20
    uint32_t rattleCue;          // 0xB24, the cue its rattle plays, or 0
    AudioEmitterHandle rattleEmitter; // 0xB28, that sound
    int32_t isRattling;         // 0xB34, set while it plays
    float rattleAmount;         // 0xB38, its "chain_rattle", 0 to 100
    int32_t limitsTurn;         // 0xB3C, set to limit how far neighbours turn
    int32_t alternatesPlanes;   // 0xB40, set to alternate the limits' plane axes
    float coneLimit;            // 0xB44, the limits
    float planeLimit;           // 0xB48
    float twistLimit;           // 0xB4C
    float unkB50;               // 0xB50
    ModelInstance* magnetModel; // 0xB54, a kind 1 end's model, null for none
    ModelInstance* ballModel;   // 0xB58, a kind 2 end's
    float firstRadius;          // 0xB5C, the first segment's radius, length, mass and pivot length
    float firstLength;          // 0xB60
    float firstMass;            // 0xB64
    float firstPivotLength;     // 0xB68
    float lastRadius;           // 0xB6C, and the last one's
    float lastLength;           // 0xB70
    float lastMass;             // 0xB74
    float lastPivotLength;      // 0xB78
    int32_t limitsActiveCount;  // 0xB7C, set to have only activeCount segments from the end in the world
    int32_t activeCount;        // 0xB80
    int32_t limitsLastActive;   // 0xB84, set to have the last one there be lastActive
    int32_t lastActive;         // 0xB88
    PhysicsRope* physicsRope;   // 0xB8C, its bodies, while it's in a world
    int32_t segmentCount;       // 0xB90, how many segments it has
    int32_t firstActive;        // 0xB94, the first one in the world
    int32_t endActive;          // 0xB98, one past the last
    int32_t startKind;          // 0xB9C, the start's kind
    int32_t endKind;            // 0xBA0, and the end's
    Entity* ropeOwner;          // 0xBA4, whose it is, told what grabs it
    // 0xBA8, the constraints Rope_CreateEndConstraint holds the start and the end by, and what they were made with.
    HavokReferencedObject* startConstraint; // 0xBA8
    Vec4 startHoldPoint;                   // 0xBB0, the point in ropeOwner's space
    float startHoldStrength;                  // 0xBC0, the strength
    float startHoldTimeLeft;                  // 0xBC4, the time it has left
    int32_t dropsStartHold;                // 0xBC8, set to remove it at the next step
    HavokReferencedObject* endConstraint; // 0xBCC, the end's
    Vec4 endHoldPoint;                   // 0xBD0
    float endHoldStrength;                  // 0xBE0
    float endHoldTimeLeft;                  // 0xBE4
    int32_t dropsEndHold;                // 0xBE8
    float ignoreTouchTime;                  // 0xBEC, while it runs a touch leaves the constraints alone
    RopeEnd* startAttachment;               // 0xBF0, what sits at its start
    RopeEnd* endAttachment;               // 0xBF4, and its end
    RopeAttachBlock* startAttachBlock;       // 0xBF8, what a kind 0 start is attached to once it has bodies
    RopeAttachBlock* endAttachBlock;       // 0xBFC, and a kind 0 end
    Vec4* segmentPositions;                  // 0xC00, each segment's position, in one block with the next two
    Vec4* segmentRotations;                  // 0xC04, its rotation
    Vec4* segmentAngularVelocities;                  // 0xC08, its angular velocity
    Vec4 boxMin;                   // 0xC10, the bodies' box min
    Vec4 boxMax;                   // 0xC20, and max
    uint32_t drawColor;               // 0xC30, the colour it's drawn with, ARGB
    int32_t keyframesFirst;                // 0xC34, set to keyframe the first body
    int32_t keyframesLast;                // 0xC38, and the last
    int32_t isMiddleTouching;                // 0xC3C, set while a segment but the first and last touches something
    int32_t isStraight;                // 0xC40, set while it's straight
    Vec4 meanDirection;                   // 0xC50, the segments' mean direction
    int32_t drawsExtraSegment;                // 0xC60, set to draw another segment there
    Vec4 extraPosition;                   // 0xC70, its position
    Vec4 extraRotation;                   // 0xC80, its rotation
    int32_t segmentBones[kMaxBones];     // 0xC90, the bone each segment moves, with usesOneModel set
};

void Rope_GetSize(ObjectSizes* sizes);                            // 0x824F67E0
const ObjectClass* Rope_GetClass();                               // 0x824F67F8
int32_t Rope_Init(Object* object, const ObjCreateParams* params); // 0x824F8738
void Rope_Destroy(Object* object);                                // 0x824F8CA0
void Rope_HandleMessage(Object* object, void* message);           // 0x824F9630
void Rope_Slot5(Entity* entity, GameWorld* world);                // 0x824F8D28
void Rope_Slot6(Entity* entity, GameWorld* world);                // 0x824F6D08
// Null with a model a segment, which it adds itself.
WorldDrawEntry* Rope_GetClass_callback_824F6898(Entity* entity, void* const* unk,
                                                             WorldDrawList* list); // 0x824F6898
WorldDrawEntry* Rope_GetClass_callback_helper(Rope* rope, ModelInstance* model,
                                                           WorldDrawList* list, const Vec4& position,
                                                           const Vec4& rotation); // 0x824F6A78

void Rope_CreatePhysicsRope(Rope* rope);          // 0x824F7068
void Rope_DestroyPhysicsRope(Rope* rope);         // 0x824F73F8
void Rope_DeleteBuiltRope(PhysicsRope* physics);  // 0x824F7530
// The start is end 0 and the end 1.
void Rope_GetClass_callback_helper_824F7630(Rope* rope, int32_t end); // 0x824F7630, attaches it by its block
void Rope_util_824F7808(Rope* rope, int32_t end);                     // 0x824F7808, puts what sits there into the world
// The callbacks its PhysicsRope puts a body into the world by, and takes it out by.
void Rope_GetClass_callback_callback_824F79B0(Rope* rope, void* body, int32_t index); // 0x824F79B0
void Rope_GetClass_callback_callback_824F7B68(Rope* rope, void* body);                // 0x824F7B68
void Rope_GetClass_callback_helper_824F7BB8(Rope* rope);         // 0x824F7BB8, its box, place and radius
void vehicleBlockStickyBall_shared(Rope* rope);                  // 0x824F7F00, one more segment at the start
void Rope_RemoveStartSegments(Rope* rope, int32_t count);        // 0x824F8010
// Holds the end to the point in ropeOwner's space, for a second at most.
void Rope_CreateEndConstraint(Rope* rope, int32_t end, const Vec4* point, float strength); // 0x824F80F0
void Rope_RemoveEndConstraint(Rope* rope, int32_t end);                                    // 0x824F82A8
// Makes the body the chain's next one past the end; the pivots are in the rope's segment and in the body.
void Rope_AttachBodyToEnd(Rope* rope, int32_t end, void* body, const Vec4* ropePivot,
                          const Vec4* bodyPivot);                 // 0x824F8398
void Rope_DetachBodyFromEnd(Rope* rope, int32_t end);             // 0x824F84A0
int32_t Rope_GetClass_callback_helper_824F8540(const Rope* rope, Vec4* min, Vec4* max); // 0x824F8540, ends too
float vehicleBlockStickyBall_InitClass_callback_helper(const Rope* rope); // 0x824F8670, the mass its ends hold
void Rope_shared(Rope* rope);                                     // 0x824F8E78, poses its model's bones
void Rope_UpdateChainRattleAudio(Rope* rope);                     // 0x824F91D8
void Rope_GetClass_callback_helper_824F93E0(Rope* rope);          // 0x824F93E0, its mean direction

// Records the segment's draw entry for the replay, or that it isn't shown.
void Rope_GetClass_callback_helper_8252E6D0(Entity* entity, int32_t index, WorldDrawEntry* entry,
                                            bool shown);                     // 0x8252E6D0
void Rope_util_8252E7A8(Entity* entity, int32_t bone, float scale);          // 0x8252E7A8, and a bone and its scale
