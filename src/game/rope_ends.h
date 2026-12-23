#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/entity.h"
#include "game/worlds.h"

struct Entity;
struct ModelInstance;
struct Rope;
struct RopeEnd;

constexpr int32_t kObjMsgSceneMoveToPositionHavok = 129; // objMsgId_Scene_MoveToPositionHavok
// objMsgId_Banjo_General_FindParentFromChildOffset
constexpr int32_t kObjMsgBanjoGeneralFindParentFromChildOffset = 164;
constexpr int32_t kObjMsgBanjoAvatarDetached = 184;              // objMsgId_Banjo_Avatar_Detached
constexpr int32_t kObjMsgBanjoAvatarAttached = 186;              // objMsgId_Banjo_Avatar_Attached
constexpr int32_t kObjMsgBanjoAvatarFindMagnet = 189;            // objMsgId_Banjo_Avatar_FindMagnet
constexpr int32_t kObjMsgBanjoAvatarGetExtendedAabb = 194;       // objMsgId_Banjo_Avatar_GetExtendedAabb
constexpr int32_t kObjMsgBanjoAvatarMagnetCheckAttach = 203;     // objMsgId_Banjo_Avatar_MagnetCheckAttach
constexpr int32_t kObjMsgBanjoAvatarMagnetAttach = 204;          // objMsgId_Banjo_Avatar_MagnetAttach
constexpr int32_t kObjMsgBanjoAvatarMagnetDetach = 205;          // objMsgId_Banjo_Avatar_MagnetDetach
constexpr int32_t kObjMsgBanjoAvatarGetSfxFadeValue = 207;       // objMsgId_Banjo_Avatar_GetSfxFadeValue
constexpr int32_t kObjMsgBanjoAvatarStickyBallAttach = 209;      // objMsgId_Banjo_Avatar_StickyBallAttach
constexpr int32_t kObjMsgBanjoAvatarStickyBallDetach = 210;      // objMsgId_Banjo_Avatar_StickyBallDetach
constexpr int32_t kObjMsgBanjoAvatarStickyBallCheckAttach = 213; // objMsgId_Banjo_Avatar_StickyBallCheckAttach
constexpr int32_t kObjMsgBanjoAvatarStickyBallContact = 214;     // objMsgId_Banjo_Avatar_StickyBallContact
constexpr int32_t kObjMsgBanjoAvatarStickyBallForceDetach = 217; // objMsgId_Banjo_Avatar_StickyBallForceDetach
constexpr int32_t kObjMsgBanjoAvatarStickyBallConnection = 218;  // objMsgId_Banjo_Avatar_StickyBallConnection
// objMsgId_Banjo_Avatar_Grab_IsConnectorAttachmentStillValid
constexpr int32_t kObjMsgBanjoAvatarGrabIsConnectorAttachmentStillValid = 224;
constexpr int32_t kObjMsgBanjoAvatarGrabFindChildOffset = 225;  // objMsgId_Banjo_Avatar_Grab_FindChildOffset
constexpr int32_t kObjMsgBanjoAvatarGrabFindJointToCarry = 226; // objMsgId_Banjo_Avatar_Grab_FindJointToCarry
constexpr int32_t kObjMsgBanjoAvatarGrabFindModelToCarry = 227; // objMsgId_Banjo_Avatar_Grab_FindModelToCarry
constexpr int32_t kObjMsgBanjoAvatarGrabRopeGrabbed = 228;      // objMsgId_Banjo_Avatar_Grab_RopeGrabbed
constexpr int32_t kObjMsgBanjoAvatarDetachRopeAvatar = 229;     // objMsgId_Banjo_Avatar_DetachRopeAvatar

