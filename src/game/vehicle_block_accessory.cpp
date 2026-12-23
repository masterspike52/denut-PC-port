#include "game/vehicle_block_accessory.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/block_pool.h"
#include "core/frame_timer.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/entity_math.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kNoModelValue = -1;
constexpr float kTwangSpeed = 150.0f; // how much its vehicle's velocity changes a second to twang it
constexpr VehicleBlockAccessorySwing kSwing{5.0f, 0.0f, 1.0f, 750.0f, 0.92500001f, {}, {}};
const Vec4 kOnes{1.0f, 1.0f, 1.0f, 1.0f};

VehicleBlockAccessory* Accessory(VehicleBlock* block)
{
    return static_cast<VehicleBlockAccessory*>(block);
}

VehicleBlockAerial* Aerial(VehicleBlock* block)
{
    return static_cast<VehicleBlockAerial*>(block);
}

// 0x829FB710. The matrix of three angles, about x, then y, then z, scaled and moved.
void DataRef_helper_829FB710(Matrix44* out, const float* angles)
{
    const float sx = std::sin(angles[0]), cx = std::cos(angles[0]);
    const float sy = std::sin(angles[1]), cy = std::cos(angles[1]);
    const float sz = std::sin(angles[2]), cz = std::cos(angles[2]);
    *out = Matrix44{{{cz * cy, sz * cy, -sy, 0.0f},
                     {cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx, 0.0f},
                     {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx, 0.0f},
                     {0.0f, 0.0f, 0.0f, 1.0f}}};
}

// The accessory's hook, the static object 0x82D9F4F8 (vtable 0x82161020), its context a bone's angles.
class AngleBoneHook final : public AnimBoneHook
{
public:
    // 0x825FDE40
    void vf0(const ModelAsset_10_54*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        Matrix44 turn, move, frame;
        DataRef_helper_829FB710(&turn, static_cast<const float*>(context));
        Matrix_Translation(&move, local->r[3].x, local->r[3].y, local->r[3].z);
        Matrix_MultiplyReversed(parent, &move, &frame);
        Matrix_MultiplyReversed(&frame, &turn, out);
    }
};
const AngleBoneHook kAngleBoneHook{}; // 0x82D9F4F8

void PlaceBone(VehicleBlock* block, int32_t bone, const float* angles)
{
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    if (!Block_IsReplaying())
        vehicleBlockAccessory_util(block, static_cast<uint32_t>(bone), kOnes, rotation);
}

// How hard the vehicle's velocity changed since last, which is then this step's.
float TakeJolt(const Entity* vehicle, Vec4* last, float dt)
{
    const float change = Length3(Sub(vehicle->velocity, *last)) / dt;
    *last = vehicle->velocity;
    return change;
}

void Twang(VehicleBlock* block, Entity* vehicle, Entity_1390_Handle* sound, const char* slider, float speed)
{
    constexpr float kHardest = 500.0f;
    constexpr float kMost = 100.0f;
    Block_StopSound(block->vehicle, block, sound);
    if (!sound)
        return;
    Common_util_825F9708(vehicle, block, sound, true, &vehicle->position);
    Block_SetSlider(vehicle, block, sound, slider, Math_Remap(speed, kTwangSpeed, kHardest, 0.0f, kMost));
}
} // namespace

// 0x825FBAF8. The Xbox gives its own 1440 bytes.
void vehicleBlockAccessory_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockAccessory);
    sizes->paramsSize = sizeof(VehicleBlockAccessoryParams);
}

// 0x825FBB10
const ObjectClass* VehicleBlockAccessory_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockAccessory_InitClass>();
}

// 0x825FBB58
void vehicleBlockAccessory_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockAccessory_GetSize;
    table->init = vehicleBlockAccessory_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlock_HandleMessage;
    table->attachToVehicle = vehicleBlockAccessory_Slot5;
    table->detachFromVehicle = vehicleBlockAccessory_Slot6;
    table->update = vehicleBlockAccessory_Slot7;
    table->onMerged = vehicleBlockAccessory_Slot13;
    table->onSplit = vehicleBlockAccessory_Slot14;
}

