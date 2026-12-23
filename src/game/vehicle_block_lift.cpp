#include "game/vehicle_block_lift.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/entity_math.h"
#include "game/replay_saving.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_physics.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kSprings = 8;
constexpr int32_t kCounts = 3;
constexpr int32_t kResourceFuel = 2;
constexpr uint32_t kFilling = 0;
constexpr uint32_t kGoingDown = 1;
constexpr uint32_t kFull = 2;
constexpr uint32_t kFlat = 3;

// 0x820FEF30. A spring's strength, damping and friction, by how many air cushions share the vehicle, up to four.
constexpr float kCushionSprings[4][4] = {
    {30.0f, 4.5f, 8.0f, 1.0f},
    {15.0f, 2.25f, 4.0f, 1.0f},
    {10.0f, 1.5f, 2.5f, 1.0f},
    {7.5f, 1.1f, 2.0f, 1.0f},
};

VehicleBlockAircushion* Aircushion(VehicleBlock* block)
{
    return static_cast<VehicleBlockAircushion*>(block);
}

VehicleBlockBalloon* Balloon(VehicleBlock* block)
{
    return static_cast<VehicleBlockBalloon*>(block);
}

// How many of the vehicle's springs touch, for the cushion; vehicle+0xBE0.
int32_t* Count(Entity* vehicle, const VehicleBlockAircushion* self)
{
    return static_cast<uint32_t>(self->touchCountIndex) < kCounts ? &vehicle->vehicleParts.touchCounts[2 + self->touchCountIndex] : nullptr;
}

VehicleSpring* Springs(const VehicleSpringArray821159F4* springs)
{
    return springs ? static_cast<VehicleSpring*>(springs->springs.data) : nullptr;
}

int32_t SpringCount(const VehicleSpringArray821159F4* springs)
{
    return springs ? springs->springs.size : 0;
}

// Its springs that touched something, which are then cleared.
int32_t TakeTouching(const VehicleSpringArray821159F4* springs, const VehicleBlock* block)
{
    VehicleSpring* const all = Springs(springs);
    int32_t touching = 0;
    for (int32_t i = 0; i < SpringCount(springs); ++i)
    {
        if (all[i].block != block || !all[i].pushedEntity)
            continue;
        ++touching;
        all[i].pushedEntity = nullptr;
    }
    return touching;
}

void RunDown(float* time)
{
    if (*time != 0.0f)
        *time = std::fmax(*time - g_frameTime, 0.0f);
}
} // namespace

// 0x825FED50. The Xbox gives its own 1296 bytes.
void vehicleBlockAircushion_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockAircushion);
    sizes->paramsSize = sizeof(VehicleBlockAircushionParams);
}

// 0x825FED68
const ObjectClass* VehicleBlockAircushion_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockAircushion_InitClass>();
}

// 0x825FEDB0
void vehicleBlockAircushion_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockAircushion_GetSize;
    table->init = vehicleBlockAircushion_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockAircushion_HandleMessage;
    table->attachToVehicle = vehicleBlock_Slot5_wrapper;
    table->detachFromVehicle = vehicleBlock_Slot6;
    table->update = vehicleBlockAircushion_Update;
    table->secondUpdate = vehicleBlockAircushion_InitClass_callback_825FF2A8;
    table->addToPhysicsLists = vehicleBlockAircushion_InitClass_callback_825FF6F8;
    table->enterWorld = vehicleBlockAircushion_InitClass_callback_825FF240;
    table->leaveWorld = vehicleBlockAircushion_InitClass_callback_825FF688;
    table->addShapes = vehicleBlock_Slot11;
    table->onMerged = vehicleBlock_Slot13;
    table->onSplit = vehicleBlock_Slot14;
}

