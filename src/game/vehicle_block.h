#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct Entity;
struct VehicleBlock;
struct GameWorld;

// A block's animation by state; each records its event while the current level script records the block.
void vehicleBlock_SetAnimMode(VehicleBlock* block, int32_t value); // 0x821C95F8, sets animMode, event 37
void vehicleBlock_PlayAnimation(VehicleBlock* block, const AssetId* anim, const AssetId* asset, int32_t isRunning,
                          float time, float speed, int32_t noFade); // 0x82600600, isRunning goes to Animation_Create
bool vehicleBlock_PlayAnimStateWithSpeed(VehicleBlock* block, int32_t state, float time, float speed,
                                      int32_t stopped, int32_t setTime, int32_t held); // 0x826004A0
void vehicleBlock_RecordAnimState(VehicleBlock* block, int32_t state, float time, float speed,
                                    int32_t stopped, int32_t setTime); // 0x82529C48, event 36
void vehicleBlock_UnregisterAndFree(VehicleBlock* block);                          // 0x8260FBC8
void vehicleBlock_SetModelValue(VehicleBlock* block, uint8_t index, uint8_t value); // 0x8260FDC8, event 34

// A vehicle block's class virtuals.
class VehicleBlockClass
{
public:
    virtual void GetSize() = 0;
    virtual void Init() = 0;
    virtual void Destroy() = 0;
    virtual void HandleMessage() = 0;
    virtual void CreateNetObject() = 0;
    virtual int32_t AttachToVehicle(Entity* vehicle, uint32_t position, int32_t rotation, uint32_t* shift, uint32_t flags) = 0;
    virtual void DetachFromVehicle(Entity* vehicle, GameWorld* world) = 0; // 825EDDA0: the block leaves the vehicle
    virtual void Update(Entity* vehicle, float dt) = 0; // its step
    virtual void SecondUpdate(Entity* vehicle, float dt) = 0; // another; the class table (vehicle_block_class.h) may lack it
    virtual void EnterWorld(Entity* vehicle, GameWorld* world) = 0;  // Vehicle_BuildPhysicsParts, every entry
    virtual void LeaveWorld(Entity* vehicle, GameWorld* world) = 0; // Vehicle_ReleasePhysicsParts, entries with flag 2
    virtual void AddShapes(Entity* vehicle) = 0; // Vehicle_BuildCollisionShape: the block adds its shapes
    virtual void RemovePhysics(Entity* vehicle) = 0; // Vehicle_ReleasePhysics lets the block's physics go with it
    virtual void OnDriverEntered(Entity* vehicle) = 0; // also on merging with riders aboard
    virtual void OnDriverLeft(Entity* vehicle) = 0; // also on splitting off, before its fired entries stop
    // Vehicle_BuildPhysicsFromBlocks: entries with flag 0x1000 add to the lists, those with 0x2000 read them.
    virtual void AddToPhysicsLists(struct VehiclePhysicsLists* lists) = 0;
    virtual void ReadPhysicsLists(struct VehiclePhysicsLists* lists) = 0;
    virtual void Refill(Entity* vehicle) = 0; // fills it up again: an energy shield's charge, a squirter's tank
    virtual void Fire(Entity* vehicle, int32_t index) = 0; // vehicleBlock_FireEntry fires the block with it
    virtual void StopFire(Entity* vehicle, int32_t index) = 0; // vehicleBlock_StopFireEntry stops it with it
    // Vehicle_SyncBlockStateWithSameKind pairs blocks of one kind: one fills the pair, which the other then takes.
    virtual void TakeNetPair(Entity* vehicle, int32_t* pair) = 0;
    virtual void FillNetPair(Entity* vehicle, int32_t* pair) = 0;
    virtual int32_t SendsNetPair() = 0; // set with FillNetPair, whether its net object sends the pair
    virtual void FireRemotely(Entity* vehicle) = 0;
    virtual int32_t CanFire(Entity* vehicle) = 0; // whether it can fire: 0 to 3
};