// 0x825FBC00
int32_t vehicleBlockAccessory_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kRoleSpin = 77;
    constexpr int32_t kRoleSpin2 = 78;
    constexpr int32_t kRoleSwing = 79;
    constexpr int32_t kRoleSwing2 = 80;
    constexpr float kAnimationSpeed = 5.4000001f;
    auto* const self = static_cast<VehicleBlockAccessory*>(object);
    const auto* const params = static_cast<const VehicleBlockAccessoryParams*>(created);
    self->spins = params->spins;
    self->swings = params->swings;
    self->bothSwing = params->bothSwing;
    self->animatesBySpeed = params->animatesBySpeed;
    self->soundHandle = nullptr;
    self->sound = params->sound;
    self->lastVehicleVelocity = kNowhere;
    self->drivenModelValue = params->drivenModelValue;
    self->secondDrivenModelValue = params->secondDrivenModelValue;
    for (const int32_t value : {self->drivenModelValue, self->secondDrivenModelValue})
    {
        if (value != kNoModelValue)
            Common_util_8260FDC8(self, static_cast<uint8_t>(value), 0);
    }
    const uint8_t* const roles = Block_BoneRoles(self);
    const auto role = [&](int32_t index) -> int32_t { return roles ? roles[index] : kNoBone; };
    self->bones[0] = kNoBone;
    self->bones[1] = kNoBone;
    if (self->spins)
    {
        self->bones[0] = role(kRoleSpin);
        self->bones[1] = role(kRoleSpin2);
    }
    else if (self->swings || self->bothSwing || self->animatesBySpeed)
    {
        self->bones[0] = role(kRoleSwing);
        if (!self->swings && self->bothSwing)
            self->bones[1] = role(kRoleSwing2);
    }
    for (int32_t i = 0; i < 2; ++i)
    {
        std::fill(std::begin(self->boneAngles[i]), std::end(self->boneAngles[i]), 0.0f);
        self->springs[i] = kSwing;
    }
    self->spinSpeed = 0.0f;
    if (self->stateAnimations[2].animation)
    {
        if (!Block_StateLocked(self))
            Block_StartState(self, 2);
        Common_util_821C95F8(self, 3);
    }
    self->animationSpeed = kAnimationSpeed;
    return 1;
}

// 0x825FBF30
int32_t vehicleBlockAccessory_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags)
{
    auto* const self = Accessory(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | 1))
        return 0;
    self->lastVehicleVelocity = vehicle->velocity;
    self->soundHandle = Block_MakeSound(vehicle, self->sound, MultiRef_callback_825F9878);
    if (self->stateAnimations[2].animation && Block_KeepAnimPlayer(self))
    {
        const bool replaying = Block_IsReplaying();
        for (int32_t i = 0; i < 2; ++i)
        {
            if (replaying)
                Block_HookBone(self, static_cast<uint32_t>(self->bones[i]), kAnimBoneHook, block);
            else
                Block_HookBone(self, static_cast<uint32_t>(self->bones[i]), kAngleBoneHook, self->boneAngles[i]);
        }
    }
    ++vehicle->accessoryCount;
    return 1;
}

