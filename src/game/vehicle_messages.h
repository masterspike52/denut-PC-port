#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/worlds.h"

struct Entity;
struct Profile;
struct VehicleBlock;

// The messages the vehicles answer or send that worlds.h and rope_ends.h don't have, by their string's order.
constexpr int32_t kVehicleMsgCarryActionLost = 8;             // objMsgId_Avatar_CarryActionLost
constexpr int32_t kVehicleMsgFindDamageType = 23;             // objMsgId_Avatar_FindDamageType
constexpr int32_t kVehicleMsgFlipStop = 25;                   // objMsgId_Avatar_FlipStop
constexpr int32_t kVehicleMsgFlipFindUpVector = 26;           // objMsgId_Avatar_FlipFindPreferredUpVector
constexpr int32_t kVehicleMsgInteractiveObjectQuery = 32;     // objMsgId_Avatar_InteractiveObjectQuery
constexpr int32_t kVehicleMsgCheckCollisionFxOverrides = 38;  // objMsgId_Avatar_CheckCollisionFxOverrides
constexpr int32_t kVehicleMsgPortalProximity = 49;            // objMsgId_Avatar_PortalProximity
constexpr int32_t kVehicleMsgSceneReplayCreateFunctional = 67; // objMsgId_Scene_Replay_Create_Functional
constexpr int32_t kVehicleMsgEnterVehicle = 169;              // objMsgId_Banjo_Actor_EnterVehicle
constexpr int32_t kVehicleMsgVehicleImpact = 181;             // objMsgId_Banjo_Actor_VehicleImpact
constexpr int32_t kVehicleMsgAttachToAttachPoint = 187;       // objMsgId_Banjo_Avatar_AttachToAttachPoint
constexpr int32_t kVehicleMsgFreeze = 190;                    // objMsgId_Banjo_Avatar_Freeze
constexpr int32_t kVehicleMsgHitByFire = 191;                 // objMsgId_Banjo_Avatar_HitByFire
constexpr int32_t kVehicleMsgGetClosestMatePoint = 193;       // objMsgId_Banjo_Avatar_GetClosestMatePoint
constexpr int32_t kVehicleMsgHitByDamageArea = 195;           // objMsgId_Banjo_Avatar_HitByDamageArea
constexpr int32_t kVehicleMsgHitByEMP = 196;                  // objMsgId_Banjo_Avatar_HitByEMP
constexpr int32_t kVehicleMsgInFlubber = 200;                 // objMsgId_Banjo_Avatar_InFlubber
constexpr int32_t kVehicleMsgShouldApplyContainerEffect = 202; // objMsgId_Banjo_Avatar_ShouldApplyContainerEffect
constexpr int32_t kVehicleMsgReduceGrip = 206;                // objMsgId_Banjo_Avatar_ReduceGrip
constexpr int32_t kVehicleMsgCanCarriedBeReattached = 219;    // objMsgId_Banjo_Avatar_Grab_CanCarriedBeReattached
constexpr int32_t kVehicleMsgGetWantedLiftForEditing = 220;   // objMsgId_Banjo_Avatar_Grab_GetWantedLiftForEditing
constexpr int32_t kVehicleMsgActivateEditorWithCarried = 221; // objMsgId_Banjo_Avatar_Grab_ActivateEditorWithCarried
constexpr int32_t kVehicleMsgIsCarried = 222;                 // objMsgId_Banjo_Avatar_Grab_IsCarried
constexpr int32_t kVehicleMsgRustBallAttached = 234;          // objMsgId_Banjo_Avatar_RustBallAttached
constexpr int32_t kVehicleMsgRustBallDetached = 235;          // objMsgId_Banjo_Avatar_RustBallDetached
constexpr int32_t kVehicleMsgCanBeBung = 257;                 // objMsgId_Banjo_Challenge_CanBeBung
constexpr int32_t kVehicleMsgAvatarBeingPushed = 271;         // objMsgId_Banjo_Scene_AvatarBeingPushed
constexpr int32_t kVehicleMsgVehicleDrop = 273;               // objMsgId_Banjo_Scene_Vehicle_Drop
constexpr int32_t kVehicleMsgGamePaused = 278;                // objMsgId_Banjo_Scene_GamePaused
constexpr int32_t kVehicleMsgActivateContainerContents = 302; // objMsgId_Banjo_Vehicle_ActivateContainerContents
constexpr int32_t kVehicleMsgGetActiveSpecOSpy = 306;         // objMsgId_Banjo_Vehicle_GetActiveSpecOSpy
constexpr int32_t kVehicleMsgGetCombinedFriction = 307;       // objMsgId_Banjo_Vehicle_GetCombinedFriction
constexpr int32_t kVehicleMsgGetNumberOfContainerObjects = 308; // objMsgId_Banjo_Vehicle_GetNumberOfContainerObjects
constexpr int32_t kVehicleMsgGruntbotAdded = 309;             // objMsgId_Banjo_Vehicle_GruntbotAdded
constexpr int32_t kVehicleMsgGruntbotRemoved = 310;           // objMsgId_Banjo_Vehicle_GruntbotRemoved
constexpr int32_t kVehicleMsgWeaponFire = 311;                // objMsgId_Banjo_Vehicle_WeaponFire
constexpr int32_t kVehicleMsgRewindStarting = 312;            // objMsgId_Banjo_Vehicle_RewindStarting
constexpr int32_t kVehicleMsgRestartEngineSounds = 314;       // objMsgId_Banjo_Vehicle_RestartEngineSounds
constexpr int32_t kVehicleMsgVehicleRemoved = 315;            // objMsgId_Banjo_VehicleBlock_VehicleRemoved
constexpr int32_t kVehicleMsgCollision = 316;                 // objMsgId_Banjo_VehicleBlock_Collision
constexpr int32_t kVehicleMsgGetAdvancedSettingsList = 323;   // objMsgId_Banjo_VehicleBlock_GetAdvancedSettingsList
constexpr int32_t kVehicleMsgSetUpModelForSetting = 324;      // objMsgId_Banjo_VehicleBlock_SetUpModelForSetting
constexpr int32_t kVehicleMsgTickModelForSetting = 325;       // objMsgId_Banjo_VehicleBlock_TickModelForSetting
constexpr int32_t kVehicleMsgGetContactedSurface = 328;       // objMsgId_Banjo_VehicleBlock_GetContactedSurface
constexpr int32_t kVehicleMsgGotContact = 331;               // objMsgId_Banjo_VehicleBlock_GotContact
constexpr int32_t kVehicleMsgGetConnectedVehicle = 333;       // objMsgId_Banjo_VehicleBlock_GetConnectedVehicle

