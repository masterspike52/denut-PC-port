#include "game/vehicle_block_springs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <new>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/thread_context.h"
#include "game/actuator.h"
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
constexpr int32_t kNoDamageType = -2;
constexpr uint32_t kPadRole = 86; // the bone that goes out and in
constexpr float kEffectTime = 3.0f;
constexpr float kTwoPi = 6.2831855f;

// A buffer's state and a spring's.
enum BufferState : int32_t
{
    kBufferHatchOpens,
    kBufferGoesOut,
    kBufferGoesIn,
    kBufferOut,
    kBufferHatchCloses,
    kBufferIn,
};
enum SpringState : int32_t
{
    kSpringGoesOut,
    kSpringGoesIn,
    kSpringOut,
    kSpringIn,
};

VehicleBlockBuffer* Buffer(VehicleBlock* block)
{
    return static_cast<VehicleBlockBuffer*>(block);
}

VehicleBlockSpring* Spring(VehicleBlock* block)
{
    return static_cast<VehicleBlockSpring*>(block);
}

int32_t BoneOfRole(const VehicleBlock* block, uint32_t role)
{
    const uint8_t* const roles = Block_BoneRoles(block);
    return roles ? roles[role] : kNoBone;
}

void CountDown(float* time, float step)
{
    if (*time != 0.0f)
        *time = std::fmax(*time - step, 0.0f);
}

// Tells what the body belongs to that the vehicle hit it.
void HitBody(Entity* vehicle, void* body, const Vec4& point, const Vec4& normal, const Vec4& speed, uint32_t key,
             int32_t damageType)
{
    const Vec4 back = Scale(normal, -1.0f);
    Entity_RecordContactAtShapeKey(static_cast<Entity*>(HavokEntity_UserData(body)), body, vehicle, nullptr, &point, &back,
                         &speed, static_cast<int32_t>(key), damageType, 0, nullptr);
}

VehicleSpring* FindSpring(const Entity* vehicle, const VehicleBlock* block)
{
    const VehicleSpringArray* const springs = vehicle->vehicleParts.springs;
    if (!springs)
        return nullptr;
    auto* const all = static_cast<VehicleSpring*>(springs->springs.data);
    for (int32_t i = 0; i < springs->springs.size; ++i)
    {
        if (all[i].block == block)
            return &all[i];
    }
    return nullptr;
}

void SetSpringsActive(Entity* vehicle, int32_t active)
{
    if (vehicle->vehicleParts.springs)
        vehicle->vehicleParts.springs->isEnabled = active;
}

void TurnHatch(VehicleBlockBuffer* self, float angle)
{
    vehicleBlock_TurnBone(self, static_cast<uint32_t>(self->hatchBone), kAxisX, angle);
}

// Ends a spring's push.
void StopPushing(VehicleBlockSpring* self, Entity* vehicle)
{
    self->isPushing = 0;
    --vehicle->pushingSpringCount;
}
} // namespace

// 0x826059B8. The Xbox gives its own 1552 bytes.
void vehicleBlockBuffer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockBuffer);
    sizes->paramsSize = sizeof(VehicleBlockBufferParams);
}

// 0x826059D0
const ObjectClass* VehicleBlockBuffer_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockBuffer_InitClass>();
}

// 0x82605A18
void vehicleBlockBuffer_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockBuffer_GetSize;
    table->init = vehicleBlockBuffer_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockBuffer_HandleMessage;
    table->attachToVehicle = vehicleBlockBuffer_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockBuffer_DetachFromVehicle;
    table->update = vehicleBlockBuffer_Update;
    table->secondUpdate = vehicleBlockBuffer_SecondUpdate;
    table->addToPhysicsLists = vehicleBlockBuffer_AddToPhysicsLists;
    table->fire = vehicleBlockBuffer_Fire;
    table->canFire = vehicleBlock_CanFireUnlessEmp;
}