// 0x825FC068
void vehicleBlockAccessory_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Accessory(block);
    Block_StopSound(self->vehicle, self, self->soundHandle);
    Block_DropSound(vehicle, self, self->soundHandle);
    --vehicle->accessoryCount;
    if (self->stateAnimations[2].animation && Block_KeepAnimPlayer(self))
    {
        Block_UnhookBone(self, static_cast<uint32_t>(self->bones[0]));
        Block_UnhookBone(self, static_cast<uint32_t>(self->bones[1]));
    }
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x821BFC20
void vehicleBlockAccessory_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Accessory(block);
    if (self->spins)
        vehicleBlockAccessory_Slot7_helper(self, vehicle, dt);
    else if (self->swings)
        vehicleBlockAccessory_Slot7_helper_825FC9E0(self, vehicle, dt);
    else if (self->bothSwing)
        vehicleBlockAccessory_Slot7_helper_825FCF50(self, vehicle, dt);
    else if (self->animatesBySpeed)
        vehicleBlockAccessory_Slot7_helper_825FD4A8(self, vehicle, dt);
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x825FC150
void vehicleBlockAccessory_Slot13(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Accessory(block);
    for (const int32_t value : {self->drivenModelValue, self->secondDrivenModelValue})
    {
        if (value != kNoModelValue)
            Common_util_8260FDC8(self, static_cast<uint8_t>(value), 1);
    }
    if (self->spins)
        vehicleBlockAccessory_PlayTwangSound(self, vehicle, 0.0f);
    vehicleBlock_Slot13(self, vehicle);
}

// 0x825FC1E8
void vehicleBlockAccessory_Slot14(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Accessory(block);
    for (const int32_t value : {self->drivenModelValue, self->secondDrivenModelValue})
    {
        if (value != kNoModelValue)
            Common_util_8260FDC8(self, static_cast<uint8_t>(value), 0);
    }
    if (self->spins)
        Block_StopSound(self->vehicle, self, self->soundHandle);
    vehicleBlock_Slot14(self, vehicle);
}

// 0x825FC290
void vehicleBlockAccessory_PlayTwangSound(VehicleBlockAccessory* block, Entity* vehicle, float speed)
{
    Twang(block, vehicle, block->soundHandle, "accessory_twang_amount", speed);
}

// 0x825FC368
void vehicleBlockAccessory_Slot7_helper(VehicleBlockAccessory* block, Entity* vehicle, float dt)
{
    if (block->bones[0] == kNoBone)
        return;
    const bool single = block->bones[1] == kNoBone;
    const float faster = single ? 0.78539819f : 6.2831855f;
    const float slower = single ? 0.39269909f : 3.1415927f;
    const float most = single ? 1.5707964f : 12.566371f;
    block->spinSpeed = Common_util_8254B988(vehicle) ? std::fmin(block->spinSpeed + faster * dt, most)
                                                  : std::fmax(block->spinSpeed - slower * dt, 0.0f);
    if (block->spinSpeed <= 0.0f)
        return;
    for (int32_t i = 0; i < 2; ++i)
    {
        if (block->bones[i] == kNoBone)
            continue;
        const float way = i ? -1.0f : 1.0f;
        block->boneAngles[i][1] = WrapAngle(block->boneAngles[i][1] + way * block->spinSpeed * dt);
        PlaceBone(block, block->bones[i], block->boneAngles[i]);
    }
}

// 0x825FC9E0
void vehicleBlockAccessory_Slot7_helper_825FC9E0(VehicleBlockAccessory* block, Entity* vehicle, float dt)
{
    if (block->bones[0] != kNoBone)
    {
        vehicleBlockAccessory_shared(block, &block->springs[0], vehicle, block->boneAngles[0], dt);
        PlaceBone(block, block->bones[0], block->boneAngles[0]);
    }
    if (dt <= 0.0f)
        return;
    const float jolt = TakeJolt(vehicle, &block->lastVehicleVelocity, dt);
    if (jolt > kTwangSpeed)
        vehicleBlockAccessory_PlayTwangSound(block, vehicle, jolt);
}

// 0x825FCF50
void vehicleBlockAccessory_Slot7_helper_825FCF50(VehicleBlockAccessory* block, Entity* vehicle, float dt)
{
    for (int32_t i = 0; i < 2; ++i)
    {
        if (block->bones[i] == kNoBone)
            continue;
        vehicleBlockAccessory_shared(block, &block->springs[i], vehicle, block->boneAngles[i], dt);
        PlaceBone(block, block->bones[i], block->boneAngles[i]);
    }
}