// WorldMessage_Init only clears the Xbox size, so make them with {}.
struct VehicleMessageInt : WorldMessage // the ones with one word, 8 bytes on the Xbox
{
    int32_t unk04;
};
struct VehicleMessageFloat : WorldMessage // likewise
{
    float unk04;
};
struct VehicleMessageEntity : WorldMessage // VehicleDrop, GetConnectedVehicle and RustBallDetached
{
    Entity* entity;  // 0x04
    int32_t handled; // 0x08, RustBallDetached's answer
};
struct VehicleMessageConnectedVehicle : WorldMessage // GetConnectedVehicle with its second answer, 12 bytes on the Xbox
{
    Entity* vehicle;     // 0x04, the vehicle the block is connected to
    VehicleBlock* block; // 0x08, the block of it
};
struct VehicleMessageFindUpVector : WorldMessage // 36 bytes on the Xbox
{
    int32_t hasUpVector;       // 0x04, the answer: set, upVector is wanted
    alignas(16) Vec4 upVector; // 0x10
    int32_t prefersZAxis;      // 0x20, set with it
};
struct VehicleMessageInteractive : WorldMessage // InteractiveObjectQuery, 16 bytes on the Xbox
{
    Entity* asker;               // 0x04, who asks
    uint32_t freeContainerCount; // 0x08, another answer
    uint32_t blockCount;         // 0x0C, the answer: a vehicle's blocks
};
struct VehicleMessageFxOverrides : WorldMessage // CheckCollisionFxOverrides, 32 bytes on the Xbox
{
    int32_t isScrape;                     // 0x04, set for a scrape
    int32_t isStrong;                     // 0x08
    const struct CollisionContact* unk0C; // 0x0C
    int32_t overridesOwn;                 // 0x10, set when playOwn is an answer
    int32_t playOwn;                      // 0x14
    int32_t overridesOther;               // 0x18, likewise with playOther
    int32_t playOther;                    // 0x1C
};
struct VehicleMessageEnterVehicle : WorldMessage // 16 bytes on the Xbox
{
    Entity* vehicle;                 // 0x04, the vehicle
    const struct Entity_C40* seat; // 0x08, the seat
    uint8_t entersAtOnce;                 // 0x0C, the rider's
};
struct VehicleMessageImpact : WorldMessage // VehicleImpact, 48 bytes on the Xbox
{
    alignas(16) Vec4 impact; // 0x10, the contact's normal times its strength
    int32_t side;            // 0x20, the side hit: 0 front, 1 left, 2 right or 3 rear
    Entity* vehicle;         // 0x24, the vehicle
    Entity* hitEntity;       // 0x28, what it hit
};
struct VehicleMessageCollision : WorldMessage // 12 bytes on the Xbox
{
    float strength; // 0x04, the contact's strength
    int32_t side;   // 0x08, the side
};
struct VehicleMessageContact : WorldMessage // GotContact, 8 bytes on the Xbox
{
    const struct CollisionContact* contact; // 0x04
};
struct VehicleMessageSurface : WorldMessage // GetContactedSurface, 16 bytes on the Xbox
{
    uint8_t surface; // 0x04, the surface a wheel touches, 25 for none
    uint32_t flags;  // 0x08, flags
    float skid;      // 0x0C, how much it skids
};
struct VehicleMessagePoint : WorldMessage // GetClosestMatePoint, 32 bytes on the Xbox
{
    int32_t unk04;
    int32_t onlyFreePoints;          // 0x08, set, only free points
    Entity* requester;               // 0x0C, who it's for
    struct VehicleBlockPoint* point; // 0x10, the answer: the point
    VehicleBlock* block;             // 0x14, its block
    Entity* vehicle;                 // 0x18, and the vehicle
    int32_t handled;                 // 0x1C, set by a vehicle
};
struct VehicleMessageAttach : WorldMessage // AttachToAttachPoint
{
    int32_t attachPoint[4]; // 0x04
};
struct VehicleMessageFreeze : WorldMessage // 20 bytes on the Xbox
{
    float duration;          // 0x04, how long
    float refreezeDelay;     // 0x08, and how long until it can freeze again
    VehicleBlock* block;     // 0x0C, the block hit
    int32_t notifiesRemotes; // 0x10, set for the other machines to be told
};
struct VehicleMessageDamageArea : WorldMessage // 52 bytes on the Xbox
{
    alignas(16) Vec4 centre; // 0x10, its centre
    float radius;            // 0x20, its radius
    int32_t damageRow;       // 0x24, its row of the damage table
    float damageScale;       // 0x28, the damage's scale
    InlineArray* hitBlocks;  // 0x2C, the blocks it has hit, or null
    int32_t didHit;          // 0x30, the answer: set when it hit
};
struct VehicleMessageEMP : WorldMessage // HitByEMP and InFlubber
{
    float duration; // 0x04
};
struct VehicleMessageContainerEffect : WorldMessage // ShouldApplyContainerEffect, 16 bytes on the Xbox
{
    void* body;          // 0x04, the body
    float maxSizeSq;     // 0x08, 1.5 times the square of the container's full size
    int32_t shouldApply; // 0x0C, cleared by a vehicle that won't have it
};
struct VehicleMessageGrip : WorldMessage // ReduceGrip, 16 bytes on the Xbox
{
    float duration;  // 0x04, how long
    float grip;      // 0x08, the grip left
    int32_t handled; // 0x0C, set by a vehicle
};
struct VehicleMessageFriction : WorldMessage // GetCombinedFriction, 12 bytes on the Xbox
{
    int32_t wheelsOnGround; // 0x04, the wheels on the ground
    float totalFriction;    // 0x08, their friction added up
};
struct VehicleMessageReattach : WorldMessage // CanCarriedBeReattached, 28 bytes on the Xbox
{
    Entity* unk04;            // 0x04, carried again
    Entity* carried;          // 0x08, what is carried
    Profile* player;          // 0x0C, the player carrying it
    uint32_t* packedPosition; // 0x10, where the packed position goes, or null
    Vec4* rotation;           // 0x14, and the rotation
    int32_t answer;           // 0x18, the answer
};
struct VehicleMessageActivateEditor : WorldMessage // ActivateEditorWithCarried, 32 bytes on the Xbox
{
    struct VehicleEditor* editor;    // 0x04, the editor
    Entity* vehicle;                 // 0x08, the vehicle to edit
    Profile* player;                 // 0x0C, the player
    int32_t bench;                   // 0x10
    const uint32_t* carriedPosition; // 0x14, what is carried's packed position, or null
    const Vec4* carriedRotation;     // 0x18, and its rotation
    int32_t handled;                 // 0x1C, set by a vehicle
};
struct VehicleMessageWantedLift : WorldMessage // GetWantedLiftForEditing, 20 bytes on the Xbox
{
    Entity* carried;                // 0x04, what is carried
    const uint32_t* packedPosition; // 0x08, its packed position on the vehicle
    int32_t turnIndex;              // 0x0C, and its kBlockTurns entry
    float wantedLift;               // 0x10, the answer
};
struct VehicleMessageRustBall : WorldMessage // RustBallAttached, 24 bytes on the Xbox
{
    Entity* ball; // 0x04, the ball
    float damageInterval; // 0x08, the time between its damage, for one ball
    float damageRow;      // 0x0C, the damage table's row
    uint32_t cue;         // 0x10, a cue
    int32_t handled;      // 0x14, set by a vehicle
};
struct VehicleMessageBung : WorldMessage // CanBeBung, 16 bytes on the Xbox
{
    float massLimit;   // 0x04, a container's leastKeptMass
    int32_t canBeBung; // 0x08, cleared by a vehicle
    float mass;        // 0x0C, its mass
};
struct VehicleMessageGruntbot : WorldMessage // GruntbotAdded and GruntbotRemoved, 12 bytes on the Xbox
{
    Entity* gruntbot; // 0x04, the gruntbot
    Entity* vehicle;  // 0x08, the vehicle
};
struct VehicleMessageBreakUp : WorldMessage // Vehicle_BreakUp and Vehicle_Merge, 16 bytes on the Xbox
{
    Entity* vehicle;     // 0x04, the vehicle
    Entity* mergeTarget; // 0x08, for a merge what it merges into
    Entity* newVehicle;  // 0x0C, for a break-up the new vehicle
};
struct VehicleMessageSettingsList : WorldMessage // GetAdvancedSettingsList, 12 bytes on the Xbox
{
    const struct ComponentInfoSetting* settings; // 0x04, the block's settings
    int32_t settingCount;                        // 0x08, their count
};
struct VehicleMessageSettingModel : WorldMessage // SetUpModelForSetting, 12 bytes on the Xbox, and TickModelForSetting
{
    struct ModelInstance* model; // 0x04
    int32_t setting;             // 0x08, the setting
    float time;                  // 0x0C, the tick's time
};
