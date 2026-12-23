#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// Showdown Town's own avatars. Each keeps its fields in its entity's 0xAC0 union (game/entity.h).

constexpr int32_t kObjMsgBanjoAvatarSetIndicatorStatus = 208; // objMsgId_Banjo_Avatar_SetIndicatorStatus
constexpr int32_t kObjMsgBanjoBoltHeadRegister = 237;         // objMsgId_Banjo_BoltHead_Register
constexpr int32_t kObjMsgBanjoBoltHeadActivated = 238;       // objMsgId_Banjo_BoltHead_Activated
constexpr int32_t kObjMsgBanjoBoltHeadLockOn = 240;           // objMsgId_Banjo_BoltHead_LockOn
constexpr int32_t kObjMsgBanjoBoltHeadRelease = 241;          // objMsgId_Banjo_BoltHead_Release
constexpr int32_t kObjMsgBanjoBoltHeadNextComboIndex = 242;   // objMsgId_Banjo_BoltHead_NextComboIndex
constexpr int32_t kObjMsgBanjoBoltHeadNextComboDigit = 243;   // objMsgId_Banjo_BoltHead_NextComboDigit
constexpr int32_t kObjMsgBanjoBoltHeadProgress = 244;         // objMsgId_Banjo_BoltHead_Progress
constexpr int32_t kObjMsgBanjoBoltHeadSetActiveStatus = 245;  // objMsgId_Banjo_BoltHead_SetActiveStatus
constexpr int32_t kObjMsgBanjoJiggyBanked = 266;              // objMsgId_Banjo_Jiggy_Banked
constexpr int32_t kObjMsgBanjoJiggyBeingSuckedUp = 267;       // objMsgId_Banjo_Jiggy_BeingSuckedUpByJiggyBank
constexpr int32_t kObjMsgBanjoJiggyBankSuckingUp = 269;       // objMsgId_Banjo_JiggyBank_AreJiggiesBeingSuckedUp
constexpr int32_t kObjMsgBanjoSceneVehicleHornActivated = 275; // objMsgId_Banjo_Scene_Vehicle_HornActivated
constexpr int32_t kObjMsgBanjoShowdownTownCraneGlobeIsOnMagnet = 280; // ..._ShowdownTown_CraneGlobeIsOnMagnet

struct WorldMessageIndicatorStatus : WorldMessage // objMsgId_Banjo_Avatar_SetIndicatorStatus, 8 bytes on the Xbox
{
    int32_t status; // 0x04
};
struct WorldMessageBoltHeadLockOn : WorldMessage // objMsgId_Banjo_BoltHead_LockOn, 96 bytes on the Xbox
{
    uint8_t unk04[0xC];
    int32_t canBeTurned;  // 0x10, the answer: whether it can be turned
    int32_t turnsInSteps; // 0x14, set by a bolt head that takes one step at a time
    uint8_t unk18[8];
    Vec4 standPosition;       // 0x20, with hasStandPosition where who turns it goes
    Vec4 standRotation;       // 0x30, and its rotation there
    int32_t hasStandPosition; // 0x40
    uint8_t unk44[0xC];
    Object* turner; // 0x50, the state that turns it
    uint8_t unk58[8];
};
static_assert(sizeof(WorldMessageBoltHeadLockOn) == 0x60);
struct WorldMessageBoltHeadProgress : WorldMessage // objMsgId_Banjo_BoltHead_Progress, 20 bytes on the Xbox
{
    float turns; // 0x04, how far it has turned
    int32_t isStep;     // 0x08, set on a step on
    int32_t isReversed; // 0x0C, set while it's turned the other way
    int32_t isOver;     // 0x10, the answer, set by one that's over
};
struct WorldMessageBoltHeadCombo : WorldMessage // objMsgId_Banjo_BoltHead_NextComboIndex and _NextComboDigit, 12 bytes
{
    int32_t isOver;    // 0x04, the answer
    int32_t direction; // 0x08, 1 or -1
};
struct WorldMessageBoltHeadRegister : WorldMessage // objMsgId_Banjo_BoltHead_Register, 44 bytes on the Xbox
{
    int32_t boltHeadId;        // 0x04, the id of the bolt head, 0 when it's sent to boltHead itself
    int32_t canBeTurned;       // 0x08, set while it can be turned
    int32_t releasesAfterTurn; // 0x0C
    int32_t combination;       // 0x10
    int32_t isSilent;          // 0x14
    float proximityRange;      // 0x18
    float waitTime;            // 0x1C
    Entity* turnedEntity;      // 0x20, what it turns
    Entity* boltHead;          // 0x24, the bolt head, when known
    int32_t isRegistered;      // 0x28, the answer
};
struct WorldMessageBoltHeadActiveStatus : WorldMessage // objMsgId_Banjo_BoltHead_SetActiveStatus, 12 bytes on the Xbox
{
    int32_t canBeTurned; // 0x04, whether it can be turned
    uint8_t boltHeadId;  // 0x08, the id of the bolt head it's for, 0 for any
    uint8_t unk09[3];
};
struct WorldMessageCheckInContainer : WorldMessage // objMsgId_Banjo_Vehicle_CheckInContainer, 20 bytes on the Xbox
{
    void* body;         // 0x04, the body asked about
    void* object;       // 0x08, or the object
    int32_t objectType; // 0x0C, or the object tag
    int32_t isInside;   // 0x10, the answer: whether it's inside
};
struct WorldMessageValue : WorldMessage // the messages with one word, 8 bytes on the Xbox
{
    int32_t answer; // 0x04
};
struct WorldMessageHornActivated : WorldMessage // objMsgId_Banjo_Scene_Vehicle_HornActivated, 32 bytes on the Xbox
{
    uint8_t unk04[0xC];
    Vec4 position; // 0x10, where
};