// 0x825FD4A8
void vehicleBlockAccessory_Slot7_helper_825FD4A8(VehicleBlockAccessory* block, Entity* vehicle, float dt)
{
    constexpr float kFastest = 44.702778f;
    constexpr float kSlowAnimation = 5.4000001f;
    constexpr float kFastAnimation = 0.89999998f;
    constexpr float kFollow = 0.1f;
    if (block->bones[0] == kNoBone)
        return;
    const float wanted = Math_Remap(Length3(vehicle->velocity), 0.0f, kFastest, kSlowAnimation, kFastAnimation);
    block->animationSpeed += (wanted - block->animationSpeed) * Frame_ShareOver(kFollow, dt);
    if (block->animation)
        AnimClipNode_SetSignedSpeed(reinterpret_cast<AnimClipNode*>(block->animation), block->animationSpeed);
    vehicleBlockAccessory_shared(block, &block->springs[0], vehicle, block->boneAngles[0], dt);
    PlaceBone(block, block->bones[0], block->boneAngles[0]);
}

// 0x825FDA28
void vehicleBlockAccessory_shared(const VehicleBlock* block, VehicleBlockAccessorySwing* swing,
                                  const Entity* vehicle, float* angles, float dt)
{
    constexpr int32_t kSteps = 3;
    const Vec4& anchor = block->transform.r[3];
    const float step = dt * 0.33333331f;
    const Vec4 away = Sub(anchor, swing->position);
    const float stretch = Length3(away);
    const Vec4 way = stretch > 0.0f ? Scale(away, 1.0f / stretch) : kNowhere;
    const Vec4 pull = Scale(way, (stretch - swing->restLength) * swing->stiffness / swing->mass * step);
    for (int32_t i = 0; i < kSteps; ++i)
    {
        const Vec4 velocity = Add(swing->velocity, pull);
        swing->position = MulAdd(velocity, step, swing->position);
        swing->velocity = Scale(velocity, swing->keptVelocity);
        const Vec4 off = Sub(swing->position, anchor);
        const float distance = Length3(off);
        if (distance > swing->maxLength)
            swing->position = MulAdd(off, swing->maxLength / distance, anchor);
    }
    const Vec4 onVehicle = InverseRotate(vehicle->rotation, Direction(Sub(swing->position, vehicle->position)));
    const Vec4 local = InverseRotate(kBlockTurns[block->turn], Direction(Sub(onVehicle, block->localTransform.r[3])));
    angles[1] = 0.0f;
    angles[0] = Math_Asin(std::clamp(local.z / swing->maxLength, -1.0f, 1.0f));
    angles[2] = Math_Asin(std::clamp(-local.x / swing->maxLength, -1.0f, 1.0f));
}

// 0x825FDF08. The Xbox gives its own 1312 bytes.
void VehicleBlockAerial_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockAerial);
    sizes->paramsSize = sizeof(VehicleBlockAerialParams);
}

// 0x825FDF20
const ObjectClass* VehicleBlockAerial_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockAerial_GetSize;
        table->init = VehicleBlockAerial_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = VehicleBlockAerial_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockAerial_DetachFromVehicle;
        table->update = VehicleBlockAerial_Update;
        table->onSplit = vehicleBlock_Slot14_wrapper;
    }>();
}

// 0x825FDFC8
int32_t VehicleBlockAerial_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kRoleSwing = 79;
    constexpr float kWaited = 7.0f;
    auto* const self = static_cast<VehicleBlockAerial*>(object);
    const auto* const params = static_cast<const VehicleBlockAerialParams*>(created);
    const uint8_t* const roles = Block_BoneRoles(self);
    self->bone = roles ? roles[kRoleSwing] : kNoBone;
    std::fill(std::begin(self->boneAngles), std::end(self->boneAngles), 0.0f);
    self->soundHandle = nullptr;
    self->timeSinceMessage = kWaited;
    self->weightPosition = kNowhere;
    self->weightVelocity = kNowhere;
    self->sound = params->sound;
    self->lastVehicleVelocity = kNowhere;
    return 1;
}

