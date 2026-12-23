#include "game/vehicle_block_seats.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "core/array.h"
#include "core/inline_array.h"
#include "game/game_main.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/net_linked_object.h"
#include "game/profiles.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kNoSlot = -1;
constexpr int32_t kNoValue = -1;
constexpr int32_t kOnState = 1;
constexpr int32_t kOffState = 3;
constexpr uint8_t kEmptyValue = 20;    // a seat's model value set while nobody's in it
constexpr uint8_t kRechargeValue = 1;  // an ejector seat's, how far it has recharged

VehicleBlockSeat* Seat(VehicleBlock* block)
{
    return static_cast<VehicleBlockSeat*>(block);
}

VehicleBlockEjectorSeat* Ejector(VehicleBlock* block)
{
    return static_cast<VehicleBlockEjectorSeat*>(block);
}

int32_t RiderCount(const VehicleBlock* block)
{
    return (block->firstRider != nullptr) + (block->secondRider != nullptr) + (block->thirdRider != nullptr);
}

void ReleaseSlot(VehicleBlock* block, int32_t* slot)
{
    if (Block_HasSoundSlot(block, *slot))
        vehicleBlock_ReleaseSoundSlot(block, slot);
}

// Plays the cue at the block in the seat's own slot, in place of what it had.
void PlaySeatSound(VehicleBlockSeat* self, const uint32_t* cue)
{
    const Vec4 position = self->transform.r[3];
    ReleaseSlot(self, &self->soundSlot);
    vehicleBlock_PlaySoundInSlot(self, cue, &position, 0, &self->soundSlot);
}

void MoveSound(const VehicleBlockSeat* self, int32_t slot)
{
    if (!Block_HasSoundSlot(self, slot))
        return;
    const Vec4 position = self->transform.r[3];
    Common_util_82204B98(&Block_SoundSlot(self, slot)->emitter, &position);
}

// Counts the seat's time down; true as it runs out.
bool TimeUp(VehicleBlockSeat* self, const Entity* vehicle)
{
    if (self->timeLeft == 0.0f)
        return false;
    self->timeLeft = std::fmax(self->timeLeft - vehicle->frameTime, 0.0f);
    return self->timeLeft == 0.0f;
}

// The player in the vehicle's first part of kind 2, or null.
const Profile* DriverPlayer(const Entity* vehicle)
{
    constexpr int32_t kDriver = 2;
    for (const Entity_1220* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->kind == kDriver)
            return part->block && part->block->firstRider ? part->block->firstRider->player : nullptr;
    }
    return nullptr;
}
} // namespace

// 0x8261B310. The Xbox gives its own 1232 bytes.
void vehicleBlockSeat_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSeat);
    sizes->paramsSize = sizeof(VehicleBlockSeatParams);
}

// 0x8261B328
const ObjectClass* VehicleBlockSeat_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockSeat_InitClass>();
}

// 0x8261B370
void vehicleBlockSeat_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockSeat_GetSize;
    table->init = vehicleBlockSeat_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockSeat_HandleMessage;
    table->attachToVehicle = vehicleBlockSeat_Slot5;
    table->detachFromVehicle = vehicleBlockSeat_Slot6;
    table->update = vehicleBlockSeat_Slot7;
    table->secondUpdate = vehicleBlockSeat_InitClass_callback_82242670;
    table->onMerged = vehicleBlockSeat_Slot13;
    table->onSplit = vehicleBlockSeat_Slot14;
    table->addShapes = vehicleBlockSeat_Slot11;
    table->removePhysics = vehicleBlock_Slot12;
    table->addToPhysicsLists = vehicleBlockSeat_Slot15;
}

