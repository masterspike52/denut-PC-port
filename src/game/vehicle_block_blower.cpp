#include "game/vehicle_block_blower.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "game/anim_player.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kOnState = 2;
constexpr int32_t kOffState = 3;
constexpr int32_t kLockUntilDone = 3; // Common_util_821C95F8's
constexpr const char* kBubbles = "bubbles";

// A blower's isBlowing and what turns it to one.
enum Mode : int32_t
{
    kSucks,
    kBlows,
    kOff,
};

VehicleBlockBlower* Blower(VehicleBlock* block)
{
    return static_cast<VehicleBlockBlower*>(block);
}

int16_t BoneOfRole(const VehicleBlock* block, uint32_t role)
{
    const uint8_t* const roles = Block_BoneRoles(block);
    return roles ? roles[role] : kNoBone;
}

bool HitByEmp(const Entity* vehicle)
{
    return (vehicle->vehicleFlags & kHitByEmp) != 0;
}

// The push it has in full in its present mode, and the kind of push that is.
float FullPush(const VehicleBlockBlower* self)
{
    return self->isBlowing ? self->blowPush : -self->suckPush;
}

int32_t PushKind(const VehicleBlockBlower* self)
{
    return self->isBlowing ? self->blowPushKind : self->suckPushKind;
}

bool IsUnderWater(const GameWorld* world, const Vec4& point)
{
    float height;
    return world->water && Common_util_8221D328(world->water, &point.x, &height, nullptr, 0) && height > point.y;
}

// The hook at 0x82D9F540 (vtable 0x8216106C), its context the bone's angle.
class BlowerBoneHook final : public AnimBoneHook
{
public:
    // 0x82604000. Turns the bone about x where it is, its own rotation left out.
    void vf0(const ModelAsset_10_54*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        Matrix44 move, rotation, own;
        Matrix_Translation(&move, local->r[3].x, local->r[3].y, local->r[3].z);
        Matrix_RotationAxis(&rotation, 'x', *static_cast<const float*>(context));
        Matrix_MultiplyReversed(&move, &rotation, &own);
        Matrix_MultiplyReversed(parent, &own, out);
    }
};
const BlowerBoneHook kBlowerBoneHook{}; // 0x82D9F540
}                                       // namespace

// 0x826026D8. The Xbox gives its own 1616 bytes.
void vehicleBlockBlower_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockBlower);
    sizes->paramsSize = sizeof(VehicleBlockBlowerParams);
}

// 0x826026F0
const ObjectClass* VehicleBlockBlower_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockBlower_InitClass>();
}

// 0x82602738
void vehicleBlockBlower_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockBlower_GetSize;
    table->init = vehicleBlockBlower_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockBlower_HandleMessage;
    table->attachToVehicle = vehicleBlockBlower_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockBlower_DetachFromVehicle;
    table->update = vehicleBlockBlower_Update;
    table->secondUpdate = vehicleBlockBlower_InitClass_callback_826032E0;
    table->enterWorld = vehicleBlockBlower_InitClass_callback_82603628;
    table->leaveWorld = vehicleBlockBlower_InitClass_callback_82603760;
    table->fire = vehicleBlockBlower_InitClass_callback_826037E8;
    table->stopFire = vehicleBlockBlower_InitClass_callback_826038A0;
    table->takeNetPair = vehicleBlockBlower_InitClass_callback_826038D0;
    table->fillNetPair = vehicleBlockBlower_InitClass_callback_826038A8;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlockHorn_Slot24;
}