// 0x825FEE80
int32_t vehicleBlockAircushion_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kFirstRole = 22;
    auto* const self = static_cast<VehicleBlockAircushion*>(object);
    const auto* const params = static_cast<const VehicleBlockAircushionParams*>(created);
    self->soundSlot = -1;
    self->unk4D4 = params->unk3E0;
    self->fullLength = params->fullLength;
    self->springLength = 0.0f;
    self->goDownTime = params->goDownTime;
    self->fillTime = params->fillTime;
    self->fillState = kFlat;
    self->fillStateTimeLeft = 0.0f;
    self->onCompression = params->onCompression;
    self->onExtension = params->onExtension;
    self->springStrength = params->springStrength;
    self->unk4AC = params->unk3C8;
    self->springFriction = params->springFriction;
    self->touchCountIndex = -1;
    const uint8_t* const roles = Block_BoneRoles(self);
    for (int32_t i = 0; i < kSprings; ++i)
    {
        self->springBones[i] = roles ? roles[kFirstRole + i] : kNoBone;
        self->springLengths[i] = self->springLength;
    }
    return 1;
}

// 0x825FEF58
void vehicleBlockAircushion_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockAircushion*>(object);
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved && Block_HasSoundSlot(self, self->soundSlot))
        vehicleBlock_ReleaseSoundSlot(self, &self->soundSlot);
    vehicleBlock_HandleMessage(object, message);
}

// 0x825FF008
void vehicleBlockAircushion_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kRest = 0.5f;
    auto* const self = Aircushion(block);
    switch (self->fillState)
    {
    case kFilling:
        RunDown(&self->fillStateTimeLeft);
        self->springLength = Math_Remap(self->fillStateTimeLeft, 0.0f, self->fillTime, self->fullLength, 0.0f);
        if (self->fillStateTimeLeft <= 0.0f)
            self->fillState = kFull;
        break;
    case kGoingDown:
        RunDown(&self->fillStateTimeLeft);
        self->springLength = Math_Remap(self->fillStateTimeLeft, 0.0f, self->goDownTime, 0.0f, self->fullLength);
        if (self->fillStateTimeLeft <= 0.0f)
            self->fillState = kFlat;
        break;
    case kFull:
        if (!Common_util_82200AA0(vehicle))
        {
            self->fillStateTimeLeft = self->goDownTime;
            self->fillState = kGoingDown;
        }
        break;
    case kFlat:
        if (Common_util_82200AA0(vehicle))
        {
            self->fillStateTimeLeft = self->fillTime;
            self->fillState = kFilling;
        }
        break;
    default:
        break;
    }
    if (Block_HasSoundSlot(self, self->soundSlot))
        Common_util_82204B98(&Block_SoundSlot(self, self->soundSlot)->emitter, &self->transform.r[3]);
    for (int32_t i = 0; i < kSprings; ++i)
    {
        if (self->springBones[i] != kNoBone)
            Common_util_8222C388(self, static_cast<uint32_t>(self->springBones[i]),
                                 Vec4{0.0f, kRest - self->springLengths[i], 0.0f, 0.0f});
    }
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x825FF240
void vehicleBlockAircushion_InitClass_callback_825FF240(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world)
{
    auto* const self = Aircushion(block);
    std::fill(std::begin(self->springLengths), std::end(self->springLengths), self->fullLength);
    ++vehicle->hoverCushionCount;
    self->touchCountIndex = -1;
    for (int32_t i = 0; i < kCounts; ++i)
    {
        int32_t& count = vehicle->vehicleParts.touchCounts[2 + i];
        if (count == -1)
        {
            count = 0;
            self->touchCountIndex = i;
            break;
        }
    }
    vehicleBlock_Slot9(self, vehicle, world);
}