// 0x8261B430
int32_t vehicleBlockSeat_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kBoneRole = 79;
    constexpr uint32_t kFlag = 0x20;
    auto* const self = static_cast<VehicleBlockSeat*>(object);
    const auto* const params = static_cast<const VehicleBlockSeatParams*>(created);
    const uint8_t* const roles = Block_BoneRoles(self);
    self->swingBone = roles ? roles[kBoneRole] : kNoBone;
    self->closesBackwards = 1;
    self->ejectCue = params->ejectCue;
    self->leaveCue = params->leaveCue;
    self->enterCue = params->enterCue;
    self->isEjecting = 0;
    self->ejectSoundPlays = 0;
    self->unk494 = params->unk3C4;
    self->ejectSoundTime = params->ejectSoundTime;
    self->timeLeft = 0.0f;
    self->isPassengerSeat = params->isPassengerSeat;
    if (!self->isPassengerSeat)
    {
        self->isDriverSeat = 1;
        self->secondPoint = nullptr;
        self->thirdPoint = nullptr;
    }
    if (params->unk3D0)
        self->flags |= kFlag;
    self->soundSlot = kNoSlot;
    self->ejectSoundSlot = kNoSlot;
    self->unk33C = params->unk3CC;
    for (uint8_t i = 0; i < std::size(params->modelValues); ++i)
        Common_util_8260FDC8(self, i, static_cast<uint8_t>(params->modelValues[i]));
    self->takenModelValue = params->takenModelValue;
    self->secondTakenModelValue = params->secondTakenModelValue;
    self->emptyModelValue = params->emptyModelValue;
    self->secondEmptyModelValue = params->secondEmptyModelValue;
    Common_util_8260FDC8(self, kEmptyValue, 1);
    if (self->isPassengerSeat)
        Common_util_821C95F8(self, 1);
    vehicleBlockSeat_util(self, 0);
    return 1;
}

