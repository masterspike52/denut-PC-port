#include "game/vehicle_block_boot.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <new>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/spring_actions.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_physics.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kNoBone = 0xFF;
constexpr float kTwoPi = 6.2831855f;

// A boot's state.
enum BootState : int32_t
{
    kWaitsToGo,
    kGoesOut,
    kGoesIn,
    kOut,
    kWaits,
    kIn,
};

VehicleBlockBootInABox* Boot(VehicleBlock* block)
{
    return static_cast<VehicleBlockBootInABox*>(block);
}

void CountDown(float* time)
{
    if (*time > 0.0f)
        *time = std::fmax(*time - g_frameTime, 0.0f);
}

// Its swing once out, dying down.
float Swing(const VehicleBlockBootInABox* self)
{
    return Math_Sin_8221C130((1.0f - self->stateTimeLeft) * self->swingFrequency * kTwoPi) * (self->stateTimeLeft / self->swingDecayTime) *
           self->swingDistance;
}
} // namespace

// 0x826040A0. The Xbox gives its own 1776 bytes.
void vehicleBlockBootInABox_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockBootInABox);
    sizes->paramsSize = sizeof(VehicleBlockBootInABoxParams);
}

// 0x826040B8
const ObjectClass* VehicleBlockBootInABox_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockBootInABox_InitClass>();
}

// 0x82604100
void vehicleBlockBootInABox_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockBootInABox_GetSize;
    table->init = vehicleBlockBootInABox_Init;
    table->destroy = vehicleBlockBootInABox_callback<VehicleBlockBootInABox>;
    table->handleMessage = vehicleBlockBootInABox_HandleMessage;
    table->attachToVehicle = vehicleBlockBootInABox_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockBootInABox_DetachFromVehicle;
    table->update = vehicleBlockBootInABox_Update;
    table->secondUpdate = vehicleBlockBootInABox_InitClass_callback_82605310;
    table->enterWorld = vehicleBlockBootInABox_InitClass_callback_82604FB8;
    table->leaveWorld = vehicleBlockBootInABox_InitClass_callback_826056A0;
    table->fire = vehicleBlockBootInABox_InitClass_callback_82605740;
    table->canFire = vehicleBlockHorn_Slot24;
}

// 0x826041D8
int32_t vehicleBlockBootInABox_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kActionMemoryClass = 41;
    constexpr uint32_t kBootRole = 86;
    auto* const self = static_cast<VehicleBlockBootInABox*>(object);
    const auto* const params = static_cast<const VehicleBlockBootInABoxParams*>(created);
    self->outSoundHandle = nullptr;
    self->outSound = params->outSound;
    self->hitSoundHandle = nullptr;
    self->hitSound = params->hitSound;
    self->backSoundHandle = nullptr;
    self->backSound = params->backSound;
    self->retractSoundHandle = nullptr;
    self->retractSound = params->retractSound;
    self->worldSwingSoundHandle = nullptr;
    self->worldSwingSound = params->worldSwingSound;
    self->objectSwingSoundHandle = nullptr;
    self->objectSwingSound = params->objectSwingSound;
    self->hitEffect = params->hitEffect;
    self->hitRumble = params->hitRumble;
    self->fullLength = params->fullLength;
    self->targetLength = 0.0f;
    self->length = 0.0f;
    self->hitLength = params->fullLength;
    self->goInTime = params->goInTime;
    self->goOutTime = params->goOutTime;
    self->outTime = params->outTime;
    self->inTime = params->inTime;
    self->boneLead = params->boneLead;
    self->strength = params->strength;
    self->unk4E4 = 0.0f;
    self->state = kIn;
    self->hasHit = 0;
    self->isFullyOut = 0;
    self->unk4C0 = -1;
    self->stateTimeLeft = 0.0f;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionSpring), kActionMemoryClass);
    auto* const action = new (memory) HavokActionSpring(params->forceShare, params->radius);
    action->memSizeAndFlags = sizeof(HavokActionSpring);
    self->action = action;
    action->pushesWhenShort = params->onCompression != 0;
    action->pullsWhenLong = params->onExtension != 0;
    action->restLength = self->fullLength;
    action->strength = params->strength;
    action->damping = params->damping;
    action->isActive = 0;
    const uint8_t* const roles = Block_BoneRoles(self);
    self->bone = roles ? roles[kBootRole] : kNoBone;
    self->hasDamageType = params->hasDamageType;
    self->damageType = 0;
    if (self->hasDamageType)
    {
        const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
        self->damageType = Common_util_82384E78(&world->collisionEffects, params->hitDamageTypeName);
    }
    self->unk688 = 0;
    self->swings = params->swings;
    if (self->swings)
    {
        self->objectSwingTime = params->objectSwingTime;
        self->worldSwingTime = params->worldSwingTime;
        self->swingFrequency = params->swingFrequency;
        self->swingDistance = params->swingDistance;
    }
    self->missedSwingTime = params->missedSwingTime;
    self->actionOffset = Vec4{0.0f, 0.0f, 0.5f, 0.0f};
    self->direction = Vec4{params->direction[0], params->direction[1], params->direction[2], 0.0f};
    self->startDelay = params->startDelay;
    self->returnDelay = params->returnDelay;
    self->unk6E0 = params->unk5E0;
    Block_ChangeState(self, 3, 3);
    self->boxReach = std::max(self->boxReach, self->fullLength);
    return 1;
}