// The messages the ends and the rope trade; WorldMessage_Init only clears the Xbox size, so make them with {}.
struct WorldMessageFindParentFromChildOffset : WorldMessage // 64 bytes on the Xbox
{
    alignas(16) Vec4 offset; // 0x10, the offset asked about
    Entity* parent;          // 0x20, the answer: the parent
    Vec4 point;              // 0x30, and the point in its space
};
struct WorldMessageRopeEndEntity : WorldMessage // Attached and Detached, 12 bytes on the Xbox
{
    RopeEnd* ropeEnd;    // 0x04
    Entity* otherEntity; // 0x08, who the other side of it is
};
struct WorldMessageFindMagnet : WorldMessage // 48 bytes on the Xbox
{
    const void* phantom;        // 0x04, the phantom
    RopeEnd* ropeEnd;           // 0x08, the answer: whose it is
    alignas(16) Vec4 direction; // 0x10, the answer's direction
    Vec4 position;              // 0x20, and position
};
struct WorldMessageExtendedAabb : WorldMessage // 48 bytes on the Xbox
{
    int32_t hasBox;          // 0x04, the answer: whether the box is set
    alignas(16) Vec4 boxMin; // 0x10, its min
    Vec4 boxMax;             // 0x20, its max
};
struct WorldMessageMagnetPair : WorldMessage // MagnetAttach and MagnetDetach, 12 bytes on the Xbox
{
    RopeEnd* ownEnd;   // 0x04, the receiver's
    RopeEnd* otherEnd; // 0x08, the other one
};
struct WorldMessageMagnetCheckAttach : WorldMessage // 16 bytes on the Xbox
{
    RopeEnd* ownEnd;   // 0x04, the receiver's
    RopeEnd* otherEnd; // 0x08, the other one
    int32_t mayAttach; // 0x0C, 1; an object that won't have it clears it
};
struct WorldMessageSfxFadeValue : WorldMessage // 8 bytes
{
    float editingDuck; // 0x04
};
struct WorldMessageStickyBallAttach : WorldMessage // 8 bytes on the Xbox
{
    Entity* owner; // 0x04, who the ball belongs to
};
struct WorldMessageStickyBallCheckAttach : WorldMessage // 20 bytes on the Xbox
{
    RopeEnd* ropeEnd; // 0x04
    void* body;       // 0x08, the body touched
    Entity* owner;    // 0x0C, who the ball belongs to
    int32_t mayStick; // 0x10, whether it may stick; an object that won't have it clears it
};
struct WorldMessageRopeCount : WorldMessage // StickyBallForceDetach and StickyBallConnection, 12 bytes on the Xbox
{
    Entity* rope;           // 0x04, the rope
    int32_t endOrHoldCount; // 0x08, which end, or for a connection how many the ball holds
};
struct WorldMessageStillValid : WorldMessage // Grab_IsConnectorAttachmentStillValid, 8 bytes
{
    int32_t isValid; // 0x04, 1; an object that lets go clears it
};
struct WorldMessageFindChildOffset : WorldMessage // 48 bytes on the Xbox
{
    struct VehicleBlock* block; // 0x04, the block it's on, for a vehicle to answer
    alignas(16) Vec4 point; // 0x10, the point in the body's space
    Vec4 offset;            // 0x20, the answer
};
struct WorldMessageFindJoint : WorldMessage // Grab_FindJointToCarry, 12 bytes on the Xbox
{
    void* body;   // 0x04, the body
    int32_t bone; // 0x08, the answer: its bone, or -1
};
struct WorldMessageFindModel : WorldMessage // Grab_FindModelToCarry, 12 bytes on the Xbox
{
    void* body;           // 0x04, the body
    ModelInstance* model; // 0x08, the answer: the model it's drawn with
};
struct WorldMessageRope : WorldMessage // Grab_RopeGrabbed and DetachRopeAvatar, 8 bytes on the Xbox
{
    Entity* rope; // 0x04, the rope
};

