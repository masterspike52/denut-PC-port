#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct Entity;
struct Profile;
struct GameWorld;

// What a vehicle is spawned from: where, turned how, into which world; its vf1 spawns it.
class VehicleSpawner // 0x8211E56C
{
public:
    VehicleSpawner(GameWorld* world, const Vec4* position, const Vec4* rotation); // 0x8254CAD0
    virtual ~VehicleSpawner(); // 0x824EAE10
    virtual Entity* vf1();     // 0x8254CB50

    static void operator delete(void* block); // Mem_Free

    Vec4 position;          // 0x10, the position
    Vec4 rotation;          // 0x20, the rotation quaternion, identity when none was given
    GameWorld* world;       // 0x30, the world
    uint8_t hasRotation;    // 0x34, set when a rotation was given
    uint8_t isRaised;       // 0x35, Common_util_8254E9B0's raise flag
    uint8_t isCentred;      // 0x36, and its centre flag
    int32_t gameRef;        // 0x38, the params'
    uint8_t staysAfterGame; // 0x3C, the params'
    Profile* player;        // 0x40, the vehicle's ownerPlayer, the player it's for
    int32_t typeBits;       // 0x44, the params' when set
    uint16_t elementId;     // 0x48, a level element id, 0 for none
    int32_t driver;         // 0x4C, the params'
    int32_t secondRider;    // 0x50, likewise
    int32_t passenger;      // 0x54, likewise
    uint8_t unk58;          // 0x58
};

Entity* FnTable821007C8_util_8254CB50(VehicleSpawner* spawn); // 0x8254CB50, vf1
Entity* UsesStr_vehicle_params(const VehicleSpawner* spawn);  // 0x8254CBB0

struct VehicleBlock;

// Vtable off_8211E574: spawns the vehicle around one block, turned by its kBlockTurns entry.
class SingleBlockSpawner : public VehicleSpawner
{
public:
    using VehicleSpawner::VehicleSpawner;
    Entity* vf1() override; // 0x8254CD78

    VehicleBlock* block = nullptr; // 0x60, the block
    int32_t turn = 0;              // 0x64, its kBlockTurns entry
};

Entity* FnTable82100A40_util_8254CD78(SingleBlockSpawner* spawn); // 0x8254CD78, vf1

struct Array;
class MultiplayerObject;

// Vtable 0x8214B974: spawns a vehicle holding the blocks Vehicle_util_825ED570 splits off.
class SplitVehicleSpawner : public VehicleSpawner
{
public:
    using VehicleSpawner::VehicleSpawner;
    Entity* vf1() override; // 0x8254CCE8

    Array* blocks = nullptr; // 0x60, the blocks, 4 bytes each on the Xbox
};

Entity* VehicleNetObj_util_8254CCE8(SplitVehicleSpawner* spawn); // 0x8254CCE8, vf1

// Vtable 0x8214B984: spawns a bare vehicle for a networked object and stamps its blueprint asset on it.
class NetVehicleSpawner : public VehicleSpawner
{
public:
    using VehicleSpawner::VehicleSpawner;
    Entity* vf1() override; // 0x8254D498

    MultiplayerObject* netObject = nullptr; // 0x60, what Object_Create gets as the net object
    AssetId blueprintId = 0;                // 0x64, the vehicle's spawnBlueprintId
};

Entity* UsesStr_vehicle_params_8254D498(NetVehicleSpawner* spawn); // 0x8254D498, vf1

// 36 bytes: one block of a blueprint asset.
struct VehicleBlueprintBlock
{
    uint8_t cell[3];     // 0x00, the packed grid position's parts, which Common_util_helper_8254E518 reads
    uint8_t looseId;     // 0x03, unless the spawner's makesLooseBlocks is set, only blocks with it clear are made
    uint8_t hasColour;   // 0x04, set when colour overrides the block asset's colour
    uint8_t setting;     // 0x05, the block's
    uint8_t kindPlusOne; // 0x06, the block's limit category plus 1, or 0 for its asset's
    uint8_t unk07;
    AssetId asset;    // 0x08, the block's asset
    float angles[3];           // 0x0C, its angles: pitch, yaw and roll
    uint32_t colour;           // 0x18, its colour
    uint32_t firstButtonBits;  // 0x1C, bits added to the block's first buttonEntries entry's buttons
    uint32_t secondButtonBits; // 0x20, and to its second when it has more than one
};
static_assert(sizeof(VehicleBlueprintBlock) == 0x24);