// 0x82605B00
int32_t vehicleBlockBuffer_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kLength = 0.8f;
    constexpr float kStrength = 50000.0f;
    constexpr uint32_t kOtherRole = 85;
    constexpr uint32_t kHatchRole = 31;
    auto* const self = static_cast<VehicleBlockBuffer*>(object);
    const auto* const params = static_cast<const VehicleBlockBufferParams*>(created);
    self->outSoundHandle = nullptr;
    self->outSound = params->outSound;
    self->hitSoundHandle = nullptr;
    self->hitSound = params->hitSound;
    self->backSoundHandle = nullptr;
    self->backSound = params->backSound;
    self->fullLength = kLength;
    self->targetLength = kLength;
    self->length = 0.0f;
    self->goInLength = kLength;
    self->hitEffect = params->hitEffect;
    self->goInTime = params->goInTime;
    self->goOutTime = params->goOutTime;
    self->outTime = params->outTime;
    self->inTime = params->inTime;
    self->staysOut = 1;
    self->unk4D8 = params->unk51C;
    self->strength = kStrength;
    self->unk4E0 = 0.0f;
    self->stateTimeLeft = 0.0f;
    self->hasHit = 0;
    self->state = params->startsOut ? kBufferOut : kBufferIn;
    self->padBone = BoneOfRole(self, kPadRole);
    self->unk4BC = BoneOfRole(self, kOtherRole);
    self->hasDamageType = params->hasDamageType;
    self->damageType = kNoDamageType;
    if (self->hasDamageType)
    {
        const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
        self->damageType = CollisionDamageTable_FindRow(&world->collisionEffects, params->hitDamageTypeName);
    }
    self->unk5B8 = 0;
    self->swings = params->swings;
    if (self->swings)
    {
        self->unk5D8 = params->unk4EC;
        self->unk5DC = params->unk4F0;
        self->swingFrequency = params->swingFrequency;
        self->swingDistance = params->swingDistance;
    }
    self->direction = Vec4{params->direction[0], params->direction[1], params->direction[2], 0.0f};
    self->hasHatch = params->hasHatch;
    if (self->hasHatch)
    {
        self->hatchOpenTime = params->hatchOpenTime;
        self->hatchCloseTime = params->hatchCloseTime;
        self->hatchAngle = params->hatchAngle;
        self->hatchBone = BoneOfRole(self, kHatchRole);
    }
    return 1;
}

// 0x82605D28
void vehicleBlockBuffer_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockBuffer*>(object);
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved)
        Block_StopSound(self->vehicle, self, self->outSoundHandle);
    vehicleBlock_HandleMessage(object, message);
}