// 0x825FF2A8
void vehicleBlockAircushion_InitClass_callback_825FF2A8(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Aircushion(block);
    VehicleSpringArray821159F4* const springs = vehicle->vehicleParts.springs;
    VehicleSpring* const all = Springs(springs);
    const int32_t count = SpringCount(springs);
    if (vehicle->editorCount > 0 || vehicle->isPickedUp || vehicle->cutscene)
    {
        if (springs)
            springs->isEnabled = 0;
        TakeTouching(springs, self);
        if (int32_t* const touching = Count(vehicle, self))
            *touching = 0;
        Common_util_8260F5C8(self, vehicle, dt);
        return;
    }
    if (count > 0)
    {
        springs->isEnabled = 1;
        if (vehicle->rigidBody && HavokEntity_World(vehicle->rigidBody))
        {
            const int32_t cushions = std::clamp<int32_t>(vehicle->hoverCushionCount, 1, 4);
            const float* const row = kCushionSprings[cushions - 1];
            const float strength = row[0] * hkpRigidBody_getMass(HavokEntity_Motion(vehicle->rigidBody));
            const float friction = row[3] / static_cast<float>(kSprings * cushions);
            int32_t own = 0;
            for (int32_t i = 0; i < count && own < kSprings; ++i)
            {
                VehicleSpring& spring = all[i];
                if (spring.block != self)
                    continue;
                spring.strength = strength;
                spring.compressionDamping = row[1];
                spring.relaxationDamping = row[1];
                spring.friction = friction;
                self->springLengths[own++] = spring.length;
            }
        }
        if (self->fillState < kFlat)
        {
            for (int32_t i = 0; i < count; ++i)
            {
                if (all[i].block == self)
                    all[i].restLength = self->springLength;
            }
        }
    }
    const int32_t touched = TakeTouching(springs, self);
    if (int32_t* const touching = Count(vehicle, self))
        *touching = touched;
    Common_util_8260F5C8(self, vehicle, dt);
}

// 0x825FF688. The Xbox has the base's slot inlined after its own steps.
void vehicleBlockAircushion_InitClass_callback_825FF688(VehicleBlock* block, Entity* vehicle,
                                                        GameWorld* world)
{
    auto* const self = Aircushion(block);
    --vehicle->hoverCushionCount;
    if (int32_t* const touching = Count(vehicle, self))
        *touching = -1;
    self->touchCountIndex = -1;
    vehicleBlock_Slot10(self, vehicle, world);
}

// 0x825FF6F8
void vehicleBlockAircushion_InitClass_callback_825FF6F8(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    constexpr uint16_t kSpringPoint = 37;
    constexpr float kCompression = 4.5f;
    constexpr float kRelaxation = 8.0f;
    auto* const self = Aircushion(block);
    if (auto* const id = static_cast<int32_t*>(InlineArray_Push(&lists->aircushionIds)))
        *id = self->id;
    self->springDirection = Scale(kBlockTurnYAxes[self->turn], -1.0f);
    const EntityAudioPoint10* point = Block_FindPoint(self, kSpringPoint);
    for (int32_t i = 0; i < kSprings && point; ++i, point = Block_FindNextPoint(self, point))
    {
        auto* const entry = static_cast<VehicleSpringEntry*>(InlineArray_Push(&lists->springs));
        if (!entry)
            continue;
        entry->block = self;
        entry->position = TransformPoint(Block_PointPosition(point), self->localTransform);
        entry->direction = self->springDirection;
        entry->length = self->springLength;
        entry->strength = self->springStrength;
        entry->compressionDamping = kCompression;
        entry->relaxationDamping = kRelaxation;
        entry->unk40 = self->onCompression != 0;
        entry->unk44 = self->onExtension != 0;
        entry->unk48 = self->springFriction;
    }
}

// 0x82600F80. The Xbox gives its own 1632 bytes.
void vehicleBlockBalloon_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockBalloon);
    sizes->paramsSize = sizeof(VehicleBlockBalloonParams);
}

// 0x82600F98
const ObjectClass* VehicleBlockBalloon_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockBalloon_InitClass>();
}

// 0x82600FE0
void vehicleBlockBalloon_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockBalloon_GetSize;
    table->init = vehicleBlockBalloon_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockBalloon_HandleMessage;
    table->attachToVehicle = vehicleBlockBalloon_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockBalloon_DetachFromVehicle;
    table->update = vehicleBlockBalloon_Update;
    table->onSplit = vehicleBlock_Slot14_wrapper_826023D8;
    table->fire = vehicleBlockBalloon_InitClass_callback_826023E8;
    table->stopFire = ObjectClass_DoNothing;
    table->canFire = vehicleBlockHorn_Slot24;
    table->secondUpdate = vehicleBlockBalloon_InitClass_callback_82602038;
    table->addToPhysicsLists = vehicleBlockBalloon_callback_8261B050<VehicleBlockBalloon>;
    table->addShapes = vehicleBlockBalloon_InitClass_callback_82602328;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->fillNetPair = vehicleBlockBalloon_callback<VehicleBlockBalloon>;
    table->takeNetPair = vehicleBlockBalloon_callback_82614DC0<VehicleBlockBalloon>;
}