void Common_util_helper_8254E518(const VehicleBlueprintBlock* block, uint32_t* position, Vec4* turn); // 0x8254E518
uint32_t Common_util_helper_8254DE18(const VehicleBlueprintBlock* blocks, int32_t count); // 0x8254DE18, the grid size
// A block asset's section, or null when it lacks it.
const uint32_t* vehicleBlock_util_822D6250(const uint32_t* data, int32_t section); // 0x822D6250

// A blueprint asset: the blocks of a vehicle.
struct VehicleBlueprint
{
    uint16_t blockCount; // 0x00, the blocks
    uint8_t isConnected; // 0x02, set when the vehicle had one block group (its blockGroups count)
    uint8_t flags;       // 0x03, flags; 0x02 sets the vehicle's vehicleFlags bit 0x2000
    float topSpeed;      // 0x04, the larger of the vehicle's driveSummary topSpeed and wingTopSpeed
    float fuelCapacity;  // 0x08, its
    float ammoCapacity;  // 0x0C, likewise
    float weight;          // 0x10, the blocks' value together
    float averageBlockHealth; // 0x14, the vehicle's
    uint32_t blockBits;    // 0x18, its blocks'
    int32_t hasDriverSeat; // 0x1C, set when a block has its isDriverSeat
    char name[0x40];           // 0x20, a vehicle text key, or while nameIsText is set the name itself in UTF-16
    AssetId buttonAssets[3];   // 0x60, the vehicle's, none when zero
    uint32_t buttonEntries[3]; // 0x6C, the entry each applies to
    uint8_t nameIsText;        // 0x78
    uint8_t unk79[3];
    VehicleBlueprintBlock blocks[1]; // 0x7C, blockCount of them
};
static_assert(offsetof(VehicleBlueprint, blocks) == 0x7C);

void VehicleBlueprint_GetDisplayName(const VehicleBlueprint* blueprint, char16_t* out, int32_t capacity); // 0x8254B820
void Group8254B3C0(const VehicleBlueprint* blueprint, Vec4* out); // 0x8254B3C0, its grid extent plus one cell
bool VehicleBlueprint_GetNameOrCreateNew(const AssetId* blueprint, char16_t* out, int32_t capacity,
                                         Profile* player); // 0x8254B730, false with the create-new text
// Hands out the blueprint's five stats, block count and isConnected.
void UsesStr_Create_New_helper_8254B8C0(const VehicleBlueprint* blueprint, float* topSpeed, float* fuelCapacity, float* ammoCapacity,
                                        float* weight, float* averageBlockHealth, int32_t* blocks,
                                        int32_t* isConnected); // 0x8254B8C0

// Marks in removed, one word a block, the blocks the level's game takes off the blueprint.
struct WorldLevel;
void Common_util_helper_8250FD28(WorldLevel* level, const VehicleBlueprint* blueprint,
                                 int32_t* removed);             // 0x8250FD28
// Whether the blueprint breaks the level game's limits on value, blocks or a category's blocks; under is set when it
// falls short of one.
bool UsesStr_Create_New_helper_8250FB90(WorldLevel* level, const VehicleBlueprint* blueprint,
                                        int32_t* under); // 0x8250FB90
int Sort_CompareFloatAt4Descending(const void* a, const void* b); // 0x82510098

struct Array;

// Vtable 0x821461B0: spawns the vehicle a blueprint describes around the position.
class BlueprintSpawner : public VehicleSpawner
{
public:
    using VehicleSpawner::VehicleSpawner;
    Entity* vf1() override; // 0x8254CEF0

    const VehicleBlueprint* blueprint = nullptr; // 0x60, the blueprint
    Array* modelBlocks = nullptr; // 0x64, blueprint blocks to leave as models, which it takes out as it finds them
    int32_t makesLooseBlocks = 0; // 0x68, set to make the blocks whose looseId is set too
    uint8_t unk6C[4]{};
};

