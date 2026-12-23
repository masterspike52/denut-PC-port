#include "game/vehicle_block_gadgets.h"

#include <cmath>
#include <cstdint>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/audio_main.h"
#include "game/avatar_buggy.h"
#include "game/avatars_showdown_town.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/game_callback3.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kNoSlot = -1;

VehicleBlockHorn* Horn(VehicleBlock* block)
{
    return static_cast<VehicleBlockHorn*>(block);
}

VehicleBlockStereo* Stereo(VehicleBlock* block)
{
    return static_cast<VehicleBlockStereo*>(block);
}

VehicleBlockGyroscope* Gyroscope(VehicleBlock* block)
{
    return static_cast<VehicleBlockGyroscope*>(block);
}

VehicleBlockSpotlight* Spotlight(VehicleBlock* block)
{
    return static_cast<VehicleBlockSpotlight*>(block);
}

bool IsRemoval(const void* message)
{
    return *static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved;
}

void ReleaseSlot(VehicleBlockStereo* self)
{
    if (Block_HasSoundSlot(self, self->soundSlot))
        vehicleBlock_ReleaseSoundSlot(self, &self->soundSlot);
}

const VehicleBlockStereoTrack* Track(const VehicleBlockStereo* self)
{
    return self->tracks ? reinterpret_cast<const VehicleBlockStereoTrack*>(self->tracks->begin) + self->trackIndex
                        : nullptr;
}

// A spotlight's event 117.
struct SpotlightEvent
{
    uint32_t id;
    uint8_t on; // 0x04
};
} // namespace

// 0x8260F778. The Xbox gives its own 1232 bytes.
void vehicleBlockHorn_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockHorn);
    sizes->paramsSize = sizeof(VehicleBlockHornParams);
}

// 0x8260F790
const ObjectClass* VehicleBlockHorn_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockHorn_InitClass>();
}

// 0x8260F7D8
void vehicleBlockHorn_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockHorn_GetSize;
    table->init = vehicleBlockHorn_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockHorn_HandleMessage;
    table->attachToVehicle = vehicleBlockHorn_Slot5;
    table->detachFromVehicle = vehicleBlockHorn_Slot6;
    table->update = vehicleBlockHorn_Slot7;
    table->fire = vehicleBlockHorn_Slot18;
    table->canFire = vehicleBlockHorn_Slot24;
}

// 0x8260F880
int32_t vehicleBlockHorn_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockHorn*>(object);
    const auto* const params = static_cast<const VehicleBlockHornParams*>(created);
    self->soundHandle = nullptr;
    self->sound = params->sound;
    self->hearingRange = params->hearingRange;
    return 1;
}

// 0x8260F8D8
void vehicleBlockHorn_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockHorn*>(object);
    if (IsRemoval(message))
        Block_StopSound(self->vehicle, self, self->soundHandle);
    vehicleBlock_HandleMessage(object, message);
}

// 0x8260F948
int32_t vehicleBlockHorn_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40001;
    auto* const self = Horn(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->soundHandle = Block_MakeSound(vehicle, self->sound, MultiRef_callback_825F9878);
    ++vehicle->hornCount;
    return 1;
}

// 0x8260F9C8
void vehicleBlockHorn_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    Block_DropSound(vehicle, block, Horn(block)->soundHandle);
    --vehicle->hornCount;
    vehicleBlock_Slot6(block, vehicle, world);
}

// 0x8260FA28
void vehicleBlockHorn_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    if (vehicle->vehicleFlags & kHitByEmp)
        vehicleBlock_SpawnEMPSmoke(block, vehicle->world);
    vehicleBlock_Slot7(block, vehicle, dt);
}