// 0x826045A8
void vehicleBlockBootInABox_HandleMessage(Object* object, void* message)
{
    constexpr uint32_t kNoKey = 0xFFFFFFFFu;
    auto* const self = static_cast<VehicleBlockBootInABox*>(object);
    HavokActionSpring* const action = self->action;
    switch (*static_cast<const int32_t*>(message))
    {
    case kObjMsgAvatarDeleteShapeReferences:
        if (action->hitEntity)
        {
            const auto* const range = static_cast<const WorldMessageRange*>(message);
            const auto* const end = static_cast<const VehicleSpringContact*>(range->end);
            for (auto* contact = static_cast<const VehicleSpringContact*>(range->begin); contact < end; ++contact)
            {
                if (action->hitEntity == contact->entity && action->hitShapeKey == contact->shapeKey)
                {
                    action->hitEntity = nullptr;
                    action->hitShapeKey = kNoKey;
                }
            }
        }
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (action->hitEntity && (!body || action->hitEntity == body))
            action->hitEntity = nullptr;
        break;
    }
    case kVehicleMsgVehicleRemoved:
        vehicleBlockBootInABox_InitClass_callback_helper(self);
        break;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x826046A0
int32_t vehicleBlockBootInABox_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                               int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x48243;
    auto* const self = Boot(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->outSoundHandle = Block_MakeSound(vehicle, self->outSound, MultiRef_callback_825F9878);
    self->hitSoundHandle = Block_MakeSound(vehicle, self->hitSound, MultiRef_callback_825F9878);
    self->backSoundHandle = Block_MakeSound(vehicle, self->backSound, MultiRef_callback_825F9878);
    self->retractSoundHandle = Block_MakeSound(vehicle, self->retractSound, MultiRef_callback_825F9878);
    self->worldSwingSoundHandle = Block_MakeSound(vehicle, self->worldSwingSound, MultiRef_callback_825F9878);
    self->objectSwingSoundHandle = Block_MakeSound(vehicle, self->objectSwingSound, MultiRef_callback_825F9878);
    if (Block_IsReplaying() && self->bone != kNoBone && Block_KeepAnimPlayer(self))
        Block_HookBone(self, static_cast<uint32_t>(self->bone), kAnimBoneHook, self);
    return 1;
}

// 0x82604840
void vehicleBlockBootInABox_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Boot(block);
    Block_DropSound(vehicle, self, self->outSoundHandle);
    Block_DropSound(vehicle, self, self->hitSoundHandle);
    Block_DropSound(vehicle, self, self->backSoundHandle);
    Block_DropSound(vehicle, self, self->retractSoundHandle);
    Block_DropSound(vehicle, self, self->worldSwingSoundHandle);
    Block_DropSound(vehicle, self, self->objectSwingSoundHandle);
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x82604920
void vehicleBlockBootInABox_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kMissedSwing = 0.5f;
    auto* const self = Boot(block);
    switch (self->state)
    {
    case kWaitsToGo:
        // The Xbox too raises this each step it waits, and only takes one off again while countsInVehicle is set.
        if (self->stateTimeLeft > 0.0f)
        {
            ++vehicle->activeCounts[1];
            CountDown(&self->stateTimeLeft);
        }
        if (self->stateTimeLeft <= 0.0f)
        {
            self->stateTimeLeft = self->goOutTime;
            self->state = kGoesOut;
            Block_PlayAtBlock(self->vehicle, self, self->outSoundHandle);
        }
        break;
    case kGoesOut:
        CountDown(&self->stateTimeLeft);
        self->targetLength = Math_Remap(self->stateTimeLeft, 0.0f, self->goOutTime, self->fullLength, 0.0f);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->targetLength = self->fullLength;
            self->stateTimeLeft = self->outTime;
            self->state = kOut;
            if (self->swings)
                self->stateTimeLeft += self->missedSwingTime;
        }
        break;
    case kGoesIn:
        CountDown(&self->stateTimeLeft);
        self->targetLength =
            Math_Remap(self->stateTimeLeft, 0.0f, self->goInTime, 0.0f, self->hasHit ? self->hitLength : self->fullLength);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->length = 0.0f;
            self->isFullyOut = 0;
            self->stateTimeLeft = self->returnDelay;
            self->state = kWaits;
            Block_PlayAtBlock(vehicle, self, self->backSoundHandle);
            Common_util_821C95F8(self, 0);
            Block_ChangeState(self, 3, 3);
        }
        break;
    case kOut:
        if (self->staysOut)
            break;
        if (!self->hasHit && !self->isFullyOut && self->length == self->fullLength)
        {
            self->swingDecayTime = self->stateTimeLeft;
            self->isFullyOut = 1;
        }
        CountDown(&self->stateTimeLeft);
        if (self->stateTimeLeft > 0.0f)
        {
            if (!self->swings)
                break;
            if (self->hasHit)
                self->length = Swing(self) + self->hitLength;
            else if (self->isFullyOut)
                self->length = Swing(self) * kMissedSwing + self->fullLength;
            break;
        }
        self->hitLength = self->length;
        self->state = kGoesIn;
        self->stateTimeLeft = self->length / self->fullLength * self->goInTime;
        Block_StopSound(vehicle, self, self->worldSwingSoundHandle);
        Block_StopSound(vehicle, self, self->objectSwingSoundHandle);
        Block_PlayAtBlock(vehicle, self, self->retractSoundHandle);
        break;
    case kWaits:
        CountDown(&self->stateTimeLeft);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->stateTimeLeft = self->inTime;
            self->state = kIn;
        }
        break;
    case kIn:
        CountDown(&self->stateTimeLeft);
        if (self->stateTimeLeft <= 0.0f && self->countsInVehicle)
        {
            --vehicle->activeCounts[1];
            self->countsInVehicle = 0;
        }
        self->unk688 = 0;
        break;
    default:
        break;
    }
    if (vehicle->vehicleFlags & kHitByEmp)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x82604FB8. Puts its action on the vehicle's body, ahead of its bone.
