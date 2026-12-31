#include "game/vehicle_block_sail.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/entity_math.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_core.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kVanes = 4;
constexpr int32_t kResourceFuel = 2;
constexpr float kServoRate = 0.75f; // how much of the way left a second, and the seconds between two setting off
constexpr float kSlowServo = 0.15000001f;

VehicleBlockSail* Sail(VehicleBlock* block)
{
    return static_cast<VehicleBlockSail*>(block);
}

// Pushes the body the force's way, less the nearer the vehicle is to its thrusters' top speed.
void PushBelowTopSpeed(const Entity* vehicle, void* body, const Vec4& force, float dt)
{
    const float size = Length3(force);
    if (size <= 0.0f)
        return;
    const Vec4 direction = Scale(force, 1.0f / size);
    const float part = RigidBody_GetTopSpeedFade(body, &direction, 0.0f, vehicle->driveSummary.thrusterTopSpeed);
    if (part <= 0.0f)
        return;
    const Vec4 push = Scale(force, part);
    HavokRigidBody_ApplyForce(body, dt, &push);
}

// Its loudness: whole out of the water, else the part of its points that is.
void SetVolume(VehicleBlockSail* self, const Entity* vehicle)
{
    constexpr uint8_t kSomeInWater = 1;
    constexpr uint16_t kInWater = 1;
    constexpr float kLeast = 0.01f;
    float volume = 1.0f;
    if (vehicle->probeIdFlags[static_cast<uint8_t>(self->id)] & kSomeInWater)
    {
        int32_t points = 0;
        int32_t wet = 0;
        const auto* const end = InlineArray_End<WaterContact>(vehicle->waterContacts);
        for (const auto* record = InlineArray_Begin<WaterContact>(vehicle->waterContacts); record < end; ++record)
        {
            if (static_cast<int16_t>(record->blockId) != self->id)
                continue;
            ++points;
            if (record->flags & kInWater)
                ++wet;
        }
        if (points <= 0)
            return;
        volume = std::clamp(1.0f - static_cast<float>(wet) / static_cast<float>(points), kLeast, 1.0f);
    }
    if (self->pushSoundHandle && vehicle->blockSounds)
        BlockSoundHandle_SetVolume(self->pushSoundHandle, self, volume);
}
} // namespace

// 0x8261A250. The Xbox gives its own 1616 bytes.
void VehicleBlockSail_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSail);
    sizes->paramsSize = sizeof(VehicleBlockSailParams);
}

// 0x8261A268
const ObjectClass* VehicleBlockSail_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockSail_GetSize;
        table->init = VehicleBlockSail_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = VehicleBlockSail_HandleMessage;
        table->attachToVehicle = VehicleBlockSail_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockSail_DetachFromVehicle;
        table->update = VehicleBlockSail_Update;
        table->secondUpdate = VehicleBlockSail_SecondUpdate;
        table->addShapes = VehicleBlockSail_AddShapes;
        table->addToPhysicsLists = vehicleBlock_AddThrusterToPhysicsLists<VehicleBlockSail>;
    }>();
}

// 0x8261A318
int32_t VehicleBlockSail_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kRoles[kVanes] = {79, 80, 81, 72};
    auto* const self = static_cast<VehicleBlockSail*>(object);
    const auto* const params = static_cast<const VehicleBlockSailParams*>(created);
    self->localDirection = kAxisZ;
    self->forceOffset = kNowhere;
    self->fullPush = params->fullPush;
    self->fuel = params->fuel;
    std::memcpy(&self->thrusterEntry, params->thrusterEntry, offsetof(VehicleThrusterEntry, block));
    const uint8_t* const roles = Block_BoneRoles(self);
    for (int32_t i = 0; i < kVanes; ++i)
    {
        self->vaneBones[i] = roles ? roles[kRoles[i]] : kNoBone;
        self->vaneDirections[i] = 0.0f;
        self->vaneDelays[i] = static_cast<float>(i) * kServoRate;
        self->vaneAngles[i] = 0.0f;
    }
    self->pushSoundHandle = nullptr;
    self->pushSound = params->sounds[0];
    self->secondPushSoundHandle = nullptr;
    self->secondPushSound = params->sounds[1];
    self->servoSoundHandle = nullptr;
    self->servoSound = params->sounds[2];
    return 1;
}