Entity* Common_util_8254CEF0(BlueprintSpawner* spawn); // 0x8254CEF0, vf1

// Vtable 0x8214B97C: a BlueprintSpawner that holds its blueprint asset and stamps it on the vehicle.
class BlueprintAssetSpawner : public BlueprintSpawner
{
public:
    BlueprintAssetSpawner(GameWorld* world, const AssetId* blueprint, const Vec4* position,
                  const Vec4* rotation); // 0x8254D2C8
    ~BlueprintAssetSpawner() override;   // 0x8254D3D8; 0x8254D340 is the deleting one
    Entity* vf1() override;              // 0x8254D398

    AssetId blueprintId; // 0x70, the blueprint
};

Entity* Unreferenced_8254D398(BlueprintAssetSpawner* spawn); // 0x8254D398, vf1

struct Cutscene;

// Vtable 0x8214B98C: a BlueprintAssetSpawner a cutscene spawns its actor's vehicle with, with up to three riders.
class CutsceneVehicleSpawner : public BlueprintAssetSpawner
{
public:
    CutsceneVehicleSpawner(GameWorld* world, const AssetId* blueprint, const AssetId* rider, const AssetId* rider2,
                  const AssetId* rider3, Cutscene* cutscene, int32_t index, float suspensionShare, const Vec4* actorOffset,
                  int32_t isKeyframed, const Vec4* position, const Vec4* rotation); // 0x8254D570
    ~CutsceneVehicleSpawner() override; // 0x8254CA78 without the free
    Entity* vf1() override;             // 0x8254D6E8

    Vec4 actorOffset;      // 0x80, the vehicle's
    int32_t isKeyframed;   // 0x90, likewise
    float suspensionShare; // 0x94, its suspensionShare before the clamp
    Cutscene* cutscene;    // 0x98, the cutscene
    int32_t actorIndex;    // 0x9C, the actor's index in it
};

Entity* WorldHook1_callback_helper_8254D6E8(CutsceneVehicleSpawner* spawn); // 0x8254D6E8, vf1
// The world's cutscene spawn callback: spawns the actor's blueprint, unless it's a storage id, and marks it.
Entity* WorldHook1_callback_8254DC28(Cutscene* cutscene, GameWorld* world, int32_t index, Vec4* position,
                                     Vec4* rotation, uint32_t* blueprint, uint32_t* rider, uint32_t* rider2,
                                     uint32_t* rider3, const Vec4* actorOffset, int32_t isKeyframed, float suspensionShare,
                                     int32_t* spawned); // 0x8254DC28

// Loads the player's blueprint and spawns it, leaving the blocks the player lacks as models; driver to elementId go to
// the spawner's fields of those names.
Entity* Common_util_helper_824FAD28(GameWorld* world, Profile* player, const AssetId* blueprint,
                                    const Vec4* position, const Vec4* rotation, int32_t driver, int32_t secondRider,
                                    int32_t passenger, int32_t gameRef, bool staysAfterGame, int32_t typeBits,
                                    uint16_t elementId); // 0x824FAD28

// Vtable 0x82121C3C: spawns the player's blueprint through Common_util_helper_824FAD28 and stamps it on the vehicle.
class PlayerBlueprintSpawner : public VehicleSpawner
{
public:
    using VehicleSpawner::VehicleSpawner;
    Entity* vf1() override; // 0x8254D428

    AssetId blueprintId = 0; // 0x60, the blueprint
};

Entity* Common_util_8254D428(PlayerBlueprintSpawner* spawn); // 0x8254D428, vf1

void Common_util_helper_825D83D0(Entity* vehicle); // 0x825D83D0

// A vehicle's asset buttons: flags 0x1000, 0x2000 and 0x4000 each give an asset its blocks with the same asset
// answer to on one entry, and the face button menu shows the asset's icon.
bool entityStateDriveVehicle_util_8223F950(const Entity* vehicle, uint32_t button, AssetId* asset,
                                           uint32_t* entry); // 0x8223F950, false without the flag
uint32_t ComponentSelection_util_825D8778(const Entity* vehicle, const AssetId* asset,
                                          uint32_t entry); // 0x825D8778, the flags naming the asset and entry