// 0x821BFCE0. A collision never reaches the base.
void vehicleBlockSeat_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kBackState = 2;
    auto* const self = static_cast<VehicleBlockSeat*>(object);
    switch (*static_cast<const int32_t*>(message))
    {
    case kBlockMsgVehicleBlockCollision:
        return;
    case kBlockMsgEject:
        if (!self->ejectSoundPlays)
        {
            self->timeLeft = static_cast<const VehicleMessageFloat*>(message)->unk04;
            self->isEjecting = 1;
        }
        break;
    case kBlockMsgPreDriverEntering:
        if (self->animState != kBackState && self->animState != kOnState)
        {
            if (self->isPassengerSeat)
            {
                Common_util_821C95F8(self, 0);
                Block_ChangeState(self, kOnState, 1);
            }
            else if (!Block_StateLocked(self))
            {
                Block_StartState(self, kOnState);
            }
        }
        if (!RiderCount(self))
            PlaySeatSound(self, &self->enterCue);
        break;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261B618
int32_t vehicleBlockSeat_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x1003;
    auto* const self = Seat(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    const int32_t kind = Common_util_82617388(self);
    *static_cast<Entity_1220*>(InlineArray_Push(&vehicle->partList)) = Entity_1220{kind, self};
    return 1;
}

// 0x8261B668
void vehicleBlockSeat_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Seat(block);
    ReleaseSlot(self, &self->ejectSoundSlot);
    ReleaseSlot(self, &self->soundSlot);
    for (Entity_1220* part = vehicle->parts; part < vehicle->partsEnd; ++part)
    {
        if (part->block == self)
        {
            InlineArray_Remove(&vehicle->partList, part);
            break;
        }
    }
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x82242368. Its bone swings over 2 seconds while it's in a state with an animation.
void vehicleBlockSeat_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kSwing = 0.59341192f;
    auto* const self = Seat(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    if (self->swingBone != kNoBone && self->animState && self->animation)
    {
        const float turns = g_rawElapsedTime * 0.5f;
        const float phase = (turns - std::floor(turns)) * 6.2831855f;
        Common_util_82211AD0(self, static_cast<uint32_t>(self->swingBone), kAxisZ,
                             (Math_Sin_8221C130(phase) + 1.0f) * kSwing);
    }
    if (self->isEjecting || self->ejectSoundPlays)
        MoveSound(self, self->ejectSoundSlot);
    MoveSound(self, self->soundSlot);
    if (self->isEjecting)
    {
        if (TimeUp(self, vehicle))
        {
            if (self->firstRider)
                self->ejectsRider = 1;
            const Vec4 position = self->transform.r[3];
            vehicleBlock_PlaySoundInSlot(self, &self->ejectCue, &position, 0, &self->ejectSoundSlot);
            self->ejectSoundPlays = 1;
            self->timeLeft = self->ejectSoundTime;
            self->isEjecting = 0;
        }
    }
    else if (self->ejectSoundPlays && TimeUp(self, vehicle))
    {
        self->ejectSoundPlays = 0;
        ReleaseSlot(self, &self->ejectSoundSlot);
    }
}

// 0x82242670
void vehicleBlockSeat_InitClass_callback_82242670(VehicleBlock* block, Entity* vehicle, float dt)
{
    if (vehicle->editorCount <= 0)
        Common_util_8224C930(block, vehicle, nullptr, 1, 0, 0);
    Common_util_8260F5C8(block, vehicle, dt);
}

// 0x8261B738. The driver's gives its vehicle its way forward and down.
void vehicleBlockSeat_Slot11(VehicleBlock* block, Entity* vehicle)
{
    if (!Seat(block)->isPassengerSeat)
    {
        const Vec4 down = Scale(kBlockTurnYAxes[block->turn], -1.0f);
        vehicle->hasSeatAxes = 1;
        vehicle->seatAxisDown = down;
        vehicle->seatAxisZ = Vec3_Cross(kBlockTurnNegativeXAxes[block->turn], down);
    }
    vehicleBlock_Slot11(block, vehicle);
}

// 0x8261B830
void vehicleBlockSeat_Slot13(VehicleBlock* block, Entity* vehicle)
{
    if (!Seat(block)->isPassengerSeat && !RiderCount(block))
    {
        Common_util_8260FDC8(block, kEmptyValue, 0);
        vehicleBlockSeat_util(block, 1);
    }
    vehicleBlock_Slot13(block, vehicle);
}

// 0x8261B8C8
void vehicleBlockSeat_Slot14(VehicleBlock* block, Entity* vehicle)
{
    if (!Seat(block)->isPassengerSeat)
        entityStateDriveVehicle_util_8261BA20(block, 0);
    vehicleBlock_Slot14(block, vehicle);
}

// 0x8261B7E8
void vehicleBlockSeat_Slot15(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    if (Seat(block)->isPassengerSeat)
        return;
    lists->hasSeat = 1;
    lists->seatPlacement = block->localTransform;
}

// 0x8261BCC0
void vehicleBlockSeat_util(VehicleBlock* block, int32_t taken)
{
    const auto* const self = Seat(block);
    for (const int32_t value : {self->emptyModelValue, self->secondEmptyModelValue})
    {
        if (value != kNoValue)
            Common_util_8260FDC8(block, static_cast<uint8_t>(value), taken == 0);
    }
    for (const int32_t value : {self->takenModelValue, self->secondTakenModelValue})
    {
        if (value != kNoValue)
            Common_util_8260FDC8(block, static_cast<uint8_t>(value), static_cast<uint8_t>(taken));
    }
}

// 0x8261BA20
void entityStateDriveVehicle_util_8261BA20(VehicleBlock* block, int32_t in)
{
    auto* const self = Seat(block);
    if (in)
    {
        if (RiderCount(self))
            return;
        Common_util_8260FDC8(self, kEmptyValue, 0);
        vehicleBlockSeat_util(self, 1);
        return;
    }
    if (RiderCount(self) != 1)
        return;
    Common_util_8260FDC8(self, kEmptyValue, 1);
    vehicleBlockSeat_util(self, 0);
    PlaySeatSound(self, &self->leaveCue);
    if (self->isPassengerSeat && self->animState && self->animState != kOffState)
    {
        Common_util_821C95F8(self, 0);
        Block_ChangeState(self, kOffState, 1);
    }
}

// 0x8260B7E0. The Xbox gives its own 1520 bytes.
void vehicleBlockEjectorSeat_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockEjectorSeat);
    sizes->paramsSize = sizeof(VehicleBlockEjectorSeatParams);
}

// 0x8260B7F8
const ObjectClass* VehicleBlockEjectorSeat_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockEjectorSeat_InitClass>();
}