// 0x82605D98
int32_t vehicleBlockBuffer_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x41003;
    constexpr uint32_t kHatchFlag = 0x40;
    auto* const self = Buffer(block);
    flags |= self->hasHatch ? kSlot5Flags | kHatchFlag : kSlot5Flags;
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags))
        return 0;
    self->outSoundHandle = Block_MakeSound(vehicle, self->outSound, vehicleBlock_PlaceSoundAtVehicle);
    self->hitSoundHandle = Block_MakeSound(vehicle, self->hitSound, vehicleBlock_PlaceSoundAtVehicle);
    self->backSoundHandle = Block_MakeSound(vehicle, self->backSound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x82605E78
void vehicleBlockBuffer_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Buffer(block);
    Block_DropSound(vehicle, self, self->outSoundHandle);
    Block_DropSound(vehicle, self, self->hitSoundHandle);
    Block_DropSound(vehicle, self, self->backSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82605F00
void vehicleBlockBuffer_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Buffer(block);
    switch (self->state)
    {
    case kBufferHatchOpens:
        CountDown(&self->stateTimeLeft, g_frameTime);
        TurnHatch(self, WrapAngle(WrapAngle(-self->hatchAngle) * (self->stateTimeLeft / self->hatchOpenTime) + self->hatchAngle));
        if (self->stateTimeLeft <= 0.0f)
        {
            TurnHatch(self, self->hatchAngle);
            self->stateTimeLeft = self->goOutTime;
            self->state = kBufferGoesOut;
            Block_PlayAtBlock(self->vehicle, self, self->outSoundHandle);
        }
        break;
    case kBufferGoesOut:
        if (self->hasHatch)
            TurnHatch(self, self->hatchAngle);
        CountDown(&self->stateTimeLeft, g_frameTime);
        self->targetLength = Math_Remap(self->stateTimeLeft, 0.0f, self->goOutTime, self->fullLength, 0.0f);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->targetLength = self->fullLength;
            self->stateTimeLeft = self->outTime;
            self->state = kBufferOut;
        }
        break;
    case kBufferGoesIn:
        if (self->hasHatch)
            TurnHatch(self, self->hatchAngle);
        CountDown(&self->stateTimeLeft, g_frameTime);
        self->targetLength =
            Math_Remap(self->stateTimeLeft, 0.0f, self->goInTime, 0.0f, self->hasHit ? self->goInLength : self->fullLength);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->length = 0.0f;
            self->stateTimeLeft = self->hasHatch ? self->hatchCloseTime : self->inTime;
            self->state = self->hasHatch ? kBufferHatchCloses : kBufferIn;
            Block_PlayAtBlock(vehicle, self, self->backSoundHandle);
        }
        break;
    case kBufferOut:
        if (self->hasHatch)
            TurnHatch(self, self->hatchAngle);
        if (self->staysOut)
            break;
        CountDown(&self->stateTimeLeft, g_frameTime);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->state = kBufferGoesIn;
            self->stateTimeLeft = self->length / self->fullLength * self->goInTime;
            if (self->hasHatch)
                self->goInLength = self->length;
        }
        else if (self->hasHit && self->swings)
        {
            const float swing = Math_PolynomialSin((1.0f - self->stateTimeLeft) * self->swingFrequency * kTwoPi);
            self->length = self->goInLength + swing * (self->stateTimeLeft / self->swingDecayTime) * self->swingDistance;
        }
        break;
    case kBufferHatchCloses:
        CountDown(&self->stateTimeLeft, g_frameTime);
        TurnHatch(self, WrapAngle(WrapAngle(self->hatchAngle) * (self->stateTimeLeft / self->hatchCloseTime)));
        if (self->stateTimeLeft <= 0.0f)
        {
            self->stateTimeLeft = self->inTime;
            self->state = kBufferIn;
        }
        break;
    case kBufferIn:
        if (self->hasHatch)
            TurnHatch(self, 0.0f);
        if (self->stateTimeLeft > 0.0f)
            CountDown(&self->stateTimeLeft, g_frameTime);
        self->unk5B8 = 0;
        break;
    default:
        break;
    }
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x82606440. Takes its length from the vehicle's spring for it, and shows what that hit.
void vehicleBlockBuffer_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kPadRest = 0.125f;
    auto* const self = Buffer(block);
    VehicleSpring* const spring = FindSpring(vehicle, self);
    if (vehicle->editorCount > 0 || vehicle->isPickedUp || vehicle->cutscene || vehicle->isGhost)
    {
        SetSpringsActive(vehicle, 0);
        if (spring)
            spring->pushedEntity = nullptr;
        vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
        return;
    }
    if (!spring)
    {
        vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
        return;
    }
    void* hit = nullptr;
    switch (self->state)
    {
    case kBufferGoesOut:
    case kBufferGoesIn:
        SetSpringsActive(vehicle, 1);
        self->length = spring->length;
        spring->restLength = self->targetLength;
        if (self->state == kBufferGoesOut)
            hit = spring->pushedEntity;
        break;
    case kBufferOut:
        SetSpringsActive(vehicle, 1);
        self->length = spring->length;
        hit = spring->pushedEntity;
        break;
    case kBufferIn:
        SetSpringsActive(vehicle, 0);
        self->length = 0.0f;
        spring->restLength = 0.0f;
        break;
    default:
        break;
    }
    vehicleBlock_MoveBone(self, static_cast<uint32_t>(self->padBone),
                         Scale(self->direction, self->length - self->fullLength + kPadRest));
    if (hit && HavokEntity_UserData(hit))
    {
        HitBody(vehicle, hit, spring->hitPoint, spring->hitNormal, spring->pointVelocity, spring->hitShapeKey, self->damageType);
        ++vehicle->vehicleParts.touchCounts[0];
        Block_PlayAtBlock(vehicle, self, self->hitSoundHandle);
        if (self->hitEffect)
            World_SpawnEffect(vehicle->world, &self->hitEffect, &spring->hitPoint, kEffectTime, &spring->hitNormal, nullptr,
                              nullptr, nullptr);
    }
    spring->pushedEntity = nullptr;
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x82606710
void vehicleBlockBuffer_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Buffer(block);
    if ((vehicle->vehicleFlags & kHitByEmp) || self->state != kBufferIn || self->stateTimeLeft > 0.0f)
        return;
    if (self->hasHatch)
    {
        self->stateTimeLeft = self->hatchOpenTime;
        self->state = kBufferHatchOpens;
        return;
    }
    self->stateTimeLeft = self->goOutTime;
    self->state = kBufferGoesOut;
    Block_PlayAtBlock(self->vehicle, self, self->outSoundHandle);
}