// The bolt heads' helpers; the element is the kind 33 one the entity's linkedElementId names.
// Registers the entity with its bolt head through objMsgId_Banjo_BoltHead_Register; its answer, or 0 without one.
int32_t Common_util_82542F10(Entity* entity, int32_t canBeTurned, int32_t releasesAfterTurn, int32_t combination, float proximityRange, float waitTime,
                             int32_t isSilent); // 0x82542F10
// Sends the bolt head objMsgId_Banjo_BoltHead_SetActiveStatus; 0 without one.
int32_t Common_util_82542FC8(Entity* entity, int32_t active); // 0x82542FC8

// Type 94: the crane with the magnet, which a bolt head turns; it drops the globe.
struct EntityAvatarShowDownTownCraneParams : AvatarParams
{
    AssetId cargoAsset;             // 0x1C0, what it picks up
    AssetId parentAsset;            // 0x1C4, the model of the world's that has it as an attachment
    AssetId attachmentAsset;        // 0x1C8, that attachment's model
    char doneFlagName[0x40];        // 0x1CC, the name of the flag set once its last cutscene is over
    char holdingFlagName[0x40];     // 0x20C, the name of the flag set while it holds something
    char replacementTypeName[0x40]; // 0x24C, the name of the object type that takes the place of what it holds
    uint8_t unk28C;                 // 0x28C
    uint8_t maxTurns;               // 0x28D, the turns of the bolt head from end to end
    uint8_t unk28E[2];
    float reachHalfWidth;    // 0x290, half the width of what the magnet reaches
    float reachDepth;        // 0x294, and how far down
    AssetId moveCutscene;    // 0x298, the cutscene its animation follows
    AssetId releaseCutscene; // 0x29C, the cutscene as it lets go
};
static_assert(sizeof(EntityAvatarShowDownTownCraneParams) == 0x2A0);

const ObjectClass* EntityAvatarShowDownTownCrane_GetClass();                             // 0x8224CEE0
void EntityAvatarShowDownTownCrane_GetSize(ObjectSizes* sizes);                          // 0x8241A8D8
int32_t EntityAvatarShowDownTownCrane_Init(Object* object, const ObjCreateParams* params); // 0x8241A8F0
void EntityAvatarShowDownTownCrane_Slot5(Entity* entity, GameWorld* world);      // 0x8241AAB8
void EntityAvatarShowDownTownCrane_HandleMessage(Object* object, void* message); // 0x8241AB80
void EntityAvatarShowDownTownCrane_Slot6(Entity* entity, GameWorld* world);      // 0x8241B0F0
void Group8241B360(Entity* entity, float time); // 0x8241B360, seeks its animation and its attachment's
void EntityAvatarShowDownTownCrane_GetClass_callback_helper(Entity* entity); // 0x8241B440, picks the next state
void EntityAvatarShowDownTownCrane_GetClass_callback_helper_8241B598(Entity* entity); // 0x8241B598, steps this one
void UsesStr_crane_speed(Entity* entity); // 0x8241B808, its animation, cutscene and sounds
// Takes hold of the object, or lets go of what it has for null.
void EntityAvatarShowDownTownCrane_util_8241BA48(Entity* entity, Entity* held); // 0x8241BA48
int32_t EntityAvatarShowDownTownCrane_util_8241BB70(Entity* entity, int32_t place); // 0x8241BB70, 0 without a locator
// Makes the object it picks up again, held, and tells type 337.
void UsesStr_Magnetic_attract_to_action_helper_8241BC20(Entity* entity);    // 0x8241BC20
void EntityAvatarShowDownTownCrane_SetState(Entity* entity, int32_t state); // 0x8241BCF8
// Has the magnet pull what it holds, or stops it.
void EntityAvatarShowDownTownCrane_GetClass_callback_helper_8241BFC0(Entity* entity, int32_t pull); // 0x8241BFC0
int32_t UsesStr_Magnetic_attract_to_action_helper_8241C070(Entity* entity); // 0x8241C070, 0 while its cutscene is up
int32_t UsesStr_Magnetic_attract_to_action_helper_8241C120(Entity* entity); // 0x8241C120, finds its attachment