// 0x826010D0
int32_t vehicleBlockBalloon_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kRoleBalloon = 87;
    auto* const self = static_cast<VehicleBlockBalloon*>(object);
    const auto* const params = static_cast<const VehicleBlockBalloonParams*>(created);
    self->unk480 = kNowhere;
    self->switchState = 0;
    self->lift = params->lift;
    self->fillRate = 1.0f / params->fillTime;
    self->emptyRate = 1.0f / params->emptyTime;
    self->changeRate = 0.0f;
    self->fullness = 0.0f;
    self->fuel = params->fuel;
    std::memcpy(&self->wingEntry, params->wingEntry, offsetof(VehicleWingEntry, block));
    const uint8_t* const roles = Block_BoneRoles(self);
    self->balloonBone = roles ? roles[kRoleBalloon] : kNoBone;
    self->fillSoundHandle = nullptr;
    self->emptySoundHandle = nullptr;
    self->fullSoundHandle = nullptr;
    self->stayFullSoundHandle = nullptr;
    std::memcpy(self->sounds, params->sounds, sizeof(self->sounds));
    self->endEmptyRate = 0.0f;
    self->isEdited = 0;
    return 1;
}

// 0x826011E0
void vehicleBlockBalloon_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockBalloon*>(object);
    const int32_t type = *static_cast<const int32_t*>(message);
    bool quiet = type == kVehicleMsgVehicleRemoved;
    if (type == kObjMsgBanjoVehicleBlockBeingEditedChange)
    {
        self->isEdited = static_cast<const VehicleMessageInt*>(message)->unk04;
        quiet = self->isEdited != 0;
    }
    if (quiet)
        vehicleBlockBalloon_shared(self);
    vehicleBlock_HandleMessage(object, message);
}

// 0x82601250
int32_t vehicleBlockBalloon_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                            int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0xA51007;
    auto* const self = Balloon(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    vehicle->thirdCapacity += self->fuel;
    vehicle->resourcesLeft[kResourceFuel] = std::fmin(vehicle->resourcesLeft[kResourceFuel] + self->fuel, vehicle->thirdCapacity);
    ++vehicle->balloonCount;
    self->fillSoundHandle = Block_MakeSound(vehicle, self->sounds[0], vehicleBlockBalloon_SetVolumeSlider);
    self->emptySoundHandle = Block_MakeSound(vehicle, self->sounds[1], vehicleBlockBalloon_SetDeflateSliders);
    self->fullSoundHandle = Block_MakeSound(vehicle, self->sounds[2], MultiRef_callback_825F9878);
    self->stayFullSoundHandle = Block_MakeSound(vehicle, self->sounds[3], MultiRef_callback_825F9878);
    return 1;
}