// 0x8260FA90
void vehicleBlockHorn_Slot18(VehicleBlock* block, Entity* vehicle, int32_t)
{
    constexpr int32_t kLawHorn = 1744;
    constexpr int32_t kAnimState = 8;
    auto* const self = Horn(block);
    if (vehicle->vehicleFlags & kHitByEmp)
        return;
    if (self->soundHandle && !Common_util_821D15A0(vehicle, self, self->soundHandle))
    {
        const Vec4 position = self->transform.r[3];
        Common_util_825F9708(vehicle, self, self->soundHandle, true, &position);
        WorldMessageHornActivated message{};
        message.type = kObjMsgBanjoSceneVehicleHornActivated;
        message.position = position;
        Common_util_82395158(vehicle->world, self->hearingRange, &message, &position, 0);
        Entity* const driver = Common_util_8254B988(vehicle);
        if (driver && driver == Common_util_821F4D38(driver->world))
            EntityAvatarBuggyPolice_util(kLawHorn, driver, nullptr, nullptr, driver->targetBox);
    }
    vehicleBlock_PlayAnimState(self, kAnimState, 0);
}

// 0x8261F8C0
const ObjectClass* VehicleBlockStereo_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockStereo_InitClass>();
}

// 0x8261F908
void vehicleBlockStereo_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = VehicleBlockFuel_callback<VehicleBlockStereo, VehicleBlockStereoParams>;
    table->init = vehicleBlockStereo_Init;
    table->destroy = Mem_Free_thunk_8261FA98;
    table->handleMessage = vehicleBlockStereo_HandleMessage;
    table->attachToVehicle = vehicleBlockStereo_Slot5;
    table->detachFromVehicle = vehicleBlock_Slot6;
    table->update = vehicleBlockStereo_Slot7;
    table->onMerged = vehicleBlockStereo_Slot13;
    table->onSplit = vehicleBlockStereo_Slot14;
    table->fire = vehicleBlockStereo_Slot18;
    table->stopFire = vehicleBlockStereo_Slot19;
    table->canFire = vehicleBlockHorn_Slot24;
    table->fillNetPair = vehicleBlockSpotlight_callback<VehicleBlockStereo>;
    table->takeNetPair = vehicleBlockStereo_Slot20;
}

// 0x8261F9D8
int32_t vehicleBlockStereo_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockStereo*>(object);
    const auto* const params = static_cast<const VehicleBlockStereoParams*>(created);
    self->soundSlot = kNoSlot;
    if (void* const asset = Asset_Get(&params->trackList, 0))
    {
        const auto* const tracks = static_cast<const VehicleBlockStereoTrack*>(asset);
        const uint32_t count = Asset_GetSize(asset) / sizeof(VehicleBlockStereoTrack);
        self->tracks = Array_Create(sizeof(VehicleBlockStereoTrack), count);
        for (uint32_t i = 0; i < count; ++i)
            *static_cast<VehicleBlockStereoTrack*>(Array_Push(&self->tracks)) = tracks[i];
        Asset_Release(asset);
    }
    self->trackIndex = 0;
    self->pressIsUsed = 0;
    self->messageDelay = 0.0f;
    self->messageInterval = params->messageInterval;
    Common_util_8260FDC8(self, 0, 0);
    return 1;
}

// 0x8261FA98
void Mem_Free_thunk_8261FA98(Object* object)
{
    if (Array* const tracks = static_cast<VehicleBlockStereo*>(object)->tracks)
        Mem_Free(tracks);
}

// 0x8261FAB0
void vehicleBlockStereo_HandleMessage(Object* object, void* message)
{
    if (IsRemoval(message))
        ReleaseSlot(static_cast<VehicleBlockStereo*>(object));
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261FB30
int32_t vehicleBlockStereo_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x50001;
    return vehicleBlock_Slot5(block, vehicle, position, rotation, shift, flags | kSlot5Flags) != 0;
}

