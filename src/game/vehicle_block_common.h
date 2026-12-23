#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"

class AnimBoneHook;
struct Object;

// What several block classes share: their model's points and bones, and offering a free place.

// The bones of the slot the block's vehicle's world draws.
inline EntityBones* Block_Bones(const VehicleBlock* block)
{
    return static_cast<EntityBones*>(block->model->boneSlots[block->vehicle->world->frameIndex]);
}

inline bool Block_IsReplaying()
{
    const LevelScript* const script = Level_CurrentScript();
    return script && script->isReplay;
}

// Chunk 6 of the block's model, its bones by role as bytes, or null.
const uint8_t* Block_BoneRoles(const VehicleBlock* block);
// The block's model point of the kind, or null.
const EntityAudioPoint10* Block_FindPoint(const VehicleBlock* block, uint16_t kind);
// The next of that point's kind, or null.
const EntityAudioPoint10* Block_FindNextPoint(const VehicleBlock* block, const EntityAudioPoint10* point);
// Where a point is on the block, before its bone moves it.
inline Vec4 Block_PointPosition(const EntityAudioPoint10* point)
{
    return Vec4{point->x, point->y, point->z, 0.0f};
}

void vehicleBlockBlower_shared_82253AB0(const EntityAudioPoint10* point, Vec4* out); // 0x82253AB0, its further turn
void vehicleBlockBlower_util_82253BB8(const EntityAudioPoint10* point, const Matrix44* matrix, const EntityBones* bones,
                                      Vec4* rotation); // 0x82253BB8, with the point's own frame
void vehicleBlockBlower_util_822540A8(const EntityAudioPoint10* point, const Matrix44* matrix, const EntityBones* bones,
                                      Vec4* direction, const Vec4* axis); // 0x822540A8, of the axis, or z for null
// The point of the kind on the vehicle: where it is, its rotation and the axis's direction, each of which may be null.
// Without the point it gives 0 and the block's own turn.
int32_t vehicleBlockBlower_util(const VehicleBlock* block, uint16_t kind, Vec4* position, Vec4* rotation,
                                Vec4* direction, const Vec4* axis); // 0x822543C8
int32_t Common_util_8225BCE8(const Entity* vehicle, const VehicleBlock* block, uint16_t kind, Vec4* position,
                             Vec4* rotation, Vec4* direction,
                             const Vec4* axis); // 0x8225BCE8, the same in the world, 0 leaving all three alone

void Group82211B58(ModelInstance* model, EntityBones* bones, uint32_t bone, const Vec4& axis,
                   float angle); // 0x82211B58, places the bone turned about its own position
void Common_util_82211AD0(VehicleBlock* block, uint32_t bone, const Vec4& axis,
                          float angle); // 0x82211AD0, that for a block's, recorded
void vehicleBlockAccessory_util(VehicleBlock* block, uint32_t bone, const Vec4& scale,
                                const Vec4& rotation); // 0x825FFE38, likewise scaled and turned
void Group8222BFA8(ModelInstance* model, EntityBones* bones, uint32_t bone, const Vec4& offset); // 0x8222BFA8
void Common_util_8222C388(VehicleBlock* block, uint32_t bone, const Vec4& offset); // 0x8222C388, or moved
// Has the current level script record the block's bone; scaled asks for its scale in place of its position.
void vehicleBlockWeapon_util(VehicleBlock* block, uint32_t bone, uint8_t scaled); // 0x8221BEA8

// The bone hook at 0x82D9F0D0 (vtable 0x8214A970), its context the block: gives the pose a replay recorded.
extern const AnimBoneHook& kAnimBoneHook;
// Hooks or unhooks a bone of the block's by its index as a byte; 255 is none.
void Block_HookBone(VehicleBlock* block, uint32_t bone, const AnimBoneHook& hook, void* context);
void Block_UnhookBone(VehicleBlock* block, uint32_t bone);
// The steps before any of that: gives the block an anim player when it has none, and keeps it.
bool Block_KeepAnimPlayer(VehicleBlock* block);

// Rumbles the pad of the vehicle's driver with the asset, adding its length to the vehicle's rumbleTime.
bool Common_util_825E93B8(Entity* vehicle, const AssetId* asset); // 0x825E93B8
// The axis it is: 0 for y, 1 z, 2 -y, 3 -z, 4 x and 5 -x, or -1.
int32_t vehicleBlockWeapon_util_82367EF0(const Vec4& axis); // 0x82367EF0

// Whether a body other than its vehicle's is in the way of the block's shapes unfolding, while usesFoldedPhantom is
// set.
bool vehicleBlockWing_util_8260F288(const VehicleBlock* block); // 0x8260F288
// Has the block's shapes in the vehicle's list collide as its model's values now have them; several classes' slot 8.
void Common_util_8260F5C8(VehicleBlock* block, Entity* vehicle, float dt); // 0x8260F5C8
void Vehicle_util_8260E3C0(const Entity* vehicle, VehicleBlock* block); // 0x8260E3C0, places it in the world

// Has the vehicle's part that moves it most say how hard the block pushes, for the way it's asked to by b and the
// strength; the outs are its force at the block, its force, its torque and what else that part gives.
float vehicleBlockBalloon_util(Entity* vehicle, int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d,
                               int32_t e, int32_t f, float strength, int32_t enabled, Vec4* out, Vec4* out2,
                               Vec4* out3, Vec4* out4); // 0x82246D18

int32_t Avatar_SendMessageIfAabbOverlaps(void* entry, void* context); // 0x82395240
void Common_util_helper_8220CEB0(GameWorld* world, void* message, const Vec4* min,
                                 const Vec4* max); // 0x8220CEB0, to every entity in the box
// Offers a block's place to who, or to all near the vehicle.
void Common_util_helper_821DAC60(VehicleBlock* block, const EntityAudioPoint10* point, int32_t kind,
                                 int32_t index, int32_t several, Entity* vehicle, Object* who, int32_t isDriverSeat,
                                 int32_t preferredKinds, int32_t ignoresSight, int32_t anyTurn); // 0x821DAC60
// Offers each of the block's free places; 0 when it has none at all.
int32_t Common_util_8224C930(VehicleBlock* block, Entity* vehicle, Object* who, int32_t preferredKinds, int32_t ignoresSight,
                             int32_t anyTurn); // 0x8224C930
