#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/worlds.h"

struct Entity;
struct VehicleBlock;

// The messages the vehicle blocks answer or send that worlds.h and rope_ends.h don't have, by their string's order.
constexpr int32_t kBlockMsgAvatarFindDamageType = 23;       // objMsgId_Avatar_FindDamageType
constexpr int32_t kBlockMsgPlayingChildSlideSound = 34;     // objMsgId_Avatar_PlayingChildSlideSound
constexpr int32_t kBlockMsgVehicleBlockCollision = 316;    // objMsgId_Banjo_VehicleBlock_Collision

constexpr int32_t kBlockMsgInContainer = 197;               // objMsgId_Banjo_Avatar_InContainer
constexpr int32_t kBlockMsgVehicleAvailable = 301;          // objMsgId_Banjo_Vehicle_Available
constexpr int32_t kBlockMsgCheckForContainers = 303;        // objMsgId_Banjo_Vehicle_CheckForContainers
constexpr int32_t kBlockMsgWeaponFire = 317;                // objMsgId_Banjo_VehicleBlock_WeaponFire
constexpr int32_t kBlockMsgWeaponGetAIParams = 318;         // objMsgId_Banjo_VehicleBlock_WeaponGetAIParams
constexpr int32_t kBlockMsgEject = 319;                     // objMsgId_Banjo_VehicleBlock_Eject, a VehicleMessageFloat
constexpr int32_t kBlockMsgPreDriverEntering = 330;         // objMsgId_Banjo_VehicleBlock_PreDriverEntering
constexpr int32_t kBlockMsgProjectileExploded = 322;       // objMsgId_Banjo_VehicleBlock_ProjectileExploded
constexpr int32_t kBlockMsgStereo = 327;                    // objMsgId_Banjo_VehicleBlock_Stereo
constexpr int32_t kBlockMsgIsSyncingProjectiles = 329;     // objMsgId_Banjo_VehicleBlock_IsSyncingProjectiles

struct BlockMessageVehicleAvailable : WorldMessage // 92 bytes on the Xbox
{
    int32_t isHandled;              // 0x04
    Entity* vehicle;                // 0x08, the vehicle
    VehicleBlock* block;            // 0x0C, the block with a free place
    int32_t placeKind;              // 0x10, the place's kind
    int32_t placeIndex;             // 0x14, its index
    int32_t hasSecondPlace;         // 0x18, set when the block has a second place
    alignas(16) Vec4 blockPosition; // 0x20, where the block is
    Vec4 localPlacePosition;        // 0x30, where the place is on the vehicle
    float blockAngles[3];           // 0x40, the block's angles there
    int32_t isDriverSeat;           // 0x4C, the block's
    int32_t preferredKinds;         // 0x50
    int32_t ignoresSight;           // 0x54
    int32_t anyTurn;                // 0x58
};
struct BlockMessageWeaponFire : WorldMessage // Vehicle_WeaponFire, 16 bytes on the Xbox
{
    Entity* shooter;           // 0x04, who fires, or null for any
    int32_t ignoresOwnVehicle; // 0x08, set to leave out whether it would hit its own vehicle
    int32_t hasFired;          // 0x0C, set once one fired
};
struct BlockMessageBlockWeaponFire : WorldMessage // VehicleBlock_WeaponFire, 24 bytes on the Xbox
{
    VehicleBlock* block;      // 0x04
    Entity* vehicle;          // 0x08, its vehicle
    int32_t skipsSelfHitTest; // 0x0C, set to leave out whether it would hit its own vehicle
    int32_t skipsCanFireTest; // 0x10, set to leave out whether it can fire
    int32_t hasFired;         // 0x14, set when it fired
};
struct BlockMessageWeaponAIParams : WorldMessage // 20 bytes on the Xbox
{
    int32_t hasAnswered; // 0x04, set by a weapon
    int32_t pointsUp;    // 0x08
    float range;         // 0x0C
    float angle;         // 0x10
};
struct BlockMessageProjectileExploded : WorldMessage // 32 bytes on the Xbox
{
    alignas(16) Vec4 position; // 0x10, where
};
struct BlockMessageStereo : WorldMessage // 8 bytes on the Xbox
{
    int32_t unk04; // its track's unk04
};
struct BlockMessageSyncingProjectiles : WorldMessage // 8 bytes on the Xbox
{
    uint8_t isWeapon;         // 0x04, set by a weapon
    uint8_t hasNetProjectile; // 0x05, set while one of its projectiles has a net object
};
struct BlockMessageFindDamageType : WorldMessage
{
    struct Object* hitPart; // 0x04, the part hit, which a vehicle hands it on to, or null
    int32_t damageType; // 0x08, the answer: its row in the world's damage table
};
struct BlockMessageDrawIndicator : WorldMessage // objMsgId_Avatar_GetDrawIndicator, 36 bytes on the Xbox
{
    int32_t usesMiddle;    // 0x04
    int32_t showsHealth;   // 0x08
    int32_t indicatorType; // 0x0C
    Vec4 position;         // 0x10, where the arrow points
    int32_t drawsArrow;    // 0x20, cleared to hide the arrow
};
struct BlockMessageInContainer : WorldMessage // Banjo_Avatar_InContainer, 16 bytes on the Xbox
{
    int32_t isInside;        // 0x04, set as it goes in, clear as it comes out
    void* body;              // 0x08, its body
    VehicleBlock* container; // 0x0C, the container
};
struct BlockMessageCheckForContainers : WorldMessage // 36 bytes on the Xbox
{
    alignas(16) Vec4 point;  // 0x10, a point
    VehicleBlock* container; // 0x20, the answer: the upright container nearest it
};
struct BlockMessageCheckInContainer : WorldMessage // 20 bytes on the Xbox
{
    void* body;        // 0x04, the body asked about
    Entity* object;    // 0x08, or the object
    int32_t objectTag; // 0x0C, or the object tag
    int32_t isInside;  // 0x10, the answer: whether it's inside
};
struct BlockMessageContainerCount : WorldMessage // Vehicle_GetNumberOfContainerObjects, 12 bytes on the Xbox
{
    int32_t entryCount;   // 0x04, how many
    int32_t countedCount; // 0x08, and how many of those with property 8227
};
struct BlockMessageCollision : WorldMessage
{
    uint8_t unk04[4];
    int32_t animationIndex; // 0x08, states 4 on play for it
};