// Fires the block's entry once until it's cleared, refreshing its bones' script handles first.
void vehicleBlock_FireEntry(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8260FC20
// Stops the block's fired entry and clears it.
void vehicleBlock_StopFireEntry(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8260FD50
struct VehicleSeat;
int32_t Seat_GetRole(const VehicleSeat* seat); // 0x82617388, the way the player sits: 1, 2, 4, 8 or 16

// Adds the block to the vehicle at the packed position, turned by the kBlockTurns entry; 0 when it can't go there.
int32_t Vehicle_AddBlock(Entity* vehicle, VehicleBlock* block, uint32_t position,
                                      int32_t rotation, uint32_t* shift); // 0x825ED3E0
// Merges other's blocks into the vehicle at the offset, turned by the kBlockTurns entry; 0 past 250 blocks.
int32_t Vehicle_MergeFrom(Entity* vehicle, Entity* other, const uint32_t* offset, int32_t rotation,
                                      uint32_t* origin, int32_t extra, int32_t wheels); // 0x825ECD28
struct VehicleBlockGrid;
uint32_t VehicleBlockGrid_GetMergedSize(VehicleBlockGrid* grid, VehicleBlockGrid* other,
                                              const uint32_t* offset, const Vec4* rotation); // 0x825EBA90
void Vehicle_SetBeingEdited(Entity* vehicle, bool on); // 0x825E7F30, marks the vehicle being edited or not
void Vehicle_SetPhysicsRunFlags(Entity* vehicle, bool a, bool b, bool c, bool d); // 0x825F6F48, vehicleState bits
int32_t BlockTurn_FindByAxes(const Vec4& z, const Vec4& y); // 0x82367C40, the closest turn, or -1
void vehicleBlock_RecordDamageStage(VehicleBlock* block); // 0x82244B68, records its damageStage, event 28
void vehicleBlock_JoinNearbyPoints(VehicleBlock* block, VehicleBlock* other); // 0x82615DC8
struct VehicleBlockPoint;
void vehicleBlock_SetPointJoin(VehicleBlock* block, VehicleBlockPoint* point,
                                   VehicleBlock* other); // 0x82615CC8, joins the point to other
int32_t vehicleBlockWheel_AlignTurnToSeat(VehicleBlock* block, Entity* vehicle, int32_t rotation); // 0x8262A7E0
void Vehicle_RefreshGridBox(Entity* vehicle); // 0x821ECCE8, refreshes its box in its world's grid
void Vehicle_SyncBlockStateWithSameKind(Entity* vehicle, VehicleBlock* block); // 0x825D8D80
void vehicleBlock_UpdateLocalTransform(Entity* vehicle, VehicleBlock* block); // 0x8260E228, sets its localTransform
void vehicleBlock_PlacePoints(VehicleBlock* block); // 0x82615A80, places its points by localTransform
struct Array;
// Splits the blocks off the vehicle, into a new vehicle unless detach; gives the packed origin and offset.
Entity* Vehicle_SplitOffBlocks(Entity* vehicle, Array* blocks, uint32_t* origin, uint32_t* offset, int32_t groups,
                              bool usesBody, bool rebuild, bool detach, GameWorld* world); // 0x825ED570
// Block joins: pairing matched points, unjoining one block or all, and the groups joined blocks make.
void vehicleBlock_MatchJoinedPoints(VehicleBlock* block); // 0x82615E80
void vehicleBlock_DisconnectFrom(VehicleBlock* block, VehicleBlock* other, bool effect); // 0x82616028
void vehicleBlock_DisconnectAll(VehicleBlock* block, bool effect, bool quiet); // 0x82616198
void VehicleBlock_AssignGroupRecursive(VehicleBlock* block, int32_t group, Array** list); // 0x825DB5E8
int32_t Vehicle_BuildBlockGroups(Entity* vehicle); // 0x825D9808, the group count
void Vehicle_StepPointJoinCounts(Entity* vehicle, bool add); // 0x825E82F8, one join more or less on every point
void Vehicle_BroadcastMessageToBlocks(Entity* vehicle, void* message, uint32_t mask); // 0x821E2598
void Vehicle_ShiftMissingBlocks(Entity* vehicle, const uint32_t* offset); // 0x825EB068, moves its missingBlocks
void Vehicle_RemoveBlock(Entity* vehicle, VehicleBlock* block, GameWorld* world); // 0x825EDDA0
void Vehicle_ComputeBlocksCentreOfMass(const Array* blocks, const Vec4& centroid, const Vec4& position,
                                  const Vec4& rotation, Vec4* outWorld, Vec4* outLocal); // 0x8254D9E8
bool Entity_RunCalloutsAt(Entity* entity, int32_t id, const Vec4* position); // 0x823A5580, a particle effect there
void Vehicle_SpawnBreakOffSmokeTrail(Entity* vehicle, GameWorld* world, float duration); // 0x825E8F80

// Splits the one block off the vehicle as Vehicle_SplitOffBlocks does.
Entity* Vehicle_SplitOffBlock(Entity* vehicle, VehicleBlock* block, uint32_t* origin,
                                      uint32_t* offset, int32_t groups, bool usesBody, bool rebuild,
                                      GameWorld* world); // 0x825ED4E0

// A vehicle's spotlights, from its blocks' model lights; Vehicle_RebuildSpotlight puts them in a world as one light.
Entity* Vehicle_AddBlockSpotlights(Entity* vehicle, VehicleBlock* block); // 0x825EE4A8
void Vehicle_RemoveBlockSpotlights(Entity* vehicle, VehicleBlock* block);    // 0x825EE7C8
void Vehicle_RebuildSpotlight(Entity* vehicle, GameWorld* world);            // 0x825EE8B8