// Type 95: the small crane, an attachment of the world's model, which lifts a crate as a bolt head turns.
struct EntityAvatarShowDownTownCraneSmallParams : AvatarParams
{
    char crateTypeName[0x40]; // 0x1C0, the name of the crate's object type
    uint8_t unk200[0x40];
    AssetId moveCutscene;      // 0x240, the cutscene its animation follows
    AssetId releaseCutscene;   // 0x244, the cutscene as it lets go
    AssetId attachmentAsset;   // 0x248, the attachment's model
    char attachmentName[0x20]; // 0x24C, and its name
    uint8_t maxTurns;          // 0x26C, the turns of the bolt head from end to end
    uint8_t unk26D[3];
};
static_assert(sizeof(EntityAvatarShowDownTownCraneSmallParams) == 0x270);

const ObjectClass* EntityAvatarShowDownTownCraneSmall_GetClass();                               // 0x821E27E8
void EntityAvatarShowDownTownCraneSmall_GetSize(ObjectSizes* sizes);                            // 0x82424EC8
int32_t EntityAvatarShowDownTownCraneSmall_Init(Object* object, const ObjCreateParams* params); // 0x82424EE0
void EntityAvatarShowDownTownCraneSmall_Slot5(Entity* entity, GameWorld* world);                // 0x82424FB0
void EntityAvatarShowDownTownCraneSmall_HandleMessage(Object* object, void* message);           // 0x82425078
void EntityAvatarShowDownTownCraneSmall_Slot6(Entity* entity, GameWorld* world);                // 0x82425368
void EntityAvatarShowDownTownCraneSmall_SetAnimTime(Entity* entity, float time);                // 0x82425390
int32_t EntityAvatarShowDownTownCraneSmall_shared(Entity* entity);              // 0x82425400, places its locator
void EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper(Entity* entity); // 0x824254B8, picks the next state
void EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper_824255F0(Entity* entity); // 0x824255F0, steps this one
void EntityAvatarShowDownTownCraneSmall_UpdateAnimAndSound(Entity* entity);                   // 0x82425868
int32_t EntityAvatarShowDownTownCraneSmall_GetClass_callback_helper_82425A70(Entity* entity); // 0x82425A70
void EntityAvatarShowDownTownCraneSmall_util_82425BA8(Entity* entity);           // 0x82425BA8, lets go of the crate
int32_t EntityAvatarShowDownTownCraneSmall_FindCrateLocator(Entity* entity);     // 0x82425C88
void EntityAvatarShowDownTownCraneSmall_SetState(Entity* entity, int32_t state); // 0x82425DC8
void EntityAvatarShowDownTownCraneSmall_util_82425FF0(Entity* entity, int32_t status); // 0x82425FF0
// The angles of the locator's axes; returns out.
float* EntityAvatarShowDownTownCraneSmall_util_82317590(float* out, const Effect* locator); // 0x82317590

// Type 96: a character on a crate that a horn scares off.
struct EntityAvatarShowDownTownGhostCharacterParams : AvatarParams
{
    float seatOffset[3]; // 0x1C0, where it sits, from the top of the object
    AssetId leaveScript; // 0x1CC, the script as it leaves
    uint32_t leftFlag;   // 0x1D0, the flag set then
    uint32_t seat;       // 0x1D4, what it sits on, an Entity as a 32-bit address
};
static_assert(sizeof(EntityAvatarShowDownTownGhostCharacterParams) == 0x1D8);

const ObjectClass* EntityAvatarShowDownTownGhostCharacter_GetClass();                               // 0x82235280
void EntityAvatarShowDownTownGhostCharacter_callback(ObjectSizes* sizes);                           // 0x823F8408
int32_t EntityAvatarShowDownTownGhostCharacter_Init(Object* object, const ObjCreateParams* params); // 0x8241C238
void EntityAvatarShowDownTownGhostCharacter_Slot5(Entity* entity, GameWorld* world);                // 0x8241C340
void EntityAvatarShowDownTownGhostCharacter_Slot6(Entity* entity, GameWorld* world);                // 0x8241C400
void EntityAvatarShowDownTownGhostCharacter_HandleMessage(Object* object, void* message);           // 0x8241C628
void UsesStr_getoffcrate_helper(Entity* entity); // 0x8241C880, sits it on the object, whose body it holds