// What a kind 0 end is attached with; 160 bytes on the Xbox.
struct RopeAttachBlock
{
    Entity* rope;            // 0x00, the rope
    void* ropeBody;          // 0x04, its body, null for the rope's own rigidBody
    Vec4 ropePivot;          // 0x10, the pivot in it
    Vec4 ropeTwist;          // 0x20, a ragdoll's twist axis in it
    Vec4 ropePlane;          // 0x30, and plane axis
    Entity* entity;          // 0x40, what it's attached to
    void* body;              // 0x44, the body of that, null for its rigidBody
    Vec4 pivot;              // 0x50, the pivot in it, then the axes
    Vec4 twist;              // 0x60
    Vec4 plane;              // 0x70
    int32_t usesRagdoll;     // 0x80, set for a ragdoll constraint, else a ball and socket
    float coneLimit;         // 0x84, the ragdoll's limits, the first three each both ways
    float twistLimit;        // 0x88
    float planeLimit;        // 0x8C
    float tau;               // 0x90
    float maxFrictionTorque; // 0x94
    int32_t copiesLayer;     // 0x98, set to give body the collision layer of ropeBody
    int32_t usesChain;       // 0x9C, set to make the body part of the rope's chain in place of a constraint
};

// What sits at an end of a rope; its functions come first, and null ones aren't called. The end is 0 or 1, and 2 for
// a kind 2 one that isn't a rope's.
struct RopeEnd
{
    void (*destroy)(RopeEnd* end);      // 0x00, destroys it
    int32_t (*isHolding)(RopeEnd* end); // 0x04, whether it holds anything
    int32_t (*holdsEntity)(RopeEnd* end, const Entity* entity); // 0x08, whether it holds that
    void (*letGo)(RopeEnd* end);                       // 0x0C, lets go of it
    int32_t (*attach)(RopeEnd* end, const RopeAttachBlock* block); // 0x10; the Xbox hands it three more zeros
    void (*onBodyRemoved)(RopeEnd* end, const Entity* entity); // 0x14, the entity's body is going, and may be replaced
    void (*addToWorld)(RopeEnd* end, Entity* rope, Entity* other, VehicleBlock* block, void* body, // 0x18
                  ModelInstance* model, const Vec4* pivot, int32_t which); // 0x18, puts it into the world
    void (*removeFromWorld)(RopeEnd* end);                       // 0x1C, takes it out
    void (*setEnabled)(RopeEnd* end, int32_t unk, int32_t unk2); // 0x20
    void (*setEntity)(RopeEnd* end, Entity* entity);             // 0x24
    int32_t (*ownsPhantom)(RopeEnd* end, const void* phantom);   // 0x28, whether that's its phantom
    void (*step)(RopeEnd* end, float deltaTime);                 // 0x2C, its step
    void (*lateStep)(RopeEnd* end, const Vec4* position, const Vec4* rotation); // 0x30, its step after the physics
    int32_t (*marksBody)(RopeEnd* end); // 0x34, whether its body gets the properties 0x2025 and 0x201C
    // 0x38, moves what it holds over to the bodies of the parts that broke off.
    void (*onPartsBrokeOff)(RopeEnd* end, const BrokenOffPart* first, // 0x38
                  const BrokenOffPart* last);
    int32_t (*getHeldBox)(RopeEnd* end, Vec4* min, Vec4* max); // 0x3C, the box of what it holds, 0 without anything
    float (*getHeldMass)(RopeEnd* end);                        // 0x40, and its mass
};

// A kind 0 end, attached by a RopeAttachBlock; 92 bytes on the Xbox.
struct RopeEndKind0 : RopeEnd
{
    Entity* rope;                      // 0x44, the rope
    Entity* attachedEntity;            // 0x48, what it's attached to
    int32_t whichEnd;                  // 0x4C, which end it is
    int32_t isAttached;                // 0x50, set while it's attached
    int32_t usesChain;                 // 0x54, set when that's through the rope's chain
    HavokReferencedObject* constraint; // 0x58, else the constraint
};
RopeEnd* Rope_CreateEndKind0(); // inlined twice in Rope_Init
void Rope_GetClass_callback_82543738(RopeEnd* end);                                        // 0x82543738
int32_t Rope_GetClass_callback_82543770(RopeEnd* end, const RopeAttachBlock* block);       // 0x82543770
void Rope_GetClass_callback_82543938(RopeEnd* end, Entity* rope, Entity* other, VehicleBlock* block,
                                     void* body, ModelInstance* model, const Vec4* pivot, int32_t which); // 0x82543938