// 0x826067C8
void vehicleBlockBuffer_AddToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    auto* const entry = static_cast<VehicleSpringEntry*>(InlineArray_Push(&lists->springs));
    if (!entry)
        return;
    entry->block = block;
    entry->position = TransformPoint(Vec4{0.0f, 0.0f, -0.195f, 0.0f}, block->localTransform);
    entry->direction = Quat_Rotate(kBlockTurns[block->turn], kAxisZ);
    entry->length = 0.8f;
    entry->strength = 50000.0f;
    entry->compressionDamping = 5.5f;
    entry->relaxationDamping = 10.0f;
    entry->actsWhenShorter = 1;
    entry->actsWhenLonger = 1;
    entry->friction = 1.5f;
}

// 0x8261EDE8. The Xbox gives its own 1552 bytes.
void vehicleBlockSpring_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSpring);
    sizes->paramsSize = sizeof(VehicleBlockSpringParams);
}

// 0x8261EE00
const ObjectClass* VehicleBlockSpring_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockSpring_InitClass>();
}

// 0x8261EE48
void vehicleBlockSpring_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockSpring_GetSize;
    table->init = vehicleBlockSpring_Init;
    table->destroy = vehicleBlock_DestroyAction<VehicleBlockSpring>;
    table->handleMessage = vehicleBlockSpring_HandleMessage;
    table->attachToVehicle = vehicleBlockSpring_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockSpring_DetachFromVehicle;
    table->update = vehicleBlockSpring_Update;
    table->secondUpdate = vehicleBlockSpring_SecondUpdate;
    table->enterWorld = vehicleBlockSpring_EnterWorld;
    table->leaveWorld = vehicleBlockSpring_LeaveWorld;
    table->fire = vehicleBlockSpring_Fire;
    table->stopFire = vehicleBlockSpring_StopFire;
    table->canFire = vehicleBlock_CanFireUnlessEmp;
}

// 0x8261EF20
int32_t vehicleBlockSpring_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kActionMemoryClass = 41;
    constexpr uint8_t kEditedValue = 1;
    auto* const self = static_cast<VehicleBlockSpring*>(object);
    const auto* const params = static_cast<const VehicleBlockSpringParams*>(created);
    self->outSoundHandle = nullptr;
    self->outSound = params->outSound;
    self->hitSoundHandle = nullptr;
    self->hitSound = params->hitSound;
    self->backSoundHandle = nullptr;
    self->backSound = params->backSound;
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
    self->centreForceShare = params->centreForceShare;
    self->strength = params->strength;
    self->state = kSpringIn;
    self->hasHit = 0;
    self->perturbationTime = 0.0f;
    self->stateTimeLeft = 0.0f;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionVehicleSpring), kActionMemoryClass);
    auto* const action = new (memory) HavokActionVehicleSpring();
    action->memSizeAndFlags = sizeof(HavokActionVehicleSpring);
    self->action = action;
    action->pushesWhenShort = params->onCompression != 0;
    action->pullsWhenLong = params->onExtension != 0;
    action->restLength = self->fullLength;
    action->strength = params->strength;
    action->damping = params->damping;
    action->isActive = 0;
    self->unk5B8 = 0;
    self->padBone = BoneOfRole(self, kPadRole);
    self->direction = Vec4{params->direction[0], params->direction[1], params->direction[2], 0.0f};
    self->startPush = params->startPush;
    self->endPush = params->endPush;
    self->pushTime = params->pushTime;
    std::copy(std::begin(params->pushScales), std::end(params->pushScales), self->pushScales);
    vehicleBlock_SetModelValue(self, kEditedValue, 0);
    self->boxReach = std::max(self->boxReach, self->fullLength);
    return 1;
}