// The entities something watches, told of each as it comes, stays and goes; 40 bytes on the Xbox. The breakable
// monitor has one too.
struct EntityPresenceTracker // 0x823FA928
{
    int32_t reportsAtOnce; // 0x00, set, onEnter and onStay are called as the entity is reported, else at the next step
    void (*onEnter)(Entity* owner, Entity* entity); // 0x04, for a new one
    void (*onStay)(Entity* owner, Entity* entity);  // 0x08, for one still there
    void (*onLeave)(Entity* owner, Entity* entity); // 0x0C, for one gone
    Entity* owner;       // 0x10, the owner
    InlineArray entries; // 0x14, TrackedPresence
};
struct TrackedPresence
{
    Entity* entity; // 0x00
    int32_t state;  // 0x04, 2 when new, 1 when seen again, 0 once a step has dealt with it
};
void EntityAvatarBreakableMonitor_util(EntityPresenceTracker* tracker, Entity* const* entity); // 0x823FA928, reports it

// Type 97: the jiggy bank. It pulls in the jiggies under it, keeps their bodies inside and shows the player's count.
struct EntityAvatarShowDownTownJiggyBankParams : AvatarParams
{
    char bankedTypeName[0x40]; // 0x1C0, the name of the object type it banks
    float reachRadius;         // 0x200, the radius it takes that in
    float reachDepth;          // 0x204, and how far down
    float bankDistance;        // 0x208, how near its point 0x10 one is banked
    uint32_t maxShownJiggies;  // 0x20C, the most jiggies it shows, 0 for any number
    AssetId jiggyAsset;        // 0x210, the jiggies' params
    AssetId digitModels[10]; // 0x214, the digits' models
    struct
    {
        uint8_t boltHeadId;       // 0x00, the id of a bolt head, 0 for none
        char jiggyFlagName[0x40]; // 0x01, the name of its jiggy's flag
    } boltHeadJiggies[6];       // 0x23C
    uint8_t unk3C2[2];
    AssetId boltHeadCutscene;     // 0x3C4, the cutscene a bolt head starts
    AssetId boltHeadLockedScript; // 0x3C8, a bolt head's script without boltHeadFlagName's flag
    AssetId boltHeadScript;       // 0x3CC, and with it
    char boltHeadFlagName[0x40];  // 0x3D0, the name of the flag the bolt heads need
    AssetId endingCutscene;       // 0x410, a demo's ending
    uint8_t unk414[4];
};
static_assert(sizeof(EntityAvatarShowDownTownJiggyBankParams) == 0x418);

// A jiggy on its way into the bank, 20 bytes on the Xbox.
struct JiggyBankPulled
{
    Entity* jiggy;               // 0x00
    float timeLeft;              // 0x04, the time it has left to get there
    int32_t wasMoved;            // 0x08, set once it has been put there instead
    uint32_t previousFilterInfo; // 0x0C, its body's collision layer before
    int32_t isPulled;            // 0x10, set while the bank's magnetAction pulls it
};
// A jiggy's body inside the bank, 192 bytes on the Xbox.
struct JiggyBankBody
{
    void* body;             // 0x00
    Matrix44 transform;     // 0x10, its transform
    CalloutEffects effects; // 0x50, its effects
};

const ObjectClass* EntityAvatarShowDownTownJiggyBank_GetClass();                               // 0x82223DC8
void EntityAvatarShowDownTownJiggyBank_GetSize(ObjectSizes* sizes);                            // 0x8241C9C0
int32_t EntityAvatarShowDownTownJiggyBank_Init(Object* object, const ObjCreateParams* params); // 0x8241C9D8
void EntityAvatarShowDownTownJiggyBank_Destroy(Object* object);                                // 0x8241CC50
void EntityAvatarShowDownTownJiggyBank_Slot5(Entity* entity, GameWorld* world);                // 0x8241CCE0
void EntityAvatarShowDownTownJiggyBank_Slot6(Entity* entity, GameWorld* world);                // 0x8241CE28
void EntityAvatarShowDownTownJiggyBank_HandleMessage(Object* object, void* message);           // 0x8241D0A8
WorldDrawEntry* EntityAvatarShowDownTownJiggyBank_Slot12(Entity* entity, void* const* localPlayers,
                                                                      WorldDrawList* list); // 0x8241D870
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper(Entity* entity, float time); // 0x8241DAA0
// Banks the jiggy, whose body it returns, or one without an object for null.
void* EntityAvatarShowDownTownJiggyBank_DepositJiggy(Entity* entity, Entity* jiggy); // 0x8241DD18
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper_8241DF70(Entity* entity); // 0x8241DF70, its effects
void UsesStr_JiggyBank_helper(Entity* entity); // 0x8241E088, makes the bodies of the jiggies already banked
// Takes out the jiggy farthest from the camera while the bank is out of sight.
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper_8241E7D0(Entity* entity); // 0x8241E7D0
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper_8241E960(Entity* entity); // 0x8241E960, the digits
JiggyBankBody* EntityAvatarShowDownTownJiggyBank_util_8241F400(Entity* entity, void* body); // 0x8241F400, keeps it in
void* EntityAvatarShowDownTownJiggyBank_util_helper(Entity* entity, Entity* jiggy); // 0x8241F558, takes its body over
void UsesStr_demo_logo_texture_callback(Entity* entity, Entity* jiggy); // 0x8241F690, starts pulling it in
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper_8241F838(Entity* entity); // 0x8241F838, a demo's ending
void UsesStr_JiggyBank_helper_8241FAF0(Entity* entity); // 0x8241FAF0, registers it with its bolt heads
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper_8241FBA8(Entity* entity,
                                                                         GameWorld* world); // 0x8241FBA8