int32_t Rope_GetClass_callback_82543948(RopeEnd* end, const Entity* entity);               // 0x82543948
void Rope_GetClass_callback_helper_82543970(RopeEnd* end);                                 // 0x82543970

// A kind 1 end, a magnet joining with another one its phantom overlaps; a towbar has one too. 144 bytes on the Xbox.
struct RopeEndKind1 : RopeEnd
{
    RopeEndKind1* partner;             // 0x44, the one it's joined with
    int32_t isJoined;                  // 0x48, set while it is
    void* partnerBody;                 // 0x4C, that one's body
    HavokReferencedObject* constraint; // 0x50, the constraint the two share
    HavokReferencedObject* phantom;    // 0x54, its phantom
    Entity* owner;                     // 0x58, whose it is
    Entity* otherOwner;                // 0x5C, another entity that goes with it
    VehicleBlock* block;               // 0x60, a towbar's block
    int32_t seeksOthers;               // 0x64, set while it looks for others
    int32_t acceptsOthers;             // 0x68, set while others may take it
    int32_t makesConstraint;           // 0x6C, set to make the constraint, and never to join one of the same entity
    int32_t unk70; // 0x70, only cleared as they part
    float strength;   // 0x74, the constraint's strength, rising to 1
    float joinedTime; // 0x78, the time since it was joined
    void* body;       // 0x7C, its body
    Vec4 pivot;       // 0x80, the pivot in it
};
// Its phantom is a capsule of the radius, from its place that far along x.
RopeEnd* Rope_util_82543A78(float length, float radius);                                 // 0x82543A78
void Rope_util_callback(RopeEnd* end);                                                   // 0x82543C78
void vehicleBlockTowbar_InitClass_callback_helper(RopeEnd* end, float deltaTime);        // 0x82543CB8
void vehicleBlockTowbar_InitClass_callback_helper_82543D30(RopeEnd* end, const Vec4* position,
                                                           const Vec4* rotation);         // 0x82543D30
void vehicleBlockTowbar_InitClass_callback_helper_82544098(RopeEnd* end, Entity* rope, Entity* other,
                                                           VehicleBlock* block, void* body,
                                                           ModelInstance* model, const Vec4* pivot,
                                                           int32_t which);                // 0x82544098
void vehicleBlockTowbar_util_82544100(RopeEnd* end);                             // 0x82544100
void Rope_util_callback_82544160(RopeEnd* end, int32_t isEnabled, int32_t unk2); // 0x82544160
void Set32_5C(RopeEnd* end, Entity* entity);                                     // 0x82544170
int32_t Rope_util_callback_82544190(RopeEnd* end, const Entity* entity);         // 0x82544190
void vehicleBlockTowbar_Detach(RopeEnd* end);                                    // 0x825441B8
int32_t vehicleBlockTowbar_Attach(RopeEndKind1* end, RopeEndKind1* other);       // 0x82544380

// Something a kind 2 end holds; 128 bytes on the Xbox.
struct RopeEndHold
{
    int32_t isUsed;                // 0x00, set while it's used
    int32_t isJoined;                // 0x04, set once it's joined
    Vec4 ownPivot;                   // 0x10, the pivot in the end's own body
    Entity* entity;                // 0x20, what it holds
    void* body;                  // 0x24, the body of that
    Vec4 pivot;                   // 0x30, the pivot in it
    HavokReferencedObject* constraint; // 0x40, the constraint, null when the rope's chain goes on through the body
    int32_t lostBody;                // 0x44, set when the entity's body went, to find it again by object
    int32_t usesConstraint;                // 0x48, the contact's flag 1: held by a constraint, its mass not counted
    uint32_t object;               // 0x4C, the address of the object the part touched is, or 0
    Vec4 objectPivot;                   // 0x50, pivot in that object's space
    Vec4 touchPoint;                   // 0x60, where it was touched
    int32_t shapeKey;                // 0x70, the shape key of the part touched, or -1
    float savedLinearDamping;                  // 0x74, the body's +0x184 and +0x188 from before
    float savedAngularDamping; // 0x78
};