// 0x8261A490
void VehicleBlockSail_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockSail*>(object);
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved)
        VehicleBlockSail_StopSounds(self, self->vehicle);
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261A4E8
int32_t VehicleBlockSail_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x41003;
    auto* const self = Sail(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    vehicle->thirdCapacity += self->fuel;
    vehicle->resourcesLeft[kResourceFuel] = std::fmin(vehicle->resourcesLeft[kResourceFuel] + self->fuel, vehicle->thirdCapacity);
    ++vehicle->sailCount;
    self->pushSoundHandle = Block_MakeSound(vehicle, self->pushSound, vehicleBlock_PlaceSoundAtVehicle);
    self->secondPushSoundHandle = Block_MakeSound(vehicle, self->secondPushSound, vehicleBlock_PlaceSoundAtVehicle);
    self->servoSoundHandle = Block_MakeSound(vehicle, self->servoSound, VehicleBlockSail_UpdateServoYawProp);
    return 1;
}

// 0x8261A5E8
void VehicleBlockSail_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Sail(block);
    VehicleBlockSail_StopSounds(self, vehicle);
    vehicle->thirdCapacity -= self->fuel;
    Vehicle_ConsumeResource(vehicle, kResourceFuel, self->fuel);
    --vehicle->sailCount;
    Block_DropSound(vehicle, self, self->pushSoundHandle);
    Block_DropSound(vehicle, self, self->secondPushSoundHandle);
    Block_DropSound(vehicle, self, self->servoSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8261A6A0. The Xbox too steps the base twice.
void VehicleBlockSail_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kFullAngle = 1.303761f;
    constexpr float kKept = 0.875f;
    constexpr float kFastServo = 0.25f;
    auto* const self = Sail(block);
    vehicleBlock_Update(self, vehicle, dt);
    vehicleBlock_Update(self, vehicle, dt);

    Vec4 direction;
    VehicleBlockSail_GetPushDirection(self, &direction);
    const Vec4 asked = Scale(direction, self->fullPush);
    const Vec4 turn = kBlockTurns[self->turn];
    const Vec4 at = self->localTransform.r[3];
    self->pushShare = Vehicle_RequestBlockForce(vehicle, self->id, &self->forceOffset, &asked, &turn, &at, 0, 1, 0.0f, 1,
                                            &self->forcePoint, &self->pointForce, &self->bodyForce, &self->torque);
    if (!Vehicle_CountRiders(vehicle, 2))
        self->pushShare = 0.0f;

    const float target = self->pushShare * kFullAngle;
    float turned = 0.0f;
    for (int32_t i = 0; i < kVanes; ++i)
    {
        if (self->vaneBones[i] == kNoBone)
            continue;
        const float left = target - self->vaneAngles[i];
        if (self->vaneDirections[i] * left <= 0.0f)
        {
            self->vaneDirections[i] = left;
            self->vaneDelays[i] = static_cast<float>(i) * kServoRate;
        }
        else if (self->vaneDelays[i] > 0.0f)
        {
            self->vaneDelays[i] -= dt;
        }
        else
        {
            const float step = dt * kServoRate * left;
            self->vaneAngles[i] += step;
            turned += std::fabs(step);
        }
        vehicleBlock_TurnBone(self, static_cast<uint32_t>(self->vaneBones[i]), kAxisX, self->vaneAngles[i]);
    }
    if (dt > 0.0f)
        turned /= dt;
    const float kept = Frame_KeepOver(kKept, dt);
    self->vaneSpeed = self->vaneSpeed * kept + turned * (1.0f - kept);

    if (self->pushShare == 0.0f)
    {
        Block_StopSound(vehicle, self, self->pushSoundHandle);
        Block_StopSound(vehicle, self, self->secondPushSoundHandle);
    }
    else
    {
        Block_PlayAtVehicle(vehicle, self, self->pushSoundHandle);
        Block_PlayAtVehicle(vehicle, self, self->secondPushSoundHandle);
    }
    if (self->vaneSpeed > kFastServo)
        Block_PlayAtVehicle(vehicle, self, self->servoSoundHandle);
    else if (self->vaneSpeed < kSlowServo)
        Block_StopSound(vehicle, self, self->servoSoundHandle);

    if (Vehicle_IsBlockSoundPlaying(vehicle, self, self->pushSoundHandle))
        SetVolume(self, vehicle);
}