// 0x82601378
void vehicleBlockBalloon_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Balloon(block);
    vehicleBlockBalloon_shared(self);
    vehicle->thirdCapacity -= self->fuel;
    Vehicle_ConsumeResource(vehicle, kResourceFuel, self->fuel);
    --vehicle->balloonCount;
    Block_DropSound(vehicle, self, self->fillSoundHandle);
    Block_DropSound(vehicle, self, self->emptySoundHandle);
    Block_DropSound(vehicle, self, self->fullSoundHandle);
    Block_DropSound(vehicle, self, self->stayFullSoundHandle);
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x82601450
void vehicleBlockBalloon_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kTooHigh = 1000.0f;
    constexpr float kPerMetre = -0.00125f;
    constexpr float kNearlyEmpty = 0.33333334f;
    constexpr float kEndRate = 3.0f;
    constexpr float kLeastScale = 0.1f;
    constexpr float kMoreScale = 0.89999998f;
    constexpr float kQuarterTurn = 1.5707964f;
    auto* const self = Balloon(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    Block_TakeNetPair(self, vehicle);
    if (self->switchState && ((vehicle->vehicleFlags & 1) || !Common_util_825DC4F0(vehicle)))
        self->switchState = 0;
    vehicle->isLiftShareStale = 1;

    const Vec4 turn = kBlockTurns[self->turn];
    const auto onBlock = [&](const Vec4& way) { return InverseRotate(turn, InverseRotate(vehicle->rotation, way)); };
    const Vec4 lift = self->isEdited ? kNowhere : Scale(g_axisY, self->fullness * self->lift);
    const Vec4 at = self->localTransform.r[3];
    const float thin = std::clamp((self->transform.r[3].y - kTooHigh) * kPerMetre, 0.0f, 1.0f);
    const Vec4 asked = Scale(onBlock(lift), thin);
    self->liftShare = vehicleBlockBalloon_util(vehicle, self->id, &self->unk480, &asked, &turn, &at, 1, 1, 0.0f, 1,
                                            &self->forcePoint, &self->pointForce, &self->bodyForce, &self->torque);

    const auto stop = [&](Entity_1390_Handle* sound) { Block_StopSound(self->vehicle, self, sound); };
    const auto play = [&](Entity_1390_Handle* sound, bool now) {
        if (sound)
            Common_util_825F9708(vehicle, self, sound, now, &vehicle->position);
    };
    if (!self->isEdited && self->switchState)
    {
        self->endEmptyRate = 0.0f;
        if (self->fullness < 1.0f)
        {
            self->fullness += self->fillRate * dt;
            self->changeRate = 0.0f;
            if (self->fullness >= 1.0f)
            {
                self->fullness = 1.0f;
                stop(self->fullSoundHandle);
                play(self->fullSoundHandle, true);
            }
            else
            {
                stop(self->emptySoundHandle);
                play(self->fillSoundHandle, false);
            }
        }
        else if (!self->fullSoundHandle || !Common_util_821D15A0(vehicle, self, self->fullSoundHandle))
        {
            play(self->stayFullSoundHandle, true);
        }
    }
    else if (!self->isEdited && self->fullness > 0.0f)
    {
        const float change = -(self->emptyRate * dt);
        self->changeRate = -self->emptyRate;
        self->fullness += change;
        self->endEmptyRate = change < 0.0f && self->fullness < kNearlyEmpty
                           ? std::clamp(self->endEmptyRate - change * kEndRate, 0.0f, 1.0f)
                           : 0.0f;
        if (self->fullness > 0.0f)
        {
            stop(self->fillSoundHandle);
            play(self->emptySoundHandle, false);
        }
        else
        {
            self->fullness = 0.0f;
            stop(self->emptySoundHandle);
        }
    }
    if (!Common_util_8223EBF0(vehicle, 2))
        self->liftShare = 0.0f;
    if (self->balloonBone == kNoBone)
        return;
    float scale = 1.0f;
    float angles[3] = {0.0f, 0.0f, 0.0f};
    if (!self->isEdited)
    {
        scale = self->fullness * kMoreScale + kLeastScale;
        Vector3_ToPitchYaw(&angles[0], &angles[1], onBlock(kAxisY));
        angles[0] += kQuarterTurn;
    }
    vehicleBlockAccessory_util(self, static_cast<uint32_t>(self->balloonBone), Vec4{scale, scale, scale, 0.0f},
                               Quat_Normalize(Quat_FromEuler(angles)));
}