// Draws the bound texture over the screen rect, its UVs running over the whole screen.
void EntityAvatarShowDownTownJiggyBank_GetClass_callback_helper_822E0708(const float* min,
                                                                         const float* max); // 0x822E0708
// A free body of the asset's shape; null for one without. The second loads the asset with the id, of type 5.
void* UsesStr_JiggyBank_helper_825489B8(HavokAsset* asset, float mass, float friction, float restitution, const Vec4& position,
                                        const Vec4& rotation); // 0x825489B8
void* EntityAvatarSphereDock_util_82548688(HavokAsset** out, const AssetId* id, float mass, float friction, float restitution,
                                           const Vec4& position, const Vec4& rotation); // 0x82548688
// The position of the model's point with the id in the entity's own space; 0 without one.
int32_t Group8230F020_823A8D40(const Entity* entity, uint16_t id, Vec4* out); // 0x823A8D40

// Type 98: something that stops working once a flag is set. The laser gate shares its params.
struct EntityAvatarShowDownTownFlagParams : AvatarParams
{
    char gameFlagName[0x40]; // 0x1C0, the name of the flag
};
static_assert(sizeof(EntityAvatarShowDownTownFlagParams) == 0x200);

const ObjectClass* EntityAvatarShowDownTownJiggyTamperer_GetClass();                     // 0x82244DA0
void EntityAvatarShowDownTownJiggyTamperer_HandleMessage(Object* object, void* message); // 0x8241FD28
// Once its flag is set, stops its animation and sound.
void EntityAvatarShowDownTownJiggyTamperer_GetClass_callback_helper(Entity* entity); // 0x8241FDE0
void MultiRef_callback_823F8A00(ObjectSizes* sizes);             // 0x823F8A00

// Type 100: a gate that blinks out for two seconds once hit by fire or opened by a bolt head.
const ObjectClass* EntityAvatarShowDownTownLaserGate_GetClass();                               // 0x8223C300
int32_t EntityAvatarShowDownTownLaserGate_Init(Object* object, const ObjCreateParams* params); // 0x82422D48
void EntityAvatarShowDownTownLaserGate_Slot5(Entity* entity, GameWorld* world);                // 0x82422DB0
void EntityAvatarShowDownTownLaserGate_HandleMessage(Object* object, void* message);           // 0x82422ED0

// Type 101: a lockup, which holds a jinjo or a minjo.
struct EntityAvatarShowDownTownLockupParams : AvatarParams
{
    uint8_t unk1C0[0x40];
    AssetId minjoDialog; // 0x200, the dialog as a minjo is locked up
};
static_assert(sizeof(EntityAvatarShowDownTownLockupParams) == 0x204);

const ObjectClass* EntityAvatarShowDownTownLockup_GetClass();                               // 0x821F0158
void EntityAvatarShowDownTownLockup_GetSize(ObjectSizes* sizes);                            // 0x82422FF8
int32_t EntityAvatarShowDownTownLockup_Init(Object* object, const ObjCreateParams* params); // 0x82423010
void EntityAvatarShowDownTownLockup_Slot5(Entity* entity, GameWorld* world);                // 0x82423088
void EntityAvatarShowDownTownLockup_HandleMessage(Object* object, void* message);           // 0x82423170
void EntityAvatarShowDownTownLockup_GetClass_callback_helper(Entity* entity); // 0x82423368, frees its jinjo

