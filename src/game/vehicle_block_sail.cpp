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

// Pushes the body the force's way, less the nearer the vehicle is to its wings' top speed.
void PushBelowTopSpeed(const Entity* vehicle, void* body, const Vec4& force, float dt)
{
    const float size = Length3(force);
    if (size <= 0.0f)
        return;
    const Vec4 direction = Scale(force, 1.0f / size);
    const float part = Common_util_8224A180(body, &direction, 0.0f, vehicle->driveSummary.wingTopSpeed);
    if (part <= 0.0f)
        return;
    const Vec4 push = Scale(force, part);
    Common_util_82256130(body, dt, &push);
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
        const auto* const end = InlineArray_End<Entity_630>(vehicle->waterContacts);
        for (const auto* record = InlineArray_Begin<Entity_630>(vehicle->waterContacts); record < end; ++record)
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
        VehicleBlockSail_util(self->pushSoundHandle, self, volume);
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
        table->attachToVehicle = VehicleBlockSail_Slot5;
        table->detachFromVehicle = VehicleBlockSail_Slot6;
        table->update = VehicleBlockSail_Slot7;
        table->secondUpdate = VehicleBlockSail_Slot8;
        table->addShapes = VehicleBlockSail_Slot11;
        table->addToPhysicsLists = vehicleBlockBalloon_callback_8261B050<VehicleBlockSail>;
    }>();
}

// 0x8261A318
int32_t VehicleBlockSail_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kRoles[kVanes] = {79, 80, 81, 72};
    auto* const self = static_cast<VehicleBlockSail*>(object);
    const auto* const params = static_cast<const VehicleBlockSailParams*>(created);
    self->localDirection = kAxisZ;
    self->unk480 = kNowhere;
    self->fullPush = params->fullPush;
    self->fuel = params->fuel;
    std::memcpy(&self->wingEntry, params->wingEntry, offsetof(VehicleWingEntry, block));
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
        VehicleBlockSail_shared(self, self->vehicle);
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261A4E8
int32_t VehicleBlockSail_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x41003;
    auto* const self = Sail(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    vehicle->thirdCapacity += self->fuel;
    vehicle->resourcesLeft[kResourceFuel] = std::fmin(vehicle->resourcesLeft[kResourceFuel] + self->fuel, vehicle->thirdCapacity);
    ++vehicle->sailCount;
    self->pushSoundHandle = Block_MakeSound(vehicle, self->pushSound, MultiRef_callback_825F9878);
    self->secondPushSoundHandle = Block_MakeSound(vehicle, self->secondPushSound, MultiRef_callback_825F9878);
    self->servoSoundHandle = Block_MakeSound(vehicle, self->servoSound, VehicleBlockSail_UpdateServoYawProp);
    return 1;
}

// 0x8261A5E8
void VehicleBlockSail_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Sail(block);
    VehicleBlockSail_shared(self, vehicle);
    vehicle->thirdCapacity -= self->fuel;
    Vehicle_ConsumeResource(vehicle, kResourceFuel, self->fuel);
    --vehicle->sailCount;
    Block_DropSound(vehicle, self, self->pushSoundHandle);
    Block_DropSound(vehicle, self, self->secondPushSoundHandle);
    Block_DropSound(vehicle, self, self->servoSoundHandle);
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x8261A6A0. The Xbox too steps the base twice.
void VehicleBlockSail_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kFullAngle = 1.303761f;
    constexpr float kKept = 0.875f;
    constexpr float kFastServo = 0.25f;
    auto* const self = Sail(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    vehicleBlock_Slot7(self, vehicle, dt);

    Vec4 direction;
    VehicleBlockSail_GetClass_callback_helper(self, &direction);
    const Vec4 asked = Scale(direction, self->fullPush);
    const Vec4 turn = kBlockTurns[self->turn];
    const Vec4 at = self->localTransform.r[3];
    self->pushShare = vehicleBlockBalloon_util(vehicle, self->id, &self->unk480, &asked, &turn, &at, 0, 1, 0.0f, 1,
                                            &self->forcePoint, &self->pointForce, &self->bodyForce, &self->torque);
    if (!Common_util_8223EBF0(vehicle, 2))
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
        Common_util_82211AD0(self, static_cast<uint32_t>(self->vaneBones[i]), kAxisX, self->vaneAngles[i]);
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

    if (Common_util_821D15A0(vehicle, self, self->pushSoundHandle))
        SetVolume(self, vehicle);
}

// 0x8261AAE0
void VehicleBlockSail_Slot8(VehicleBlock* block, Entity* vehicle, float dt)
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
                HavokMotion_Vf21(HavokEntity_Motion(body), dt, &force, &self->forcePoint);
            }
            if (Length3(self->bodyForce) > 0.0f)
            {
                const Vec4 force = Scale(self->bodyForce, share);
                Common_util_82256130(body, dt, &force);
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
            Common_util_82967110(HavokEntity_Motion(body), Common_util_8295F158(HavokEntity_World(body)), &transform);
            Vec4 torque;
            hkVector4_setRotatedDir(&torque, &transform, &self->torque);
            Common_util_82257300(body, dt, &torque);
        }
    }
    Common_util_8260F5C8(self, vehicle, dt);
}

// 0x8261AEE0
void VehicleBlockSail_Slot11(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Sail(block);
    vehicleBlock_Slot11(self, vehicle);
    const Vec4& at = self->localTransform.r[3];
    self->wingEntry.position[0] = at.x;
    self->wingEntry.position[1] = at.y;
    self->wingEntry.position[2] = at.z;
    const Vec4 way = Quat_Rotate(kBlockTurns[self->turn], kAxisZ);
    self->wingEntry.direction[0] = way.x;
    self->wingEntry.direction[1] = way.y;
    self->wingEntry.direction[2] = way.z;
    self->wingEntry.block = self;
    self->wingEntry.unk2C = self->fullPush;
}

// 0x8261B090
int32_t VehicleBlockSail_GetClass_callback_helper(VehicleBlockSail* block, Vec4* direction)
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
void VehicleBlockSail_shared(VehicleBlockSail* block, Entity* vehicle)
{
    Block_StopSound(vehicle, block, block->pushSoundHandle);
    Block_StopSound(vehicle, block, block->secondPushSoundHandle);
    Block_StopSound(vehicle, block, block->servoSoundHandle);
}

// 0x8261B280
void VehicleBlockSail_UpdateServoYawProp(Entity_1390_Handle* handle, int32_t, VehicleBlock* block,
                                         Vec4* position)
{
    constexpr float kFastest = 2.0f;
    const Entity* const vehicle = block->vehicle;
    Block_SetSlider(vehicle, block, handle, "servo_yaw",
                    Math_Remap(Sail(block)->vaneSpeed, kSlowServo, kFastest, 0.0f, 100.0f));
    *position = vehicle->position;
}