// Adds the mask to the bits of the matching blocks' entry, or with replace sets them to it; then takes the flags.
void entityStateDriveVehicle_util_825D8088(Entity* vehicle, const AssetId* asset, uint32_t mask, uint32_t entry,
                                           int32_t replace); // 0x825D8088
// Takes the mask off the matching blocks' entry, stopping the ones it was on, and drops the asset's flags.
void entityStateDriveVehicle_util_825D8230(Entity* vehicle, const AssetId* asset, uint32_t mask,
                                           uint32_t entry); // 0x825D8230
// Gives the block's entries the vehicle's matching flags, or free ones, then updates the driver's menu.
void Vehicle_util_825D8480(Entity* vehicle, VehicleBlock* block); // 0x825D8480
// Takes back the vehicle bits of a leaving block's entries and hands the freed ones on, then updates the driver's menu.
void Vehicle_util_825D85A0(Entity* vehicle, VehicleBlock* block); // 0x825D85A0
// How many sit in the vehicle's parts of the kind, 1 for any, counting its attached entities' parts too.
int32_t Common_util_8223EBF0(const Entity* vehicle, int32_t kind); // 0x8223EBF0
// Moves to the split vehicle the riders whose seats went with it or that only it has room for.
void Vehicle_util_helper_825F6848(Entity* vehicle, Entity* split); // 0x825F6848
Entity* Common_util_8254B988(const Entity* vehicle); // 0x8254B988, who's in its part of kind 2
// Counts the places in the vehicle's parts of the kind (1 for any) and, with placeKind, of that place kind. With
// free, only empty unclaimed places count, less the riders of the kind on their way; never below 0.
int32_t Vehicle_util_825F6710(const Entity* vehicle, int32_t kind, int32_t free, int32_t placeKind); // 0x825F6710
void Vehicle_util_825F6D48(Entity* vehicle, GameWorld* world); // 0x825F6D48
void Vehicle_util_825F7290(Entity* vehicle, GameWorld* world); // 0x825F7290
void Vehicle_util_825F6FC0(Entity* vehicle, GameWorld* world); // 0x825F6FC0
bool Common_util_825F7620(Entity* vehicle, void* entry);       // 0x825F7620
void Vehicle_DestroyBreakableConstraint(Entity* vehicle, GameWorld* world); // 0x825F8108
void Vehicle_CreateBreakableConstraint(Entity* vehicle, GameWorld* world);  // 0x825F7F20
void Vehicle_BuildPhysicsBody(Entity* vehicle, GameWorld* world);          // 0x825F8690
void Vehicle_BuildCollisionShape(Entity* vehicle);                                // 0x825DA220
class HavokReferencedObject* Vehicle_CreateRigidBody(Entity* vehicle, float mass); // 0x825F87D0
bool Vehicle_util_helper_825F8930(const struct Entity_C10Vehicle* parts, struct HavokMassProperties* out,
                                  float* ratio); // 0x825F8930