void vehicleBlockBootInABox_InitClass_callback_82604FB8(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world)
{
    auto* const self = Boot(block);
    HavokActionSpring* const action = self->action;
    const Vec4& turn = kBlockTurns[self->turn];
    const SkeletonBone* const bone =
        Common_util_82212020(reinterpret_cast<void**>(self->model), static_cast<uint32_t>(self->bone));
    const Vec4 offset = Add(Vec4{bone->position[0], bone->position[1], bone->position[2], 0.0f}, self->actionOffset);
    self->vehicleDirection = Quat_Rotate(turn, Direction(self->direction));

    action->entity = vehicle->rigidBody;
    hkReferencedObject_addReference(action->entity);
    action->skippedShape = Caff_Address(self);
    action->direction = self->vehicleDirection;
    action->point = Add(self->localTransform.r[3], Quat_Rotate(turn, offset));
    if (self->countsInVehicle)
        ++vehicle->activeCounts[1];

    WorldPhysics* const physics = &world->physics;
    void** const end = InlineArray_End<void*>(physics->actionsToRemove);
    void** const leaving = std::find(InlineArray_Begin<void*>(physics->actionsToRemove), end, static_cast<void*>(action));
    if (leaving != end)
        InlineArray_Remove(&physics->actionsToRemove, leaving);
    else
        hkpWorld_AddAction(t_threadContext.world, action);
    Common_util_8238EB08(physics, action->phantom, 0);
    vehicleBlock_Slot9(self, vehicle, world);
}