// 0x8261FB60. Held for a second its button turns it off.
void vehicleBlockStereo_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kHoldToStop = 1.0f;
    auto* const self = Stereo(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    if (vehicle->vehicleFlags & kHitByEmp)
    {
        if (self->isOn)
            vehicleBlockStereo_shared_82620128(self);
        if (self->buttonIsHeld)
        {
            self->pressIsUsed = 1;
            self->buttonIsHeld = 0;
        }
    }
    if (!self->buttonIsHeld || self->pressIsUsed)
    {
        self->buttonHeldTime = 0.0f;
    }
    else
    {
        self->buttonHeldTime += dt;
        if (self->isOn && self->buttonHeldTime > kHoldToStop)
        {
            vehicleBlockStereo_shared_82620128(self);
            self->pressIsUsed = 1;
        }
    }
    if (self->isOn)
    {
        self->messageDelay -= dt;
        if (self->messageDelay <= 0.0f)
        {
            if (const VehicleBlockStereoTrack* const track = Track(self))
            {
                const Vec4 position = vehicle->position;
                BlockMessageStereo message{};
                message.type = kBlockMsgStereo;
                message.unk04 = track->unk04;
                Common_util_82395158(vehicle->world, self->hearingRange, &message, &position, 0);
            }
            self->messageDelay = self->messageInterval;
        }
        if (Block_HasSoundSlot(self, self->soundSlot))
            Common_util_82204B98(&Block_SoundSlot(self, self->soundSlot)->emitter, &self->transform.r[3]);
    }
    if (vehicle->vehicleFlags & kHitByEmp)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
}

// 0x8261FD50
void vehicleBlockStereo_Slot13(VehicleBlock* block, Entity* vehicle)
{
    vehicleBlock_Slot13(block, vehicle);
    if (Stereo(block)->isOn)
        vehicleBlockStereo_shared(Stereo(block), vehicle);
}

// 0x8261FDA0
void vehicleBlockStereo_Slot14(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Stereo(block);
    vehicleBlock_Slot14(self, vehicle);
    ReleaseSlot(self);
    self->pressIsUsed = 0;
    Common_util_8260FDC8(self, 0, 0);
    self->isOn = 0;
    self->buttonHeldTime = 0.0f;
}

// 0x8261FE38
void vehicleBlockStereo_Slot18(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Stereo(block);
    if (!self->isOn)
    {
        vehicleBlockStereo_shared(self, vehicle);
        Common_util_8260FDC8(self, 0, 1);
        self->isOn = 1;
        self->pressIsUsed = 1;
        self->messageDelay = 0.0f;
    }
    self->buttonIsHeld = 1;
}

// 0x8261FEA8. A press that did nothing else moves it on to the next track.
void vehicleBlockStereo_Slot19(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Stereo(block);
    const uint32_t count = self->tracks ? Array_Count(self->tracks) : 0;
    if (!self->pressIsUsed && self->isOn && count)
    {
        const auto track = static_cast<uint32_t>(self->trackIndex);
        if (track < count)
            self->trackIndex = static_cast<int32_t>((track + 1) % count);
        vehicleBlockStereo_shared(self, vehicle);
    }
    self->buttonIsHeld = 0;
    self->pressIsUsed = 0;
}

// 0x8261FF70
void vehicleBlockStereo_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    auto* const self = Stereo(block);
    if (pair[0] && !self->isOn)
    {
        vehicleBlockStereo_shared(self, vehicle);
        Common_util_8260FDC8(self, 0, 1);
        self->isOn = 1;
        self->messageDelay = 0.0f;
    }
    else if (!pair[0] && self->isOn)
    {
        vehicleBlockStereo_shared_82620128(self);
    }
}

// 0x82620008. With the world's sounds paused it lets them go on instead.
void vehicleBlockStereo_shared(VehicleBlockStereo* block, Entity* vehicle)
{
    const VehicleBlockStereoTrack* const track = Track(block);
    if (!track || !track->cue)
        return;
    const Vec4 position = block->transform.r[3];
    const uint32_t workspace = vehicle->world->audioWorkspace;
    if (Audio_IsWorkspacePaused(workspace))
    {
        Audio_PauseWorkspaceSounds(workspace, false);
        return;
    }
    ReleaseSlot(block);
    vehicleBlock_PlaySoundInSlot(block, &track->cue, &position, 1, &block->soundSlot);
}