// 0x825FE078
int32_t VehicleBlockAerial_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags)
{
    auto* const self = Aerial(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | 1))
        return 0;
    self->lastVehicleVelocity = vehicle->velocity;
    self->soundHandle = Block_MakeSound(vehicle, self->sound, MultiRef_callback_825F9878);
    ++vehicle->aerialCount;
    return 1;
}

// 0x825FE108
void VehicleBlockAerial_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Aerial(block);
    Block_StopSound(self->vehicle, self, self->soundHandle);
    Block_DropSound(vehicle, self, self->soundHandle);
    --vehicle->aerialCount;
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x825FE188
void VehicleBlockAerial_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kDriverPart = 2;
    constexpr int32_t kAerialEvent = 265;
    constexpr float kEvery = 14.0f;
    auto* const self = Aerial(block);
    if (Common_util_8223EBF0(vehicle, 1))
    {
        const Entity_1220* const part =
            std::find_if(vehicle->parts, vehicle->partsEnd,
                         [](const Entity_1220& entry) { return entry.kind == kDriverPart; });
        const Entity* const driver = part < vehicle->partsEnd && part->block ? part->block->firstRider : nullptr;
        if (driver && Common_util_82206CB0(driver) && !(vehicle->vehicleFlags & 1))
        {
            self->timeSinceMessage += dt;
            if (self->timeSinceMessage > kEvery)
            {
                RingQueueHolder* const dialogs = vehicle->world->level->dialogQueue;
                ScriptEventNode* const node = VehicleBlockAerial_GetClass_callback_helper(
                    &vehicle->world->scriptEvents, kAerialEvent, &self->transform.r[3]);
                if (node && node->event.assetOrId && !RingQueue_Count(dialogs) &&
                    Common_util_823F0890(dialogs, &node->event.assetOrId,
                                         reinterpret_cast<SceneListObject*>(static_cast<Object*>(self)),
                                         g_session.players[0], "", 1, nullptr, 0, nullptr, 0, 0, 0, 0))
                {
                    ScriptEvents_Remove(node);
                    self->timeSinceMessage = 0.0f;
                }
            }
        }
    }
    if (self->bone != kNoBone)
        vehicleBlockAccessory_util(self, static_cast<uint32_t>(self->bone), kOnes,
                                   Quat_Normalize(Quat_FromEuler(self->boneAngles)));
    if (dt > 0.0f)
    {
        const float jolt = TakeJolt(vehicle, &self->lastVehicleVelocity, dt);
        if (jolt > kTwangSpeed)
            VehicleBlockAerial_PlayTwangSound(self, vehicle, jolt);
    }
    // The binary has the accessory's swing inlined here with its values as constants.
    VehicleBlockAccessorySwing swing = kSwing;
    swing.position = self->weightPosition;
    swing.velocity = self->weightVelocity;
    vehicleBlockAccessory_shared(self, &swing, vehicle, self->boneAngles, dt);
    self->weightPosition = swing.position;
    self->weightVelocity = swing.velocity;
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x825FEC68
void vehicleBlock_Slot14_wrapper(VehicleBlock* block, Entity* vehicle)
{
    Aerial(block)->timeSinceMessage = 0.0f;
    vehicleBlock_Slot14(block, vehicle);
}

// 0x825FEC78
void VehicleBlockAerial_PlayTwangSound(VehicleBlockAerial* block, Entity* vehicle, float speed)
{
    Twang(block, vehicle, block->soundHandle, "aerial_twang_amount", speed);
}

// 0x82394110
ScriptEventNode* VehicleBlockAerial_GetClass_callback_helper(const ScriptEventList* list, int32_t type,
                                                             const Vec4* position)
{
    for (ScriptEventNode* node = ScriptEvents_Find(list, type); node; node = ScriptEvents_FindNext(node))
    {
        if (!position || node->hearingRange == 0.0f || Length3(Sub(node->position, *position)) < node->hearingRange)
            return node;
    }
    return nullptr;
}