// Type 102: LOG's palace, whose bolt head brings out an object for each of its five flags in turn.
struct EntityAvatarShowDownTownLOGsPalaceParams : AvatarParams
{
    struct
    {
        char gameFlagName[0x40];     // 0x00, the name of the flag
        AssetId objectAsset;         // 0x40, the object's params
        AssetId enoughJiggiesDialog; // 0x44, the dialog as enough jiggies are banked
        uint32_t requiredJiggies;    // 0x48, how many that is
    } stages[5];                     // 0x1C0
    uint8_t unk33C[4];
};
static_assert(sizeof(EntityAvatarShowDownTownLOGsPalaceParams) == 0x340);

const ObjectClass* EntityAvatarShowDownTownLOGsPalace_GetClass();                               // 0x8224AD58
void EntityAvatarShowDownTownLOGsPalace_GetSize(ObjectSizes* sizes);                            // 0x82423410
int32_t EntityAvatarShowDownTownLOGsPalace_Init(Object* object, const ObjCreateParams* params); // 0x82423428
void EntityAvatarShowDownTownLOGsPalace_Destroy(Object* object);                                // 0x82423640
void EntityAvatarShowDownTownLOGsPalace_Slot5(Entity* entity, GameWorld* world);                // 0x82423678
void EntityAvatarShowDownTownLOGsPalace_Slot6(Entity* entity, GameWorld* world);                // 0x82423788
void EntityAvatarShowDownTownLOGsPalace_HandleMessage(Object* object, void* message);           // 0x82423800
bool EntityAvatarShowDownTownLOGsPalace_shared(Entity* entity);          // 0x82423BC0, makes the object again
bool EntityAvatarShowDownTownLOGsPalace_shared_824240D8(Entity* entity); // 0x824240D8, true as it goes on to the next
// Gives the object's body its properties.
void EntityAvatarShowDownTownLOGsPalace_GetClass_callback_helper_824241C0(Entity* entity); // 0x824241C0
// Shows the indicator of the object, or of its dock while the player has it.
void EntityAvatarShowDownTownLOGsPalace_GetClass_callback_helper_82424270(Entity* entity,
                                                                          GameWorld* world); // 0x82424270
// Whether any of the level's entities has the object in its container.
int32_t EntityAvatarComponentCrate_util(GameWorld* world, Entity* object); // 0x82549AF0

// Type 99: the Jig-O-Vend, whose bolt head turns out the jiggies one of the player's counters holds.
struct EntityAvatarShowDownTownJigOVendParams : AvatarParams
{
    uint8_t unk1C0[0x40];
    char counterName[0x40];   // 0x200, the counter's name
    float jiggyLifetime;      // 0x240, how long a jiggy lasts
    float jiggySpeed;         // 0x244, how fast one comes out
    AssetId jiggyAsset;       // 0x248, the jiggies' params
    AssetId digitModels[10];  // 0x24C, the digits' models
    AssetId modelTexture;     // 0x274, the texture on its model
    AssetId readyCutscene;    // 0x278, the cutscene once there's something to turn out
    char readyFlagName[0x40]; // 0x27C, the name of the flag set after that, which the machine needs
    AssetId heldScript;       // 0x2BC, the script the first time its bolt head is held
    char heldFlagName[0x40];  // 0x2C0, the name of that one's flag
    float nearDistance;       // 0x300, how near the player starts nearScript
    AssetId nearScript;       // 0x304, the script the first time the player's near
    char nearFlagName[0x40];  // 0x308, the name of that one's flag
};
static_assert(sizeof(EntityAvatarShowDownTownJigOVendParams) == 0x348);

// A jiggy a Jig-O-Vend turned out, 20 bytes on the Xbox.
struct JigOVendJiggy
{
    Entity* jiggy;      // 0x00
    float outTime;      // 0x04, how long it has been out
    float leavingTime;  // 0x08, how long it has been going
    uint8_t isOut;      // 0x0C, set until it's gone
    uint8_t isLeaving;  // 0x0D, set once it's going
    uint8_t isFullSize; // 0x0E, set once it's its full size
    uint8_t isHalfSize; // 0x0F, set once it's half that
    uint8_t collides;   // 0x10, set once its body collides again
    uint8_t isBanked;   // 0x11, set once a jiggy bank pulls it in
};

const ObjectClass* EntityAvatarShowDownTownJigOVend_GetClass();                               // 0x8221E620
void EntityAvatarShowDownTownJigOVend_GetSize(ObjectSizes* sizes);                            // 0x8241FED0
int32_t EntityAvatarShowDownTownJigOVend_Init(Object* object, const ObjCreateParams* params); // 0x8241FEE8
void EntityAvatarShowDownTownJigOVend_Destroy(Object* object);                                // 0x824200A8
void EntityAvatarShowDownTownJigOVend_Slot5(Entity* entity, GameWorld* world);                // 0x82420118
void EntityAvatarShowDownTownJigOVend_Slot6(Entity* entity, GameWorld* world);                // 0x824204C0
void EntityAvatarShowDownTownJigOVend_HandleMessage(Object* object, void* message);           // 0x82420580
WorldDrawEntry* EntityAvatarShowDownTownJigOVend_Slot12(Entity* entity, void* const* localPlayers,
                                                                     WorldDrawList* list); // 0x82420AD8