// 0x82620128
void vehicleBlockStereo_shared_82620128(VehicleBlockStereo* block)
{
    ReleaseSlot(block);
    Common_util_8260FDC8(block, 0, 0);
    block->isOn = 0;
}

// 0x8260E998. The Xbox gives its own 1280 bytes.
void vehicleBlockGyroscope_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockGyroscope);
    sizes->paramsSize = sizeof(VehicleBlockGyroscopeParams);
}

// 0x8260E9B0
const ObjectClass* VehicleBlockGyroscope_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockGyroscope_InitClass>();
}

// 0x8260E9F8
void vehicleBlockGyroscope_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockGyroscope_GetSize;
    table->init = vehicleBlockGyroscope_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockGyroscope_HandleMessage;
    table->attachToVehicle = vehicleBlockGyroscope_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockGyroscope_DetachFromVehicle;
    table->update = vehicleBlockGyroscope_Update;
    table->secondUpdate = Common_util_8260F5C8;
    table->fire = vehicleBlockGyroscope_InitClass_callback_8260EED8;
    table->stopFire = vehicleBlockGyroscope_InitClass_callback_8260EF10;
    table->canFire = vehicleBlockHorn_Slot24;
}

// 0x8260EAA0
int32_t vehicleBlockGyroscope_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kRoleSpins = 77;
    auto* const self = static_cast<VehicleBlockGyroscope*>(object);
    const auto* const params = static_cast<const VehicleBlockGyroscopeParams*>(created);
    self->rollStrength = params->rollStrength;
    self->pitchStrength = params->pitchStrength;
    self->unk488 = 0.0f;
    self->usesButton = params->usesButton;
    self->worksWhileHeld = params->worksWhileHeld;
    self->spinAngle = 0.0f;
    self->spinSpeed = 0.0f;
    self->isSpinning = 0;
    self->shownSpinning = 0;
    self->wantsSpin = self->usesButton == 0;
    const uint8_t* const roles = Block_BoneRoles(self);
    self->spinBone = roles ? roles[kRoleSpins] : kNoBone;
    Common_util_8260FDC8(self, 0, 0);
    self->soundHandle = nullptr;
    self->sound = params->sound;
    return 1;
}

// 0x8260EB60
void vehicleBlockGyroscope_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockGyroscope*>(object);
    if (IsRemoval(message))
        Block_StopSound(self->vehicle, self, self->soundHandle);
    vehicleBlock_HandleMessage(object, message);
}

// 0x8260EBD0
int32_t vehicleBlockGyroscope_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                              int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40001;
    auto* const self = Gyroscope(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->gyroscopeCount;
    self->soundHandle = Block_MakeSound(vehicle, self->sound, vehicleBlockGyroscope_SetSpinSlider);
    return 1;
}

// 0x8260EC50. One that no button works adds to the vehicle here too, as its step does.
void vehicleBlockGyroscope_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Gyroscope(block);
    Block_DropSound(vehicle, self, self->soundHandle);
    if (!self->usesButton)
    {
        vehicle->airPitchStrength += self->pitchStrength;
        vehicle->airRollStrength += self->rollStrength;
    }
    --vehicle->gyroscopeCount;
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x8260ECE0
void vehicleBlockGyroscope_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kSpeedUp = 12.566371f;
    constexpr float kSlowDown = 6.2831855f;
    constexpr float kFastest = 18.849556f;
    auto* const self = Gyroscope(block);
    if (vehicle->vehicleFlags & kHitByEmp)
        self->wantsSpin = 0;
    if (self->wantsSpin)
    {
        vehicle->airPitchStrength += self->pitchStrength;
        vehicle->airRollStrength += self->rollStrength;
    }
    self->isSpinning = self->wantsSpin;
    if (self->isSpinning != self->shownSpinning)
    {
        Common_util_8260FDC8(self, 0, self->isSpinning != 0);
        self->shownSpinning = self->isSpinning;
    }
    if (self->spinBone != kNoBone)
    {
        if (self->isSpinning)
            self->spinSpeed = std::fmin(self->spinSpeed + dt * kSpeedUp, kFastest);
        else if (self->spinSpeed > 0.0f)
            self->spinSpeed = std::fmax(self->spinSpeed - dt * kSlowDown, 0.0f);
        if (self->spinSpeed > 0.0f)
            self->spinAngle = WrapAngle(self->spinSpeed * dt + self->spinAngle);
        Common_util_82211AD0(self, static_cast<uint32_t>(self->spinBone), kAxisY, self->spinAngle);
    }
    if (self->soundHandle)
    {
        const bool playing = Common_util_821D15A0(vehicle, self, self->soundHandle);
        if (self->spinSpeed > 0.0f && !playing)
            Common_util_825F9708(vehicle, self, self->soundHandle, true, &vehicle->position);
        else if (self->spinSpeed <= 0.0f && playing)
            Block_StopSound(vehicle, self, self->soundHandle);
    }
    vehicleBlock_Slot7(self, vehicle, dt);
}