// 0x82602820
int32_t vehicleBlockBlower_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kRadiansPerSecond = 0.10471976f; // for one turn a minute
    constexpr uint32_t kFirstRole = 78;
    constexpr uint32_t kSecondRole = 77;
    auto* const self = static_cast<VehicleBlockBlower*>(object);
    const auto* const params = static_cast<const VehicleBlockBlowerParams*>(created);
    self->buttonEntryCount = 2;
    self->funnelStartRadius = params->funnelStartRadius;
    self->pushStartRadius = params->pushStartRadius;
    self->endRadius = params->endRadius;
    self->reach = params->reach;
    self->suckPush = params->suckPush;
    self->suckPushKind = params->suckPushKind;
    self->suckFadeTime = params->suckFadeTime;
    self->suckKindTime = params->suckKindTime;
    self->suckSoundHandle = nullptr;
    self->suckEndSoundHandle = nullptr;
    self->suckSound = params->suckSound;
    self->suckEndSound = params->suckEndSound;
    self->suckDirectShare = params->suckDirectShare;
    self->blowPush = params->blowPush;
    self->blowPushKind = params->blowPushKind;
    self->blowFadeTime = params->blowFadeTime;
    self->blowKindTime = params->blowKindTime;
    self->blowSoundHandle = nullptr;
    self->blowEndSoundHandle = nullptr;
    self->blowSound = params->blowSound;
    self->blowEndSound = params->blowEndSound;
    self->recoil = params->recoil;
    self->isOn = 0;
    self->hasPushed = 0;
    self->fadeTimeLeft = 0.0f;
    self->kindTimeLeft = 0.0f;
    Block_ChangeState(self, kOffState, kLockUntilDone);
    Common_util_8260FDC8(self, 1, 0);
    self->fanTopSpeed = params->fanRpm * kRadiansPerSecond;
    self->fanAcceleration = self->fanTopSpeed / params->fanSpinUpTime;
    self->fanDeceleration = self->fanTopSpeed / params->fanSpinDownTime;
    self->fanSpeed = 0.0f;
    self->fanBone = BoneOfRole(self, kFirstRole);
    self->fanAngle = 0.0f;
    self->secondFanBone = BoneOfRole(self, kSecondRole);
    self->secondFanAngle = 0.0f;
    return 1;
}