// 0x8260B840
void vehicleBlockEjectorSeat_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockEjectorSeat_GetSize;
    table->init = vehicleBlockEjectorSeat_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlock_HandleMessage;
    table->attachToVehicle = vehicleBlockEjectorSeat_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockEjectorSeat_DetachFromVehicle;
    table->update = vehicleBlockEjectorSeat_Update;
    table->refill = vehicleBlockEjectorSeat_InitClass_callback_8260BF68;
    table->onMerged = vehicleBlock_Slot13;
    table->fire = vehicleBlockEjectorSeat_InitClass_callback_8260BF80;
    table->stopFire = vehicleBlockEjectorSeat_InitClass_callback_8260C028;
    table->canFire = vehicleBlockEjectorSeat_InitClass_callback_8260C038;
}

// 0x8260B8F8
int32_t vehicleBlockEjectorSeat_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockEjectorSeat*>(object);
    const auto* const params = static_cast<const VehicleBlockEjectorSeatParams*>(created);
    self->player = nullptr;
    self->maxWait = params->maxWait;
    self->minWait = params->minWait;
    self->waitLeft = 0.0f;
    self->rechargeLeft = 0.0f;
    self->rechargeTime = params->rechargeTime;
    self->waitSoundHandle = nullptr;
    self->waitSound = params->waitSound;
    self->ejectSoundHandle = nullptr;
    self->ejectSound = params->ejectSound;
    for (size_t i = 0; i < std::size(self->rechargeSoundHandles); ++i)
    {
        self->rechargeSoundHandles[i] = nullptr;
        self->rechargeSounds[i] = params->rechargeSounds[i];
    }
    Common_util_8260FDC8(self, kRechargeValue, 3);
    return 1;
}

// 0x8260B9B8
int32_t vehicleBlockEjectorSeat_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                                int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x10001;
    auto* const self = Ejector(block);
    self->player = vehicle->ownerPlayer;
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->waitSoundHandle = Block_MakeSound(vehicle, self->waitSound, MultiRef_callback_825F9878);
    self->ejectSoundHandle = Block_MakeSound(vehicle, self->ejectSound, vehicleBlockEjectorSeat_SetRechargeSliders);
    for (size_t i = 0; i < std::size(self->rechargeSoundHandles); ++i)
        self->rechargeSoundHandles[i] = Block_MakeSound(vehicle, self->rechargeSounds[i], MultiRef_callback_825F9890);
    return 1;
}

// 0x8260BA88
void vehicleBlockEjectorSeat_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Ejector(block);
    if (self->waitLeft > 0.0f)
    {
        self->waitLeft = 0.0f;
        vehicle->isEjectorWaiting = 0;
    }
    Block_DropSound(vehicle, self, self->waitSoundHandle);
    Block_DropSound(vehicle, self, self->ejectSoundHandle);
    for (Entity_1390_Handle*& sound : self->rechargeSoundHandles)
        Block_DropSound(vehicle, self, sound);
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x8260BB40. Offline, one whose vehicle another player drives off in goes off by itself a while later.
void vehicleBlockEjectorSeat_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kDriver = 2;
    auto* const self = Ejector(block);
    const bool emp = (vehicle->vehicleFlags & kHitByEmp) != 0;
    if (!self->player)
        self->player = vehicle->ownerPlayer;
    if (Common_util_8223EBF0(vehicle, kDriver) > 0 && !(g_isOnline && UIManager_Get()->isInLobby) && !emp &&
        !vehicle->isEjectorWaiting && self->waitLeft == 0.0f && self->rechargeLeft == 0.0f && self->player &&
        DriverPlayer(vehicle) != self->player)
    {
        self->waitLeft = RandomRange(self->minWait, self->maxWait);
        vehicle->isEjectorWaiting = 1;
        if (self->waitSoundHandle)
        {
            const Vec4 position = self->transform.r[3];
            Common_util_825F9708(vehicle, self, self->waitSoundHandle, true, &position);
        }
    }
    const float before = self->rechargeLeft;
    if (before <= 0.0f)
    {
        self->rechargeLeft = 0.0f;
        if (self->waitLeft > 0.0f)
        {
            self->waitLeft -= dt;
            if (self->waitLeft <= 0.0f && vehicle_core::IsLocal(vehicle))
            {
                if (self->netObject)
                    self->netObject->vf24();
                vehicle->isEjectorWaiting = 0;
                self->waitLeft = 0.0f;
                vehicleBlockEjectorSeat_shared(vehicle, self);
            }
        }
    }
    else
    {
        self->rechargeLeft = before - dt;
        const auto passed = [self, before](float share) {
            const float mark = self->rechargeTime * share;
            return before > mark && self->rechargeLeft <= mark;
        };
        int32_t reached = 0;
        if (self->rechargeLeft <= 0.0f)
            reached = 3;
        else if (passed(0.33340001f))
            reached = 2;
        else if (passed(0.66670001f))
            reached = 1;
        if (reached)
        {
            Entity_1390_Handle* const sound = self->rechargeSoundHandles[reached - 1];
            Common_util_8260FDC8(self, kRechargeValue, static_cast<uint8_t>(reached));
            Block_PlayAtVehicle(vehicle, self, sound);
            Block_SetSlider(vehicle, self, sound, "editing_duck", vehicle->editingDuck);
        }
        if (reached == 3)
            Block_StopSound(vehicle, self, self->ejectSoundHandle);
    }
    if (emp)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x8260BF68