void EntityAvatarShowDownTownJigOVend_SpawnJiggyAtLocator(Entity* entity);  // 0x82420BE8
void EntityAvatarShowDownTownJigOVend_UpdateSpawnedJiggies(Entity* entity); // 0x82420D00
int32_t Group8230F020_82420F50(Entity* entity); // 0x82420F50, starts the squares over it, 0 while they're up
// Where its "jiggySpawnLocator" is, the angles of its axis and the axis, each when asked for; 0 without one.
int32_t EntityAvatarShowDownTownJigOVend_GetSpawnLocatorTransform(Entity* entity, Vec4* position, float* angles,
                                                                  Vec4* axis); // 0x82421040
// The world position of the model's point, looked up by the id when it's null; 0 without one.
int32_t EntityAvatarShowDownTownJigOVend_GetClass_callback_helper_82421138(Entity* entity,
                                                                           const EntityAudioPoint10** point, Vec4* out,
                                                                           uint16_t id); // 0x82421138
void EntityAvatarShowDownTownJigOVend_GetClass_callback_helper(Entity* entity); // 0x82421240, the digits
// Saves its jiggies in the world's pending task, and makes those saved again.
void UsesStr_jiggySpawnLocator_helper_82422048(Entity* entity, const WorldMessageSerialise* message); // 0x82422048
void EntityAvatarShowDownTownJigOVend_GetClass_callback_helper_82422148(Entity* entity,
                                                                        GameWorld* world); // 0x82422148
// Hides the player and the object with tag 385, or shows them again.
void EntityAvatarShowDownTownJigOVend_GetClass_callback_helper_82422408(GameWorld* world,
                                                                        int32_t hide); // 0x82422408
// Its indicator, and the hologram of how many it has.
void EntityAvatarShowDownTownJigOVend_GetClass_callback_helper_82422528(Entity* entity,
                                                                        GameWorld* world); // 0x82422528

// Type 14's params, as EntityAvatarActorGenerator_Init (0x822EE208) reads them.
struct EntityAvatarActorGeneratorParams : AvatarParams
{
    uint32_t maxActors;           // 0x1C0, how many actors it makes, 0 for no end
    int32_t replacesGone;         // 0x1C4, set to make another for one gone
    uint32_t unk1C8;              // 0x1C8
    float firstDelay;             // 0x1CC, the time to the first
    float spawnInterval;          // 0x1D0, that after one is made
    float spawnIntervalVariation; // 0x1D4, and the most a random part adds to it
    int32_t waitsForObject;       // 0x1D8, set to wait for an object of the type
    char awaitedTypeName[0x40];   // 0x1DC, that type's name
    float awaitedDistance;        // 0x21C, how near it has to be
    int32_t awaitsOnlyFirst;      // 0x220, set to look for it only until an actor has been made
    int32_t waitsForCounter;      // 0x224, set to wait for the counter
    char counterName[0x40];       // 0x228, that counter's name
    uint32_t counterTarget;       // 0x268, what it has to reach
    AssetId actorAsset;           // 0x26C, the actor's params
    AssetId actorExtraAsset;      // 0x270, what it's spawned with, 0 for none
    int32_t picksFromList;        // 0x274, set to pick from actorListAsset
    AssetId actorListAsset;       // 0x278, a list of actors' params
    char droneActionName[0x40];   // 0x27C, the name of the drone action they start with
    Entity_AE0 appearance;        // 0x2BC, how they come and go
    float push[3];                // 0x2D8, the push each gets
    float pushVariation;          // 0x2E4, how much its strength varies
    float maxPushTurn;            // 0x2E8, the most it's turned
    float blockerHeight;          // 0x2EC, how far up the sphere that holds the next back is
    float blockerRadius;          // 0x2F0, its radius
    float minBlockerInterval;     // 0x2F4, the least time between looks at it
    float maxBlockerInterval;     // 0x2F8, and the most
};
static_assert(sizeof(EntityAvatarActorGeneratorParams) == 0x2FC);

// Type 103: a police spawner, an actor generator whose officer comes on a path at the times of day it works in.
struct EntityAvatarShowDownTownPoliceSpawnerParams : EntityAvatarActorGeneratorParams
{
    int32_t unk2FC;      // 0x2FC, whether 0x10 of the officer's body's flags64 is set
    uint16_t timesOfDay; // 0x300, a bit for each time of day
    uint8_t unk302[2];
};
static_assert(sizeof(EntityAvatarShowDownTownPoliceSpawnerParams) == 0x304);

