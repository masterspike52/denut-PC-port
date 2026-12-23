#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"

struct Entity;
struct VehicleBlock;
struct GameWorld;

// A block's animation by state; each records its event while the current level script records the block.
void Common_util_821C95F8(VehicleBlock* block, int32_t value); // 0x821C95F8, sets animMode, event 37
void Common_util_82600600(VehicleBlock* block, const AssetId* anim, const AssetId* asset, int32_t isRunning,
                          float time, float speed, int32_t noFade); // 0x82600600, isRunning goes to Animation_Create
bool vehicleBlockWeapon_util_826004A0(VehicleBlock* block, int32_t state, float time, float speed,
                                      int32_t stopped, int32_t setTime, int32_t held); // 0x826004A0
void vehicleBlockWeapon_util_helper(VehicleBlock* block, int32_t state, float time, float speed,
                                    int32_t stopped, int32_t setTime); // 0x82529C48, event 36
void WorldHook2_util_8260FBC8(VehicleBlock* block);                          // 0x8260FBC8
void Common_util_8260FDC8(VehicleBlock* block, uint8_t index, uint8_t value); // 0x8260FDC8, event 34

// A vehicle block's class virtuals; vf5 is vehicleBlock_Slot5 or a subclass's, which adds it to the vehicle.
class VehicleBlockClass
{
public:
    virtual void vf0() = 0;
    virtual void vf1() = 0;
    virtual void vf2() = 0;
    virtual void vf3() = 0;
    virtual void vf4() = 0;
    virtual int32_t vf5(Entity* vehicle, uint32_t position, int32_t rotation, uint32_t* shift, uint32_t flags) = 0;
    virtual void vf6(Entity* vehicle, GameWorld* world) = 0; // 825EDDA0: the block leaves the vehicle
    virtual void vf7(Entity* vehicle, float dt) = 0; // its step
    virtual void vf8(Entity* vehicle, float dt) = 0; // another; the class table (vehicle_block_class.h) may lack it
    virtual void vf9(Entity* vehicle, GameWorld* world) = 0;  // Vehicle_util_825F6FC0, every entry
    virtual void vf10(Entity* vehicle, GameWorld* world) = 0; // Vehicle_util_825F7290, entries with flag 2
    virtual void vf11(Entity* vehicle) = 0; // Vehicle_BuildCollisionShape: the block adds its shapes
    virtual void vf12(Entity* vehicle) = 0; // Vehicle_util_825F6D48 lets the block's physics go with it
    virtual void vf13(Entity* vehicle) = 0; // FnTable821007C8_util_825ECD28, on a merged block with riders aboard
    virtual void vf14(Entity* vehicle) = 0; // Vehicle_util_825ED570, before it stops the block's fired entries
    // Vehicle_util_helper_825326C0: entries with flag 0x1000 add to the lists (vf15), those with 0x2000 read them.
    virtual void vf15(struct VehiclePhysicsLists* lists) = 0;
    virtual void vf16(struct VehiclePhysicsLists* lists) = 0;
    virtual void vf17(Entity* vehicle) = 0; // fills it up again: an energy shield's charge, a squirter's tank
    virtual void vf18(Entity* vehicle, int32_t index) = 0; // Common_util_8260FC20 fires the block with it
    virtual void vf19(Entity* vehicle, int32_t index) = 0; // Vehicle_util_8260FD50 stops it with it
    // Vehicle_util_825D8D80 pairs blocks of one kind: vf21 fills the pair, which vf20 then takes.
    virtual void vf20(Entity* vehicle, int32_t* pair) = 0;
    virtual void vf21(Entity* vehicle, int32_t* pair) = 0;
    virtual int32_t vf22() = 0; // set with vf21, whether its net object sends the pair
    virtual void vf23(Entity* vehicle) = 0;
    virtual int32_t vf24(Entity* vehicle) = 0; // whether it can fire: 0 to 3
};