void Common_util_8225FD98(void* body, const Vec4& linear, const Vec4& angular); // 0x8225FD98
void Vehicle_util_825F82A8(Entity* vehicle, void* body);                   // 0x825F82A8
bool Vehicle_util_825F84C8(Entity* vehicle);                               // 0x825F84C8
Vec4 Vehicle_util_825F85C0(const Vec4& axis);                              // 0x825F85C0
void Vehicle_SetBreakableConstraintInWorld(Entity* vehicle, bool inWorld); // 0x825F8220
void Vehicle_util_8229F1C8(Entity* vehicle);                               // 0x8229F1C8
void RigidBodyPhysics_825F6E48(Entity* vehicle);                           // 0x825F6E48
class VehicleBodyProbe;                                                    // 0x82115EA0
class RigidBodyProbeListener;
void Vehicle_util_helper_825F7858(Entity* vehicle, VehicleBodyProbe* probe); // 0x825F7858
void Vehicle_util_helper_825DC1D0(Entity* vehicle);                          // 0x825DC1D0
void Common_util_825DC3A0(Entity* vehicle, int32_t off); // 0x825DC3A0, its controllers and probeListener too
bool Common_util_825F75C0(Entity* vehicle, RigidBodyProbeListener* listener);   // 0x825F75C0
float Vehicle_GetSpeedMph(const Entity* vehicle);                                // 0x822427E8
float Vehicle_util_825DC2F0(const Entity* vehicle);                              // 0x825DC2F0
void Common_util_825DC418(const Entity* vehicle, const struct Entity_18E8_08* entry, float* out); // 0x825DC418
bool Common_util_822012A8(const Entity* entity);                                 // 0x822012A8
struct WorldPad* Common_util_8227D588(const Entity* entity);                      // 0x8227D588
struct Entity_18E8_08* Common_util_82201350(const Entity* vehicle, bool evenIfSuspended); // 0x82201350
void Vehicle_ReleaseCollisionShape(Entity* vehicle);                                      // 0x825DA450
void Common_util_8229EDF8(Entity* entity);                                                // 0x8229EDF8
void EntityAvatarShowDownTownJiggyBank_util_822ACE30(Entity* entity);             // 0x822ACE30
// Takes the entity's bodies, part entries and physics systems out of its world and lets them go.
void EntityAvatarShowDownTownJiggyBank_util_822AD8D0(Entity* entity); // 0x822AD8D0
struct Entity_758;
struct WorldPhysics;
class HavokReferencedObject;
void avatar_util_823495D0(Entity_758* entry, GameWorld* world); // 0x823495D0, the entry leaves the world
void avatar_util_helper_8234A118(Entity_758* entry);                     // 0x8234A118
void avatar_Slot6_helper_8234A040(Entity_758* entry);                    // 0x8234A040
void EntityAvatarShowDownTownJiggyBank_util_helper_82351780(HavokReferencedObject* system,
                                                            WorldPhysics* block,
                                                            GameWorld* world); // 0x82351780

// The best golf cart the first player has unlocked, 0 for none; the last one awards achievement 12.
void Unlockables_GetBestGolfCart(AssetId* out); // 0x8254BDB0

// Makes the block object the asset names in the world; colour overrides its asset's when given.
VehicleBlock* VehicleBlock_CreateFromAsset(const AssetId* id, const uint32_t* colour, GameWorld* world,
                                                   uint32_t typeBits, uint8_t isRemote); // 0x8254FAC0

// Puts the vehicle's health back to its maxHealth and ends the effects wreckTimeLeft and repairTimeLeft keep running.
void Unreferenced_helper_825D9EB0(Entity* vehicle); // 0x825D9EB0
// Clears its net object's flags, its 0x528 field when local, its 0x100 flag, and ends its damageEffect.
void Unreferenced_helper_825F32A8(Entity* vehicle); // 0x825F32A8

// Damages the vehicle from the source, or null; with cannotWreck set, damage that would wreck it is dropped.
void Vehicle_ApplyDamage(Entity* vehicle, float damage, const struct CollisionContact* source, bool cannotWreck); // 0x825D9C68
Entity* Common_util_82200AA0(const Entity* vehicle); // 0x82200AA0
void Vehicle_util_helper_82529BA8(Entity* vehicle);  // 0x82529BA8, event 27
void Vehicle_util_825DB4D8(Entity* vehicle, int32_t viewport, bool show, float seconds); // 0x825DB4D8
class MultiplayerObject;
// The vehicle's net object was damaged by the source; credits a kill once it's wrecked.
void UsesStr_banjobrawl_destroyedbyfriendlyfire(MultiplayerObject* net, const CollisionContact* source); // 0x825F26E8
// Puts the health in the vehicle's health, smoking it when it drops to 0.
void Vehicle_SetHealth(Entity* vehicle, float health);  // 0x825D9F80
void Vehicle_UpdateDamageStage(Entity* vehicle);        // 0x825DB098
void Vehicle_util_825D8B80(Entity* vehicle);            // 0x825D8B80, Vehicle_util_8260FD50 on each 4-flagged block
void Vehicle_util_822717D8(Entity* vehicle);            // 0x822717D8, event 26 when damageStage changes
void Vehicle_util_825296F0(Entity* vehicle, bool isOn); // 0x825296F0, event 119