// 0x8260EED8
void vehicleBlockGyroscope_InitClass_callback_8260EED8(VehicleBlock* block, Entity*, int32_t)
{
    auto* const self = Gyroscope(block);
    if (self->usesButton)
        self->wantsSpin = self->worksWhileHeld || !self->wantsSpin;
}

// 0x8260EF10
void vehicleBlockGyroscope_InitClass_callback_8260EF10(VehicleBlock* block, Entity*, int32_t)
{
    auto* const self = Gyroscope(block);
    if (self->usesButton && self->worksWhileHeld)
        self->wantsSpin = 0;
}

// 0x8260EF38
void vehicleBlockGyroscope_SetSpinSlider(Entity_1390_Handle* handle, int32_t, VehicleBlock* block,
                                         Vec4* position)
{
    constexpr float kFastest = 18.849556f;
    const Entity* const vehicle = block->vehicle;
    Block_SetSlider(vehicle, block, handle, "gyro_spin",
                    Math_Remap(Gyroscope(block)->spinSpeed, 0.0f, kFastest, 0.0f, 100.0f));
    *position = vehicle->position;
}

// 0x8261E870. The Xbox gives its own 1312 bytes.
void vehicleBlockSpotlight_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSpotlight);
    sizes->paramsSize = sizeof(VehicleBlockSpotlightParams);
}

// 0x8261E888
const ObjectClass* VehicleBlockSpotlight_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockSpotlight_InitClass>();
}

// 0x8261E8D0
void vehicleBlockSpotlight_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockSpotlight_GetSize;
    table->init = vehicleBlockSpotlight_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockSpotlight_InitClass_callback_82265DA0;
    table->attachToVehicle = vehicleBlockSpotlight_Slot5;
    table->detachFromVehicle = vehicleBlockSpotlight_Slot6;
    table->update = vehicleBlockSpotlight_Slot7;
    table->secondUpdate = Common_util_8260F5C8;
    table->enterWorld = vehicleBlockSpotlight_Slot9;
    table->leaveWorld = vehicleBlockSpotlight_Slot10;
    table->onSplit = vehicleBlock_Slot14;
    table->fire = vehicleBlockSpotlight_Slot18;
    table->stopFire = vehicleBlockSpotlight_Slot19;
    table->canFire = vehicleBlockHorn_Slot24;
    table->fillNetPair = vehicleBlockSpotlight_callback<VehicleBlockSpotlight>;
    table->takeNetPair = vehicleBlockSpotlight_Slot20;
    table->sendsNetPair = ObjectClass_ReturnOne;
}

// 0x8261E9C0
int32_t vehicleBlockSpotlight_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockSpotlight*>(object);
    const auto* const params = static_cast<const VehicleBlockSpotlightParams*>(created);
    self->unk480 = 0;
    self->buttonIsHeld = 0;
    self->isAlwaysOn = params->isAlwaysOn;
    self->isOn = 0;
    Common_util_8260FDC8(self, 0, 1);
    self->onSoundHandle = nullptr;
    self->onSound = params->onSound;
    self->offSoundHandle = nullptr;
    self->offSound = params->offSound;
    return 1;
}