const ObjectClass* EntityAvatarShowDownTownPoliceSpawner_GetClass();                               // 0x82226478
void EntityAvatarShowDownTownPoliceSpawner_GetSize(ObjectSizes* sizes);                            // 0x82424488
int32_t EntityAvatarShowDownTownPoliceSpawner_Init(Object* object, const ObjCreateParams* params); // 0x824244A0
void EntityAvatarShowDownTownPoliceSpawner_Slot5(Entity* entity, GameWorld* world);                // 0x824244D0
void j_Vehicle_IntegrateState(Entity* entity, GameWorld* world);                                   // 0x824244E8
void EntityAvatarShowDownTownPoliceSpawner_HandleMessage(Object* object, void* message);           // 0x824244F0
// The actor generator's own message handler, step and step after the physics, which the spawner goes on to.
void EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper(Object* object, void* message); // 0x82204548
void EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_8223B590(Entity* entity,
                                                                             GameWorld* world); // 0x8223B590
void j_Vehicle_IntegrateState_helper(Entity* entity, GameWorld* world); // 0x821B8390
// Takes where the actors go from the elements after the one with the id.
void EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_822EE3A8(Entity* entity,
                                                                             const LevelElementLists* lists,
                                                                             uint16_t id); // 0x822EE3A8
// Makes an actor, turned to the entity when there's one.
void EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_822EE488(Entity* entity,
                                                                             const Entity* facing); // 0x822EE488
// Whether what it waits for is near, looked for every 21 steps; out is only set as it's found.
int32_t EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_822EE810(Entity* entity,
                                                                                Entity** out); // 0x822EE810
// Picks the next actor's params and what it's spawned with, which is left alone for none.
void EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_822EE8D0(Entity* entity, AssetId* asset,
                                                                             AssetId* extraAsset); // 0x822EE8D0
void EntityAvatarShowDownTownPoliceSpawner_GetClass_callback_helper_822EEA08(Entity* entity,
                                                                             Entity* actor); // 0x822EEA08, pushes it

// Type 104: a safe house, whose two doors a bolt head opens once its flag is set.
struct EntityAvatarShowDownTownSafeHouseParams : AvatarParams
{
    char openFlagName[0x40];      // 0x1C0, the name of the flag set as they open
    char unlockFlagName[0x40];    // 0x200, the name of the flag that has the bolt head turn
    uint32_t progressBit;         // 0x240, its bit in progress flag set 4
    char numberCounterName[0x40]; // 0x244, the name of the counter that keeps its number
    AssetId openCutscene;         // 0x284, the cutscene as they open
    AssetId lockedDialog;         // 0x288, the dialog before that flag is set
    AssetId numberDialog;         // 0x28C, and after, which shows the number
};
static_assert(sizeof(EntityAvatarShowDownTownSafeHouseParams) == 0x290);

const ObjectClass* EntityAvatarShowDownTownSafeHouse_GetClass();                               // 0x821ED0A8
void EntityAvatarShowDownTownSafeHouse_GetSize(ObjectSizes* sizes);                            // 0x82424820
int32_t EntityAvatarShowDownTownSafeHouse_Init(Object* object, const ObjCreateParams* params); // 0x82424838
void EntityAvatarShowDownTownSafeHouse_Slot6(Entity* entity, GameWorld* world);                // 0x82424938
void EntityAvatarShowDownTownSafeHouse_HandleMessage(Object* object, void* message);           // 0x82424988
// Frees its doors; the first time, sets its flag and plays its cutscene.
void EntityAvatarShowDownTownSafeHouse_GetClass_callback_helper(Entity* entity, int32_t first); // 0x82424D68

// Type 105: a warp pad; what else it does is in game/warp_pad.h, with its params.
const ObjectClass* EntityAvatarShowDownTownWarpPad_GetClass();                     // 0x82426070
void EntityAvatarShowDownTownWarpPad_GetSize(ObjectSizes* sizes);                  // 0x82426058
void EntityAvatarShowDownTownWarpPad_Slot5(Entity* entity, GameWorld* world);      // 0x82426220
void EntityAvatarShowDownTownWarpPad_HandleMessage(Object* object, void* message); // 0x82426588
void EntityAvatarShowDownTownWarpPad_Slot6(Entity* entity, GameWorld* world);      // 0x82426940
// Takes where the player leaves it from its level element, facing the other way.
void EntityAvatarShowDownTownWarpPad_GetClass_callback_helper_82428050(Entity* entity); // 0x82428050