// A kind 2 end, a sticky ball holding up to six things it touches; 912 bytes on the Xbox.
struct RopeEndKind2 : RopeEnd
{
    static constexpr int32_t kHolds = 6;

    Entity* rope;              // 0x44, the rope
    Entity* owner;             // 0x48, who it belongs to
    int32_t whichEnd;          // 0x4C, which end it is, 2 for neither
    int32_t sticks;            // 0x50, set while it sticks to things
    int32_t holdCount;         // 0x54, how many it holds
    int32_t lastHoldCount;     // 0x58, and held last step
    void* body;                // 0x5C, its body
    ModelInstance* model;      // 0x60, its model, whose value 1 is set while it holds anything
    uint32_t stickCue;         // 0x64, the cue played when it sticks
    uint32_t letGoCue;         // 0x68, and when it lets go
    RopeEndHold holds[kHolds]; // 0x70
    float lastAskTime;         // 0x370, when it last asked for the net object of something it touched
    HavokReferencedObject* phantom; // 0x374, its phantom
    float phantomHalfSize; // 0x378, half that one's size
    float pull;            // 0x37C, how hard it's pulled to the heaviest body near
    int32_t pulls;         // 0x380, set while it is
};
RopeEnd* Rope_GetClass_callback_helper_825445B0(const AssetId* stickCue, const AssetId* letGoCue, float size,
                                                float pull);                        // 0x825445B0
void Rope_GetClass_callback_callback(RopeEnd* end);                                 // 0x82544758
void Rope_GetClass_callback_callback_82544798(RopeEnd* end, Entity* rope, Entity* other,
                                              VehicleBlock* block, void* body, ModelInstance* model,
                                              const Vec4* pivot, int32_t which); // 0x82544798
void Rope_GetClass_callback_callback_helper(RopeEnd* end);                          // 0x82544828
void Rope_GetClass_callback_callback_82544888(RopeEnd* end, float deltaTime);       // 0x82544888
void Rope_GetClass_callback_callback_82544B08(RopeEnd* end, const Vec4* position,
                                              const Vec4* rotation);                // 0x82544B08
void Rope_GetClass_callback_callback_82545288(RopeEnd* end, int32_t sticks, int32_t pulls); // 0x82545288
int32_t Rope_GetClass_callback_callback_82545298(RopeEnd* end);                     // 0x82545298
int32_t Rope_GetClass_callback_callback_825452B0(RopeEnd* end, const Entity* entity); // 0x825452B0
void Rope_GetClass_callback_callback_helper_825452F0(RopeEnd* end);                 // 0x825452F0
void Rope_GetClass_callback_callback_82545340(RopeEnd* end, const Entity* entity);  // 0x82545340
void Rope_GetClass_callback_callback_82545388(RopeEnd* end, const BrokenOffPart* first,
                                              const BrokenOffPart* last); // 0x82545388
int32_t Rope_GetClass_callback_callback_825454B0(RopeEnd* end, Vec4* min, Vec4* max); // 0x825454B0
float Rope_GetClass_callback_callback_82545590(RopeEnd* end);                       // 0x82545590
// Takes hold of the entity's body in the slot, or with -1 in a free one; 0 when there's none or it isn't local.
int32_t Rope_shared_82545610(RopeEndKind2* end, int32_t slot, Entity* entity, void* body, uint32_t object,
                             int32_t key, bool joinLater, int32_t usesConstraint, const Vec4& point, const Vec4& heldPivot,
                             const Vec4& ownPivot);                         // 0x82545610
void Rope_shared_82545860(RopeEndKind2* end, int32_t slot);                 // 0x82545860, joins what the slot holds
void Rope_shared_82545988(RopeEndKind2* end, int32_t slot);                 // 0x82545988, lets go of it
void Rope_GetClass_callback_callback_helper_82545B80(RopeEndKind2* end, int32_t slot); // 0x82545B80