// Fires the block's entry once until it's cleared, refreshing its bones' script handles first.
void Common_util_8260FC20(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8260FC20
// Stops the block's fired entry and clears it.
void Vehicle_util_8260FD50(VehicleBlock* block, Entity* vehicle, int32_t index); // 0x8260FD50
struct Entity_C40;
int32_t Common_util_82617388(const Entity_C40* seat); // 0x82617388, the way the player sits: 1, 2, 4, 8 or 16

// Adds the block to the vehicle at the packed position, turned by the kBlockTurns entry; 0 when it can't go there.
int32_t FnTable821007C8_util_825ED3E0(Entity* vehicle, VehicleBlock* block, uint32_t position,
                                      int32_t rotation, uint32_t* shift); // 0x825ED3E0
// Merges other's blocks into the vehicle at the offset, turned by the kBlockTurns entry; 0 past 250 blocks.
int32_t FnTable821007C8_util_825ECD28(Entity* vehicle, Entity* other, const uint32_t* offset, int32_t rotation,
                                      uint32_t* origin, int32_t extra, int32_t wheels); // 0x825ECD28
struct VehicleBlockGrid;
uint32_t FnTable821007C8_util_helper_825EBA90(VehicleBlockGrid* grid, VehicleBlockGrid* other,
                                              const uint32_t* offset, const Vec4* rotation); // 0x825EBA90
void Vehicle_util_825E7F30(Entity* vehicle, bool on); // 0x825E7F30, marks the vehicle being edited or not
void Vehicle_util_helper_825F6F48(Entity* vehicle, bool a, bool b, bool c, bool d); // 0x825F6F48, vehicleState bits
int32_t FnTable82004F20_util_82367C40(const Vec4& z, const Vec4& y); // 0x82367C40, the closest turn, or -1
void vehicleBlock_util_82244B68(VehicleBlock* block); // 0x82244B68, records its damageStage, event 28
void vehicleBlock_util_82615DC8(VehicleBlock* block, VehicleBlock* other); // 0x82615DC8
struct VehicleBlockPoint;
void vehicleBlockSelfDestruct_util(VehicleBlock* block, VehicleBlockPoint* point,
                                   VehicleBlock* other); // 0x82615CC8, joins the point to other
int32_t vehicleBlockWheel_util_8262A7E0(VehicleBlock* block, Entity* vehicle, int32_t rotation); // 0x8262A7E0
void Vehicle_util_821ECCE8(Entity* vehicle); // 0x821ECCE8, refreshes its box in its world's grid
void Vehicle_util_825D8D80(Entity* vehicle, VehicleBlock* block); // 0x825D8D80
void vehicleBlock_util_8260E228(Entity* vehicle, VehicleBlock* block); // 0x8260E228, sets its localTransform
void vehicleBlock_util_82615A80(VehicleBlock* block); // 0x82615A80, places its points by localTransform
struct Array;
// Splits the blocks off the vehicle, into a new vehicle unless detach; gives the packed origin and offset.
Entity* Vehicle_util_825ED570(Entity* vehicle, Array* blocks, uint32_t* origin, uint32_t* offset, int32_t groups,
                              bool usesBody, bool rebuild, bool detach, GameWorld* world); // 0x825ED570
// Block joins: pairing matched points, unjoining one block or all, and the groups joined blocks make.
void vehicleBlock_util_82615E80(VehicleBlock* block); // 0x82615E80
void vehicleBlock_DisconnectFrom(VehicleBlock* block, VehicleBlock* other, bool effect); // 0x82616028
void vehicleBlock_DisconnectAll(VehicleBlock* block, bool effect, bool quiet); // 0x82616198
void VehicleBlock_AssignGroupRecursive(VehicleBlock* block, int32_t group, Array** list); // 0x825DB5E8
int32_t Vehicle_BuildBlockGroups(Entity* vehicle); // 0x825D9808, the group count
void Vehicle_util_825E82F8(Entity* vehicle, bool add); // 0x825E82F8, one join more or less on every point
void Vehicle_BroadcastMessageToBlocks(Entity* vehicle, void* message, uint32_t mask); // 0x821E2598
void FnTable821007C8_util_825EB068(Entity* vehicle, const uint32_t* offset); // 0x825EB068, moves its missingBlocks
void Vehicle_util_825EDDA0(Entity* vehicle, VehicleBlock* block, GameWorld* world); // 0x825EDDA0
void Vehicle_util_helper_8254D9E8(const Array* blocks, const Vec4& centroid, const Vec4& position,
                                  const Vec4& rotation, Vec4* outWorld, Vec4* outLocal); // 0x8254D9E8
bool Common_util_823A5580(Entity* entity, int32_t id, const Vec4* position); // 0x823A5580, a particle effect there
void Vehicle_SpawnBreakOffSmokeTrail(Entity* vehicle, GameWorld* world, float duration); // 0x825E8F80

// Splits the one block off the vehicle as Vehicle_util_825ED570 does.
Entity* FnTable821007C8_util_825ED4E0(Entity* vehicle, VehicleBlock* block, uint32_t* origin,
                                      uint32_t* offset, int32_t groups, bool usesBody, bool rebuild,
                                      GameWorld* world); // 0x825ED4E0

// A vehicle's spotlights, from its blocks' model lights; Vehicle_util_825EE8B8 puts them in a world as one light.
Entity* vehicleBlock_util_825EE4A8(Entity* vehicle, VehicleBlock* block); // 0x825EE4A8
void vehicleBlockSpotlight_util(Entity* vehicle, VehicleBlock* block);    // 0x825EE7C8
void Vehicle_util_825EE8B8(Entity* vehicle, GameWorld* world);            // 0x825EE8B8