// 0x82602038. The balloons together never lift faster than they need to for the vehicle to rise at the limit.
void vehicleBlockBalloon_InitClass_callback_82602038(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kMostRise = 4.0f;
    auto* const self = Balloon(block);
    void* const body = vehicle->rigidBody;
    if (!body)
    {
        Common_util_8260F5C8(self, vehicle, dt);
        return;
    }
    const float here = Length3(self->pointForce);
    const float whole = Length3(self->bodyForce);
    if (vehicle->isLiftShareStale)
    {
        const float speed = HavokRigidBody_LinearVelocity(body).y;
        const float gravity = HavokWorld_Gravity(HavokEntity_World(body)).y;
        const float share =
            hkpRigidBody_getMass(HavokEntity_Motion(body)) / static_cast<float>(vehicle->balloonCount);
        const float needed = share * ((kMostRise - speed) / dt - gravity);
        float part = 0.0f;
        if (needed > 0.0f)
            part = needed >= whole + here ? 1.0f : needed / (whole + here);
        vehicle->liftShare = part;
        vehicle->isLiftShareStale = 0;
    }
    const float part = vehicle->liftShare;
    if (part > 0.0f)
    {
        if (here > 0.0f)
        {
            const Vec4 force = Scale(kAxisY, here * part);
            const Vec4 at = self->transform.r[3];
            hkpEntity_Activate(body);
            HavokMotion_Vf21(HavokEntity_Motion(body), dt, &force, &at);
        }
        if (whole > 0.0f)
        {
            const Vec4 force = Scale(kAxisY, whole * part);
            Common_util_82256130(body, dt, &force);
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

// 0x82602328
void vehicleBlockBalloon_InitClass_callback_82602328(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Balloon(block);
    vehicleBlock_Slot11(self, vehicle);
    const Vec4& at = self->localTransform.r[3];
    self->wingEntry.position[0] = at.x;
    self->wingEntry.position[1] = at.y;
    self->wingEntry.position[2] = at.z;
    self->wingEntry.direction[0] = 0.0f;
    self->wingEntry.direction[1] = 0.0f;
    self->wingEntry.direction[2] = 1.0f;
    self->wingEntry.block = self;
    self->wingEntry.unk2C = self->lift;
}

// 0x826023D8
void vehicleBlock_Slot14_wrapper_826023D8(VehicleBlock* block, Entity* vehicle)
{
    Balloon(block)->switchState = 0;
    vehicleBlock_Slot14(block, vehicle);
}

// 0x826023E8
void vehicleBlockBalloon_InitClass_callback_826023E8(VehicleBlock* block, Entity* vehicle, int32_t)
{
    constexpr uint32_t kSwitchedOn = 0x20;
    constexpr uint32_t kSwitchedOff = 0x40;
    auto* const self = Balloon(block);
    if (vehicle->vehicleFlags & 1)
        return;
    self->switchState = self->switchState == 0;
    vehicleBlockStickyBall_util_824DCA88(Common_util_82261A88(), self->vehicle,
                                         self->switchState ? kSwitchedOn : kSwitchedOff);
}

// 0x82602470
void vehicleBlockBalloon_SetVolumeSlider(Entity_1390_Handle* handle, int32_t, VehicleBlock* block,
                                         Vec4* position)
{
    const Entity* const vehicle = block->vehicle;
    Block_SetSlider(vehicle, block, handle, "balloon_volume",
                    Math_Remap(Balloon(block)->fullness, 0.0f, 1.0f, 0.0f, 100.0f));
    *position = vehicle->position;
}

// 0x826024F8
void vehicleBlockBalloon_SetDeflateSliders(Entity_1390_Handle* handle, int32_t, VehicleBlock* block,
                                           Vec4* position)
{
    constexpr float kSlowest = -0.050000001f;
    constexpr float kFastest = -0.25f;
    const auto* const self = Balloon(block);
    const Entity* const vehicle = self->vehicle;
    const float speed = Math_Remap(self->changeRate, kSlowest, kFastest, 0.0f, 100.0f);
    const float end = Math_Remap(self->endEmptyRate, 0.0f, 1.0f, 0.0f, 100.0f);
    Block_SetSlider(vehicle, block, handle, "balloon_deflate_speed", std::fmax(speed, end));
    Block_SetSlider(vehicle, block, handle, "balloon_volume", Math_Remap(self->fullness, 0.0f, 1.0f, 0.0f, 100.0f));
    Block_SetSlider(vehicle, block, handle, "editing_duck", vehicle->editingDuck);
    *position = vehicle->position;
}

// 0x82602620
void vehicleBlockBalloon_shared(VehicleBlockBalloon* block)
{
    for (Entity_1390_Handle* const sound : {block->fillSoundHandle, block->emptySoundHandle, block->fullSoundHandle, block->stayFullSoundHandle})
        Block_StopSound(block->vehicle, block, sound);
}