// 0x821B3EB8
void vehicleBlockSpring_HandleMessage(Object* object, void* message)
{
    constexpr uint8_t kEditedValue = 1;
    constexpr uint32_t kNoKey = 0xFFFFFFFFu;
    auto* const self = static_cast<VehicleBlockSpring*>(object);
    HavokActionVehicleSpring* const action = self->action;
    switch (*static_cast<const int32_t*>(message))
    {
    case kObjMsgAvatarDeleteShapeReferences:
        if (action->hitEntity)
        {
            const auto* const range = static_cast<const WorldMessageRange*>(message);
            const auto* const end = static_cast<const BrokenOffPart*>(range->end);
            for (auto* part = static_cast<const BrokenOffPart*>(range->begin); part < end; ++part)
            {
                if (action->hitEntity == part->body && action->hitShapeKey == static_cast<uint32_t>(part->shapeKey))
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
        Block_StopSound(self->vehicle, self, self->outSoundHandle);
        break;
    case kObjMsgBanjoVehicleBlockBeingEditedChange:
        vehicleBlock_SetModelValue(self, kEditedValue, static_cast<const VehicleMessageInt*>(message)->value != 0);
        break;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261F160
int32_t vehicleBlockSpring_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x248207;
    auto* const self = Spring(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->springCount;
    self->outSoundHandle = Block_MakeSound(vehicle, self->outSound, vehicleBlock_PlaceSoundAtVehicle);
    self->hitSoundHandle = Block_MakeSound(vehicle, self->hitSound, vehicleBlock_PlaceSoundAtVehicle);
    self->backSoundHandle = Block_MakeSound(vehicle, self->backSound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x8261F230
void vehicleBlockSpring_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Spring(block);
    --vehicle->springCount;
    Block_DropSound(vehicle, self, self->outSoundHandle);
    Block_DropSound(vehicle, self, self->hitSoundHandle);
    Block_DropSound(vehicle, self, self->backSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8226F938
void vehicleBlockSpring_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr uint32_t kJumpFlag = 0x2000000; // the vehicle's vehicleState
    constexpr float kEffectSeconds = 1.5f;
    constexpr int32_t kEffectParam = 5;
    auto* const self = Spring(block);
    switch (self->state)
    {
    case kSpringGoesOut:
        if (!self->countsInVehicle)
        {
            ++vehicle->activeCounts[0];
            self->countsInVehicle = 1;
        }
        CountDown(&self->stateTimeLeft, g_frameTime);
        self->targetLength = Math_Remap(self->stateTimeLeft, 0.0f, self->goOutTime, self->fullLength, 0.0f);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->targetLength = self->fullLength;
            self->stateTimeLeft = self->outTime;
            self->state = kSpringOut;
        }
        break;
    case kSpringGoesIn:
        CountDown(&self->stateTimeLeft, g_frameTime);
        self->targetLength =
            Math_Remap(self->stateTimeLeft, 0.0f, self->goInTime, 0.0f, self->hasHit ? self->hitLength : self->fullLength);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->length = 0.0f;
            self->stateTimeLeft = self->inTime;
            self->state = kSpringIn;
            Block_PlayAtBlock(vehicle, self, self->backSoundHandle);
        }
        break;
    case kSpringOut:
        CountDown(&self->stateTimeLeft, g_frameTime);
        if (self->stateTimeLeft <= 0.0f)
        {
            self->stateTimeLeft = self->length / self->fullLength * self->goInTime;
            self->state = kSpringGoesIn;
        }
        break;
    case kSpringIn:
        if (self->stateTimeLeft > 0.0f)
            CountDown(&self->stateTimeLeft, g_frameTime);
        if (self->stateTimeLeft <= 0.0f && self->countsInVehicle)
        {
            --vehicle->activeCounts[0];
            self->countsInVehicle = 0;
        }
        self->unk5B8 = 0;
        break;
    default:
        break;
    }

    if (vehicle->world->effectManager && self->model)
    {
        if (EffectInstance* const locator = LocatorList_FindInstanceByName(&self->model->effects, "jumpPerturbation"))
        {
            if (!(vehicle->vehicleState & kJumpFlag))
            {
                locator->ownerEffect->isActive = 0;
                self->perturbationTime = 0.0f;
            }
            else if (self->perturbationTime >= kEffectSeconds)
            {
                locator->ownerEffect->isActive = 0;
            }
            else
            {
                locator->SetParameter(kEffectParam, 0);
                self->perturbationTime += dt;
            }
        }
    }
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x821B8500. Follows its action; facing down, what it hits has it push the vehicle up for a while.
void vehicleBlockSpring_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Spring(block);
    HavokActionVehicleSpring* const action = self->action;
    void* hit = nullptr;
    action->skipsCentreForce = self->facesDown != 0;
    switch (self->state)
    {
    case kSpringGoesOut:
    case kSpringGoesIn:
        self->length = action->length;
        action->isActive = 1;
        action->restLength = self->targetLength;
        if (self->state == kSpringGoesOut)
            hit = action->hitEntity;
        break;
    case kSpringOut:
        self->length = action->length;
        hit = action->hitEntity;
        break;
    case kSpringIn:
        self->length = 0.0f;
        action->isActive = 0;
        self->hasHit = 0;
        action->hitEntity = nullptr;
        action->length = 0.0f;
        break;
    default:
        break;
    }
    vehicleBlock_MoveBone(self, static_cast<uint32_t>(self->padBone), Scale(self->direction, self->length));

    if (!self->hasHit && hit)
    {
        if (HavokEntity_UserData(hit))
        {
            HitBody(vehicle, hit, action->hitPoint, action->hitDirection, action->closingVelocity, action->hitShapeKey, kNoDamageType);
            if (self->hitRumble)
                Vehicle_RumbleDriverPad(vehicle, &self->hitRumble);
        }
        self->hasHit = 1;
        Block_PlayAtBlock(vehicle, self, self->hitSoundHandle);
        if (self->hitEffect)
            World_SpawnEffect(vehicle->world, &self->hitEffect, &action->hitPoint, kEffectTime, &action->hitDirection, nullptr,
                              nullptr, nullptr);
        if (hit != vehicle->rigidBody && self->facesDown && !self->isPushing)
        {
            self->isPushing = 1;
            self->pushDirection = action->hitDirection;
            ++vehicle->pushingSpringCount;
            self->pushTimeLeft = self->pushTime;
        }
    }

    if (self->isPushing)
    {
        const bool counting = self->pushTimeLeft > 0.0f;
        if (counting)
            CountDown(&self->pushTimeLeft, vehicle->frameTime);
        if (counting && self->pushTimeLeft == 0.0f)
        {
            StopPushing(self, vehicle);
        }
        else
        {
            const bool fixed = vehicle->world->levelNumber == 1;
            const float first = fixed ? 15000.0f : self->startPush;
            const float last = fixed ? 14000.0f : self->endPush;
            const float push = Math_Remap(self->pushTimeLeft, 0.0f, self->pushTime, last, first);
            const int32_t others =
                std::min<int32_t>(vehicle->pushingSpringCount - 1, static_cast<int32_t>(std::size(self->pushScales)) - 1);
            const Vec4 force = Scale(self->pushDirection, push * self->pushScales[others] * self->centreForceShare);
            HavokRigidBody_ApplyForce(vehicle->rigidBody, dt, &force);
            if (self->buttonReleased)
            {
                self->pushTimeLeft = 0.0f;
                self->buttonReleased = 0;
                StopPushing(self, vehicle);
            }
        }
    }
    action->hitEntity = nullptr;
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x8261F2C8. Puts its action on the vehicle's body, from its bone.
void vehicleBlockSpring_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    constexpr float kNear = 0.01f;
    auto* const self = Spring(block);
    HavokActionVehicleSpring* const action = self->action;
    const Vec4& turn = kBlockTurns[self->turn];
    const SkeletonBone* const bone =
        ModelInstance_GetSkeletonBone(reinterpret_cast<void**>(self->model), static_cast<uint32_t>(self->padBone));
    const Vec4 point =
        Add(self->localTransform.r[3], Quat_Rotate(turn, Vec4{bone->position[0], bone->position[1], bone->position[2], 0.0f}));
    self->vehicleDirection = Quat_Rotate(turn, Direction(self->direction));

    action->entity = vehicle->rigidBody;
    hkReferencedObject_addReference(action->entity);
    HavokArray* const users = &action->carrierUserData;
    if (users->size == (users->capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(users, sizeof(void*));
    static_cast<void**>(users->data)[users->size++] = HavokEntity_UserData(action->entity);
    action->centreShare = self->centreForceShare;
    action->point = point;
    action->direction = self->vehicleDirection;

    WorldPhysics* const physics = &world->physics;
    void** const end = InlineArray_End<void*>(physics->actionsToRemove);
    void** const leaving = std::find(InlineArray_Begin<void*>(physics->actionsToRemove), end, static_cast<void*>(action));
    if (leaving != end)
        InlineArray_Remove(&physics->actionsToRemove, leaving);
    else
        hkpWorld_AddAction(t_threadContext.world, action);
    WorldPhysics_AddPhantom(physics, action->phantom, 0);

    if (std::fabs(self->vehicleDirection.x) <= kNear && std::fabs(self->vehicleDirection.y + 1.0f) <= kNear &&
        std::fabs(self->vehicleDirection.z) <= kNear)
        self->facesDown = 1;
    if (self->isPushing)
        ++vehicle->pushingSpringCount;
    if (self->countsInVehicle)
        ++vehicle->activeCounts[0];
    vehicleBlock_EnterWorld(self, vehicle, world);
}

// 0x8261F6B0
void vehicleBlockSpring_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Spring(block);
    if (HavokActionVehicleSpring* const action = self->action)
    {
        WorldPhysics_RemoveAction(&world->physics, action);
        WorldPhysics_RemovePhantom(&world->physics, action->phantom, 1);
        // The Xbox writes before the array without the entry, or reads the null body's; neither comes up.
        if (action->entity)
        {
            void** const begin = static_cast<void**>(action->carrierUserData.data);
            void** const end = begin + action->carrierUserData.size;
            void** const entry = std::find(begin, end, HavokEntity_UserData(action->entity));
            if (entry != end)
            {
                *entry = end[-1];
                --action->carrierUserData.size;
            }
            hkReferencedObject_removeReference(action->entity);
        }
        action->entity = nullptr;
    }
    if (self->isPushing)
        --vehicle->pushingSpringCount;
    if (self->countsInVehicle)
        --vehicle->activeCounts[0];
    self->facesDown = 0;
    vehicleBlock_LeaveWorld(self, vehicle, world);
}

// 0x8261F7C8
void vehicleBlockSpring_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Spring(block);
    if ((vehicle->vehicleFlags & kHitByEmp) || self->state != kSpringIn || vehicle->activeCounts[0] || self->stateTimeLeft > 0.0f)
        return;
    self->stateTimeLeft = self->goOutTime;
    self->state = kSpringGoesOut;
    Block_PlayAtBlock(self->vehicle, self, self->outSoundHandle);
    self->buttonReleased = 0;
}

// 0x8261F898
void vehicleBlockSpring_StopFire(VehicleBlock* block, Entity*, int32_t)
{
    Spring(block)->buttonReleased = 1;
}