// 0x82265DA0
void vehicleBlockSpotlight_InitClass_callback_82265DA0(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockSpotlight*>(object);
    if (IsRemoval(message))
    {
        Block_StopSound(self->vehicle, self, self->onSoundHandle);
        Block_StopSound(self->vehicle, self, self->offSoundHandle);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261EA30
int32_t vehicleBlockSpotlight_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x50003;
    auto* const self = Spotlight(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->onSoundHandle = Block_MakeSound(vehicle, self->onSound, MultiRef_callback_825F9878);
    self->offSoundHandle = Block_MakeSound(vehicle, self->offSound, MultiRef_callback_825F9878);
    return 1;
}

// 0x8261EAD0
void vehicleBlockSpotlight_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Spotlight(block);
    Block_DropSound(vehicle, self, self->onSoundHandle);
    Block_DropSound(vehicle, self, self->offSoundHandle);
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x821C0070
void vehicleBlockSpotlight_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Spotlight(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    Block_TakeNetPair(self, vehicle);
    const bool hit = (vehicle->vehicleFlags & kHitByEmp) != 0;
    if (self->isOn && hit)
        vehicleBlockSpotlight_SetOn(self, vehicle, false, true);
    else if (!self->isOn && self->isAlwaysOn && !hit)
        vehicleBlockSpotlight_SetOn(self, vehicle, true, false);
    if (vehicle->vehicleFlags & kHitByEmp)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
}

// 0x8261EB40
void vehicleBlockSpotlight_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Spotlight(block);
    vehicleBlockSpotlight_SetOn(self, vehicle, self->isAlwaysOn || self->isOn, false);
    vehicleBlock_Slot9(self, vehicle, world);
}

// 0x8261EB98. The Xbox has the base's slot inlined after its own step.
void vehicleBlockSpotlight_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    vehicleBlockSpotlight_util(vehicle, block);
    vehicleBlock_Slot10(block, vehicle, world);
}

// 0x8261EBF8
void vehicleBlockSpotlight_Slot18(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Spotlight(block);
    if (self->isAlwaysOn || self->buttonIsHeld)
        return;
    self->buttonIsHeld = 1;
    if (!(vehicle->vehicleFlags & kHitByEmp))
        vehicleBlockSpotlight_SetOn(self, vehicle, !self->isOn, true);
}

// 0x8261EC40
void vehicleBlockSpotlight_Slot19(VehicleBlock* block, Entity*, int32_t)
{
    Spotlight(block)->buttonIsHeld = 0;
}

// 0x8261EC50
void vehicleBlockSpotlight_Slot20(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    vehicleBlockSpotlight_SetOn(Spotlight(block), vehicle, Spotlight(block)->isAlwaysOn || pair[0], true);
}

// 0x8261EC88
void vehicleBlockSpotlight_SetOn(VehicleBlockSpotlight* block, Entity* vehicle, bool on, bool sound)
{
    constexpr int32_t kSpotlightEvent = 117;
    Block_RecordEvent(block, kSpotlightEvent, SpotlightEvent{0, static_cast<uint8_t>(on)});
    Entity_1390_Handle* const handle = on ? block->onSoundHandle : block->offSoundHandle;
    if (sound && handle && (block->isOn != 0) != on)
        Common_util_825F9708(vehicle, block, handle, true, &vehicle->position);
    block->isOn = on;
    if (on)
    {
        Entity* const lit = vehicleBlock_util_825EE4A8(vehicle, block);
        if (vehicle->world)
            Vehicle_util_825EE8B8(lit, vehicle->world);
    }
    else
    {
        vehicleBlockSpotlight_util(vehicle, block);
    }
    Common_util_8260FDC8(block, 0, !on);
}