// 0x82605310. Follows its action, and tells the first thing it hits.
void vehicleBlockBootInABox_InitClass_callback_82605310(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kOwnDamageType = -2;
    constexpr uint32_t kHitFlags = 0x100010;
    constexpr float kEffectTime = 3.0f;
    auto* const self = Boot(block);
    HavokActionSpring* const action = self->action;
    void* hit = nullptr;
    switch (self->state)
    {
    case kGoesOut:
    case kGoesIn:
        self->length = action->length;
        action->isActive = 1;
        action->restLength = self->targetLength;
        if (self->state == kGoesOut)
            hit = action->hitEntity;
        break;
    case kOut:
        action->isActive = 1;
        action->restLength = self->targetLength;
        hit = action->hitEntity;
        if (!self->hasHit && !hit && (!self->swings || !self->isFullyOut))
        {
            action->length = action->restLength;
            self->length = action->length;
        }
        else
        {
            action->restLength = self->hitLength;
        }
        break;
    case kIn:
        self->length = 0.0f;
        action->isActive = 0;
        self->hasHit = 0;
        self->isFullyOut = 0;
        action->hitEntity = nullptr;
        action->length = 0.0f;
        break;
    default:
        break;
    }
    Common_util_8222C388(self, static_cast<uint32_t>(self->bone),
                         Scale(self->direction, self->boneLead + self->length));

    if (!self->hasHit && hit)
    {
        bool known = false;
        if (auto* const entity = static_cast<Entity*>(HavokEntity_UserData(hit)))
        {
            const Vec4 normal = Scale(action->hitDirection, -1.0f);
            void* part = nullptr;
            known = Common_util_823A89A0(entity, hit, vehicle, nullptr, &action->hitPoint, &normal, &action->closingVelocity,
                                         static_cast<int32_t>(action->hitShapeKey),
                                         entity == vehicle ? kOwnDamageType : self->damageType, kHitFlags, &part);
            if (part)
                Common_util_8234ADF0(part, &action->hitPoint, &action->lastForce, kXboxFrameTime);
            if (self->hitRumble)
                Common_util_825E93B8(vehicle, &self->hitRumble);
        }
        self->hasHit = 1;
        if (self->hasDamageType)
        {
            self->state = kOut;
            if (self->swings)
            {
                self->stateTimeLeft = known ? self->objectSwingTime : self->worldSwingTime;
                self->swingDecayTime = self->stateTimeLeft;
                Block_PlayAtBlock(vehicle, self, known ? self->objectSwingSoundHandle : self->worldSwingSoundHandle);
            }
            else
            {
                self->stateTimeLeft = self->outTime;
            }
            self->hitLength = action->length;
            self->targetLength = action->length;
        }
        Block_PlayAtBlock(vehicle, self, self->hitSoundHandle);
        if (self->hitEffect)
            World_SpawnEffect(vehicle->world, &self->hitEffect, &action->hitPoint, kEffectTime, &action->hitDirection, nullptr,
                              nullptr, nullptr);
    }
    action->hitEntity = nullptr;
    Common_util_8260F5C8(self, vehicle, dt);
}

// 0x826056A0
void vehicleBlockBootInABox_InitClass_callback_826056A0(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world)
{
    auto* const self = Boot(block);
    if (HavokActionSpring* const action = self->action)
    {
        Common_util_8238EAB0(&world->physics, action);
        Common_util_8238EB90(&world->physics, action->phantom, 1);
        if (action->entity)
            hkReferencedObject_removeReference(action->entity);
        action->entity = nullptr;
    }
    if (self->countsInVehicle)
        --vehicle->activeCounts[1];
    vehicleBlock_Slot10(self, vehicle, world);
}

// 0x82605740
void vehicleBlockBootInABox_InitClass_callback_82605740(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Boot(block);
    if ((vehicle->vehicleFlags & kHitByEmp) || self->state != kIn || self->stateTimeLeft > 0.0f)
        return;
    self->stateTimeLeft = self->startDelay;
    self->state = kWaitsToGo;
    Common_util_821C95F8(self, 0);
    Block_ChangeState(self, 1, 3);
}

// 0x826058B8
void vehicleBlockBootInABox_InitClass_callback_helper(VehicleBlock* block)
{
    auto* const self = Boot(block);
    Block_StopSound(self->vehicle, self, self->outSoundHandle);
    Block_StopSound(self->vehicle, self, self->hitSoundHandle);
    Block_StopSound(self->vehicle, self, self->backSoundHandle);
    Block_StopSound(self->vehicle, self, self->retractSoundHandle);
    Block_StopSound(self->vehicle, self, self->worldSwingSoundHandle);
    Block_StopSound(self->vehicle, self, self->objectSwingSoundHandle);
}