// 0x8261AAE0
void VehicleBlockSail_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kWeightShare = 0.25f;
    auto* const self = Sail(block);
    if (void* const body = vehicle->rigidBody)
    {
        if (self->pushesVertically)
        {
            const float weight = Length3(HavokWorld_Gravity(HavokEntity_World(body))) *
                                 hkpRigidBody_getMass(HavokEntity_Motion(body)) * kWeightShare;
            const float share = std::fmin(weight, self->fullPush) / self->fullPush;
            if (Length3(self->pointForce) > 0.0f)
            {
                const Vec4 force = Scale(self->pointForce, share);
                hkpEntity_Activate(body);
                HavokMotion_ApplyPointForce(HavokEntity_Motion(body), dt, &force, &self->forcePoint);
            }
            if (Length3(self->bodyForce) > 0.0f)
            {
                const Vec4 force = Scale(self->bodyForce, share);
                HavokRigidBody_ApplyForce(body, dt, &force);
            }
        }
        else
        {
            PushBelowTopSpeed(vehicle, body, self->pointForce, dt);
            PushBelowTopSpeed(vehicle, body, self->bodyForce, dt);
        }
        if (Length3(self->torque) > 0.0f)
        {
            Matrix44 transform;
            hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
            Vec4 torque;
            hkVector4_setRotatedDir(&torque, &transform, &self->torque);
            HavokRigidBody_ApplyTorque(body, dt, &torque);
        }
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x8261AEE0
void VehicleBlockSail_AddShapes(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Sail(block);
    vehicleBlock_AddShapes(self, vehicle);
    const Vec4& at = self->localTransform.r[3];
    self->thrusterEntry.position[0] = at.x;
    self->thrusterEntry.position[1] = at.y;
    self->thrusterEntry.position[2] = at.z;
    const Vec4 way = Quat_Rotate(kBlockTurns[self->turn], kAxisZ);
    self->thrusterEntry.direction[0] = way.x;
    self->thrusterEntry.direction[1] = way.y;
    self->thrusterEntry.direction[2] = way.z;
    self->thrusterEntry.block = self;
    self->thrusterEntry.strength = self->fullPush;
}

// 0x8261B090
int32_t VehicleBlockSail_GetPushDirection(VehicleBlockSail* block, Vec4* direction)
{
    constexpr float kStraight = 0.99000001f;
    block->pushesVertically = 0;
    *direction = block->localDirection;
    const Vec4 way = Quat_Rotate(kBlockTurns[block->turn], block->localDirection);
    if (way.z < -kStraight)
    {
        *direction = Scale(*direction, -1.0f);
        return 0;
    }
    if (std::fabs(way.y) > kStraight)
        block->pushesVertically = 1;
    return 1;
}

// 0x8261B1E8
void VehicleBlockSail_StopSounds(VehicleBlockSail* block, Entity* vehicle)
{
    Block_StopSound(vehicle, block, block->pushSoundHandle);
    Block_StopSound(vehicle, block, block->secondPushSoundHandle);
    Block_StopSound(vehicle, block, block->servoSoundHandle);
}

// 0x8261B280
void VehicleBlockSail_UpdateServoYawProp(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                         Vec4* position)
{
    constexpr float kFastest = 2.0f;
    const Entity* const vehicle = block->vehicle;
    Block_SetSlider(vehicle, block, handle, "servo_yaw",
                    Math_Remap(Sail(block)->vaneSpeed, kSlowServo, kFastest, 0.0f, 100.0f));
    *position = vehicle->position;
}