// 0x82602AE0
void vehicleBlockBlower_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockBlower*>(object);
    const int32_t type = *static_cast<const int32_t*>(message);
    if (type == kObjMsgSceneRigidBodyRemoved)
    {
        void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (self->pusher && self->pusher->phantom && body)
            LevelPusherPhantom_RemoveEntity(self->pusher->phantom, body);
    }
    else if (type == kVehicleMsgVehicleRemoved && self->pusher)
    {
        self->pusher->isReleased = 1;
        self->pusher = nullptr;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82602B80
int32_t vehicleBlockBlower_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40203;
    auto* const self = Blower(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    if (Block_KeepAnimPlayer(self))
    {
        Block_HookBone(self, self->fanBone, kBlowerBoneHook, &self->fanAngle);
        Block_HookBone(self, self->secondFanBone, kBlowerBoneHook, &self->secondFanAngle);
    }
    self->suckSoundHandle = Block_MakeSound(vehicle, self->suckSound, MultiRef_callback_825F9878);
    self->suckEndSoundHandle = Block_MakeSound(vehicle, self->suckEndSound, MultiRef_callback_825F9878);
    self->blowSoundHandle = Block_MakeSound(vehicle, self->blowSound, MultiRef_callback_825F9878);
    self->blowEndSoundHandle = Block_MakeSound(vehicle, self->blowEndSound, MultiRef_callback_825F9878);
    return 1;
}

// 0x82602CC0
void vehicleBlockBlower_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Blower(block);
    if (!self->animPlayer)
        self->animPlayer = AnimPlayer_Create(self->model);
    if (self->animPlayer)
    {
        Block_UnhookBone(self, self->fanBone);
        Block_UnhookBone(self, self->secondFanBone);
    }
    Block_DropSound(vehicle, self, self->suckSoundHandle);
    Block_DropSound(vehicle, self, self->suckEndSoundHandle);
    Block_DropSound(vehicle, self, self->blowSoundHandle);
    Block_DropSound(vehicle, self, self->blowEndSoundHandle);
    vehicleBlockBlower_shared_82603B28(self, world, 0);
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x82602DD8
void vehicleBlockBlower_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kFollow = 0.2f;
    constexpr float kNear = 0.05f;
    auto* const self = Blower(block);
    GameWorld* const world = vehicle->world;
    LevelPusher* const pusher = self->pusher;
    self->currentPush = 0.0f;
    Block_TakeNetPair(self, vehicle);
    const float apart = pusher->averageReach - self->freeReach;
    if (std::fabs(apart) > kNear)
        self->freeReach += std::fmin(std::fmax(apart, -(dt * kFollow)), dt * kFollow);
    if (HitByEmp(vehicle))
        vehicleBlockBlower_shared_82603BA0(self, kOff);
    if (self->isOn && self->fadeTimeLeft == 0.0f)
    {
        if (!pusher->nextIsActive)
        {
            self->kindTimeLeft = self->isBlowing ? self->blowKindTime : self->suckKindTime;
            Block_PlayAtBlock(vehicle, self, self->isBlowing ? self->blowSoundHandle : self->suckSoundHandle);
            vehicleBlockBlower_shared(self, world);
        }
        if (self->kindTimeLeft > 0.0f)
        {
            self->kindTimeLeft = std::fmax(self->kindTimeLeft - dt, 0.0f);
            pusher->nextSpreads = PushKind(self);
        }
        self->currentPush = FullPush(self);
        pusher->nextIsActive = 1;
        self->hasPushed = 1;
    }
    else
    {
        const float whole = self->isBlowing ? self->blowFadeTime : self->suckFadeTime;
        if (self->hasPushed)
        {
            self->fadeTimeLeft = (1.0f - self->kindTimeLeft / (self->isBlowing ? self->blowKindTime : self->suckKindTime)) * whole;
            Block_StopSound(vehicle, self, self->isBlowing ? self->blowSoundHandle : self->suckSoundHandle);
            Block_PlayAtBlock(vehicle, self, self->isBlowing ? self->blowEndSoundHandle : self->suckEndSoundHandle);
            if (self->funnels)
                self->funnels->fadeOutTime = self->fadeTimeLeft;
            self->hasPushed = 0;
        }
        if (self->fadeTimeLeft > 0.0f)
        {
            self->fadeTimeLeft -= dt;
            if (self->fadeTimeLeft > 0.0f)
            {
                self->currentPush = self->fadeTimeLeft / whole * FullPush(self);
                pusher->nextSpreads = PushKind(self);
            }
            else
            {
                vehicleBlockBlower_shared_82603B28(self, world, 0);
                self->fadeTimeLeft = 0.0f;
                pusher->nextIsActive = 0;
            }
        }
    }
    pusher->nextStrength = self->currentPush;
    if (self->showsBubbles && !IsUnderWater(world, self->transform.r[3]))
    {
        Common_util_823A8E90(world, self->model, kBubbles);
        self->showsBubbles = 0;
    }
    vehicleBlockBlower_UpdateFanRotation(self, dt);
    if (HitByEmp(vehicle))
        vehicleBlock_SpawnEMPSmoke(self, world);
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x826032E0. Has its pusher and funnels follow the vehicle; blowing pushes that back.
void vehicleBlockBlower_InitClass_callback_826032E0(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Blower(block);
    GameWorld* const world = vehicle->world;
    LevelPusher* const pusher = self->pusher;
    const Vec4 position = TransformPoint(self->localPosition, vehicle->transform);
    const Vec4 rotation = Quat_Multiply(vehicle->rotation, kBlockTurns[self->turn]);
    const Vec4 direction = Quat_Rotate(rotation, kAxisZ);
    pusher->placementChanged = 1;
    pusher->nextPosition = position;
    pusher->nextRotation = rotation;
    if (self->funnels)
    {
        if ((self->wasBlowing == kSucks && self->isBlowing == kBlows) || (self->wasBlowing == kBlows && self->isBlowing == kSucks))
        {
            vehicleBlockBlower_shared_82603B28(self, world, 1);
            vehicleBlockBlower_shared(self, world);
            self->fadeTimeLeft = 0.0f;
        }
        if (WindFunnelEffect* const funnels = self->funnels)
        {
            funnels->center = position;
            funnels->axis = direction;
            funnels->funnelLength = self->reach * self->freeReach;
            const float end = Math_Remap(self->freeReach, 0.0f, 1.0f, self->pushStartRadius, self->endRadius);
            funnels->widening = std::sqrt(end / funnels->nearRadius - 1.0f);
        }
    }
    self->wasBlowing = self->isBlowing;
    if (self->isOn)
    {
        if (self->isBlowing == kBlows)
        {
            void* const body = vehicle->rigidBody;
            if (body && Common_util_825DC4F0(vehicle))
            {
                const Vec4 impulse = Scale(direction, -(self->recoil * self->currentPush * dt));
                hkpEntity_Activate(body);
                HavokMotion_Vf19(HavokEntity_Motion(body), &impulse, &position);
            }
            pusher->straightPushShare = 0.0f;
        }
        else
        {
            pusher->straightPushShare = self->suckDirectShare;
        }
    }
    Common_util_8260F5C8(self, vehicle, dt);
}

// 0x82603628
void vehicleBlockBlower_InitClass_callback_82603628(VehicleBlock* block, Entity* vehicle,
                                                    GameWorld* world)
{
    constexpr uint16_t kPoint = 19;
    auto* const self = Blower(block);
    vehicleBlockBlower_util(self, kPoint, &self->localPosition, &self->localRotation, &self->localDirection, nullptr);
    // The Xbox adds its direction to where the block is, not to the point it just asked for.
    self->localPosition = Add(self->localTransform.r[3], self->localDirection);
    if (LevelPusher* const pusher = self->pusher)
    {
        pusher->entity = vehicle;
        pusher->castsHitBody = 1;
        pusher->body = vehicle->rigidBody;
        if (pusher->phantom)
            vehicleBlockBlower_util_82351370(pusher->phantom, vehicle->rigidBody);
    }
    else
    {
        self->pusher = Common_util_82536018(vehicle->world->level, 0, 0.0f, self->reach, self->pushStartRadius, self->endRadius,
                                            vehicle, vehicle->rigidBody, kNowhere, Vec4{0.0f, 0.0f, 0.0f, 1.0f}, 0, 0, 1);
        self->freeReach = 1.0f;
    }
    vehicleBlock_Slot9(self, vehicle, world);
}

// 0x82603760
void vehicleBlockBlower_InitClass_callback_82603760(VehicleBlock* block, Entity* vehicle,
                                                    GameWorld* world)
{
    if (LevelPusher* const pusher = Blower(block)->pusher)
    {
        pusher->entity = nullptr;
        pusher->body = nullptr;
        pusher->castsHitBody = 0;
        if (pusher->phantom)
            vehicleBlockBlower_util_82351370(pusher->phantom, nullptr);
    }
    vehicleBlock_Slot10(block, vehicle, world);
}

// 0x826037E8. The entry fired is the mode: the first sucks, the second blows.
void vehicleBlockBlower_InitClass_callback_826037E8(VehicleBlock* block, Entity* vehicle, int32_t index)
{
    auto* const self = Blower(block);
    if (HitByEmp(vehicle))
        return;
    if (index != self->isBlowing)
    {
        if (vehicle->world)
        {
            self->pusher->nextIsActive = 0;
            vehicleBlockBlower_shared_82603B28(self, vehicle->world, 0);
            Block_StopSound(vehicle, self, self->suckSoundHandle);
            Block_StopSound(vehicle, self, self->blowSoundHandle);
        }
        self->currentPush = 0.0f;
        self->fadeTimeLeft = 0.0f;
        self->kindTimeLeft = 0.0f;
    }
    vehicleBlockBlower_shared_82603BA0(self, index);
}

// 0x826038A0
void vehicleBlockBlower_InitClass_callback_826038A0(VehicleBlock* block, Entity*, int32_t)
{
    vehicleBlockBlower_shared_82603BA0(block, kOff);
}

// 0x826038A8
void vehicleBlockBlower_InitClass_callback_826038A8(VehicleBlock* block, Entity*, int32_t* pair)
{
    const auto* const self = Blower(block);
    pair[1] = 0;
    pair[0] = self->isOn ? self->isBlowing : kOff;
}

// 0x826038D0
void vehicleBlockBlower_InitClass_callback_826038D0(VehicleBlock* block, Entity*, int32_t* pair)
{
    vehicleBlockBlower_shared_82603BA0(block, pair[0]);
}

// 0x826038D8. The Xbox multiplies the two turns the other way round than slot 8 does, until that one's next step.
void vehicleBlockBlower_shared(VehicleBlock* block, GameWorld* world)
{
    auto* const self = Blower(block);
    const Entity* const vehicle = self->vehicle;
    const Vec4 position = self->transform.r[3];
    if (IsUnderWater(world, position))
    {
        vehicleBlockBlower_shared_82603B28(self, world, 0);
        Common_util_823A8DB8(vehicle->world, self->model, kBubbles, 0.0f);
        self->showsBubbles = 1;
    }
    else if (!self->funnels)
    {
        const Vec4 direction = Quat_Rotate(Quat_Multiply(kBlockTurns[self->turn], vehicle->rotation), kAxisZ);
        self->funnels = new WindFunnelEffect(world, &position, &direction, self->reach, self->funnelStartRadius, self->endRadius);
        if (self->funnels) // the Xbox writes to a null one
            self->funnels->blowsOut = self->isBlowing == kBlows;
    }
}

// 0x82603B28
void vehicleBlockBlower_shared_82603B28(VehicleBlock* block, GameWorld* world, int32_t fades)
{
    auto* const self = Blower(block);
    if (self->funnels)
    {
        self->funnels->stopMode = fades ? 1 : 2;
        self->funnels = nullptr;
    }
    if (self->showsBubbles)
    {
        Common_util_823A8E90(world, self->model, kBubbles);
        self->showsBubbles = 0;
    }
}

// 0x82603BA0
void vehicleBlockBlower_shared_82603BA0(VehicleBlock* block, int32_t mode)
{
    auto* const self = Blower(block);
    if (mode == kOff)
    {
        if (!self->isOn)
            return;
        Common_util_8260FDC8(self, 1, 0);
        Common_util_821C95F8(self, 0);
        Block_ChangeState(self, kOffState, kLockUntilDone);
        self->isOn = 0;
        return;
    }
    if (!self->isOn || mode != self->isBlowing)
    {
        Common_util_8260FDC8(self, 1, mode ? 1 : 2);
        self->isBlowing = mode;
    }
    if (!self->isOn)
    {
        Common_util_821C95F8(self, 0);
        Block_ChangeState(self, kOnState, kLockUntilDone);
        self->isOn = 1;
    }
}

// 0x82603E88
void vehicleBlockBlower_UpdateFanRotation(VehicleBlock* block, float dt)
{
    auto* const self = Blower(block);
    if (!self->isOn)
        self->fanSpeed = ToZero(self->fanSpeed, self->fanDeceleration * dt);
    else if (self->isBlowing)
        self->fanSpeed = std::fmin(self->fanAcceleration * dt + self->fanSpeed, self->fanTopSpeed);
    else
        self->fanSpeed = std::fmax(self->fanSpeed - self->fanAcceleration * dt, -self->fanTopSpeed);
    const auto turn = [self, dt](int16_t bone, float* angle) {
        if (bone == kNoBone)
            return;
        if (self->fanSpeed != 0.0f)
            *angle = WrapAngle(self->fanSpeed * dt + *angle);
        Common_util_82211AD0(self, static_cast<uint32_t>(bone), kAxisX, *angle);
    };
    turn(self->fanBone, &self->fanAngle);
    turn(self->secondFanBone, &self->secondFanAngle);
}