void vehicleBlockEjectorSeat_InitClass_callback_8260BF68(VehicleBlock* block, Entity*)
{
    Ejector(block)->rechargeLeft = 0.0f;
}

// 0x8260BF80
void vehicleBlockEjectorSeat_InitClass_callback_8260BF80(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Ejector(block);
    if ((vehicle->vehicleFlags & kHitByEmp) || self->rechargeLeft != 0.0f)
        return;
    if (!vehicle->isEjectorHeld)
    {
        vehicleBlockEjectorSeat_shared(vehicle, self);
        vehicle->isEjectorHeld = 1;
    }
    if (self->waitLeft > 0.0f)
    {
        self->waitLeft = 0.0f;
        vehicle->isEjectorWaiting = 0;
    }
    Common_util_8260FDC8(self, kRechargeValue, 0);
}

// 0x8260C028
void vehicleBlockEjectorSeat_InitClass_callback_8260C028(VehicleBlock*, Entity* vehicle, int32_t)
{
    vehicle->isEjectorHeld = 0;
}

// 0x8260C038
int32_t vehicleBlockEjectorSeat_InitClass_callback_8260C038(VehicleBlock* block, Entity* vehicle)
{
    if (vehicle->vehicleFlags & kHitByEmp)
        return 2;
    return Ejector(block)->rechargeLeft != 0.0f ? 0 : 3;
}

// 0x8260C070
void vehicleBlockEjectorSeat_SetRechargeSliders(Entity_1390_Handle* handle, int32_t, VehicleBlock* block,
                                                Vec4* position)
{
    const auto* const self = Ejector(block);
    const Entity* const vehicle = self->vehicle;
    Block_SetSlider(vehicle, block, handle, "editing_duck", vehicle->editingDuck);
    Block_SetRechargeSlider(vehicle, block, handle, self->rechargeLeft, self->rechargeTime);
    *position = vehicle->position;
}

// 0x8260C128
void vehicleBlockEjectorSeat_shared(Entity* vehicle, VehicleBlockEjectorSeat* block)
{
    constexpr float kAtOnce = 0.0099999998f;
    for (const Entity_1498 *entry = vehicle->blocks, *end = vehicle->blocksEnd; entry < end; ++entry)
    {
        VehicleMessageFloat message{};
        message.type = kBlockMsgEject;
        message.unk04 = kAtOnce;
        entry->block->objectClass->handleMessage(entry->block, &message);
    }
    if (block->ejectSoundHandle)
    {
        Block_PlayAtVehicle(vehicle, block, block->ejectSoundHandle);
        Block_SetSlider(vehicle, block, block->ejectSoundHandle, "editing_duck", vehicle->editingDuck);
        Block_SetRechargeSlider(vehicle, block, block->ejectSoundHandle, block->rechargeLeft, block->rechargeTime);
    }
    block->rechargeLeft = block->rechargeTime;
}
