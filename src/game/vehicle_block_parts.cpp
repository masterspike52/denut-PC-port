#include "game/vehicle_block_parts.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "game/effect_manager.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/r1_audio.h"
#include "game/replay_recorder.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"

namespace
{
constexpr int32_t kResourceEngines = 0;
constexpr int32_t kResourceAmmo = 1;
constexpr const char* kCapsule = "fuelCapsule";
constexpr const char* kTankSlider = "fuel_tank_amount";

// Shows or hides the block's effects of the name, while its vehicle's world has any.
void ShowEffects(const VehicleBlock* block, const Entity* vehicle, const char* name, bool shown)
{
    if (!block->model || !vehicle->world->effectManager)
        return;
    const ModelInstanceEffects* const effects = &block->model->effects;
    for (Effect* effect = LocatorList_FindByName(effects, name); effect;
         effect = LocatorList_FindNextByName(effects, name, effect))
    {
        if (shown)
            Effect_Activate(effect);
        else
            Effect_Deactivate(effect);
    }
}

void ShowReplenish(VehicleBlockAmmo* self, const Entity* vehicle, int32_t shown)
{
    if (shown == self->replenishShows)
        return;
    ShowEffects(self, vehicle, "replenish", shown != 0);
    self->replenishShows = shown;
}

// Adds the block's store to the vehicle's of the resource.
void AddStore(const VehicleBlockAmmo* self, float& most, float& left)
{
    most += self->capacity;
    left = std::fmin(left + self->keptAmount, most);
}

// Takes it off again, the block keeping its share of what's left.
void TakeStore(VehicleBlockAmmo* self, Entity* vehicle, float& most, int32_t resource)
{
    self->keptAmount = vehicle->resourcesLeft[resource] / most * self->capacity;
    most -= self->capacity;
    Vehicle_ConsumeResource(vehicle, resource, self->keptAmount);
}
} // namespace

// 0x825FF8D8. The Xbox gives its own 1168 bytes.
void VehicleBlockAmmo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockAmmo);
    sizes->paramsSize = sizeof(VehicleBlockAmmoParams);
}

// 0x825FF8F0
const ObjectClass* VehicleBlockAmmo_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockAmmo_GetSize;
        table->init = VehicleBlockAmmo_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = VehicleBlockAmmo_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockAmmo_DetachFromVehicle;
        table->update = VehicleBlockAmmo_Update;
        table->refill = VehicleBlockAmmo_Refill;
    }>();
}

// 0x825FF998
int32_t VehicleBlockAmmo_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockAmmo*>(object);
    const auto* const params = static_cast<const VehicleBlockAmmoParams*>(created);
    self->capacity = params->capacity;
    self->keptAmount = params->startAmount;
    self->unk488 = params->unk3C8;
    return 1;
}

// 0x825FF9C0
int32_t VehicleBlockAmmo_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                         int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x11;
    if (!vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    AddStore(static_cast<VehicleBlockAmmo*>(block), vehicle->ammoCapacity, vehicle->resourcesLeft[kResourceAmmo]);
    ++vehicle->ammoBlockCount;
    return 1;
}

// 0x825FFA40
void VehicleBlockAmmo_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    TakeStore(static_cast<VehicleBlockAmmo*>(block), vehicle, vehicle->ammoCapacity, kResourceAmmo);
    --vehicle->ammoBlockCount;
    vehicleBlock_DetachFromVehicle(block, vehicle, world);
}

// 0x8225B428
void VehicleBlockAmmo_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    ShowReplenish(static_cast<VehicleBlockAmmo*>(block), vehicle, vehicle->showsAmmoReplenish);
    vehicleBlock_Update(block, vehicle, dt);
}

// 0x8260DEB8
void VehicleBlockAmmo_Refill(VehicleBlock* block, Entity*)
{
    auto* const self = static_cast<VehicleBlockAmmo*>(block);
    self->keptAmount = self->capacity;
}

// 0x82600738. The Xbox gives the base's 1152 bytes.
void VehicleBlockArmour_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlock);
    sizes->paramsSize = sizeof(VehicleBlockArmourParams);
}

// 0x82600750
const ObjectClass* VehicleBlockArmour_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockArmour_GetSize;
        table->init = VehicleBlockArmour_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = VehicleBlockArmour_HandleMessage;
        table->attachToVehicle = VehicleBlockArmour_AttachToVehicle;
        table->detachFromVehicle = vehicleBlock_DetachFromVehicle;
        table->update = vehicleBlock_Update;
    }>();
}

// 0x826007F0
int32_t VehicleBlockArmour_Init(Object* object, const ObjCreateParams*)
{
    auto* const self = static_cast<VehicleBlock*>(object);
    if (!Block_StateLocked(self))
        Block_StartState(self, 3);
    vehicleBlock_SetAnimMode(self, 3);
    return 1;
}

// 0x82600930
void VehicleBlockArmour_HandleMessage(Object* object, void* message)
{
    constexpr float kHalfway = 0.5f;
    constexpr float kClosingSpeed = 3.0f;
    auto* const self = static_cast<VehicleBlock*>(object);
    if (*static_cast<const int32_t*>(message) == kObjMsgBanjoVehicleBlockBeingEditedChange)
    {
        vehicleBlock_SetAnimMode(self, 0);
        if (static_cast<const VehicleMessageInt*>(message)->value)
            vehicleBlock_PlayAnimStateWithSpeed(self, 2, kHalfway, 0.0f, 0, 1, 1);
        else
            vehicleBlock_PlayAnimStateWithSpeed(self, 3, 0.0f, kClosingSpeed, 0, 0, 1);
        vehicleBlock_SetAnimMode(self, 3);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82600EA8
const ObjectClass* VehicleBlockAutopilot_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = vehicleBlock_GetSize;
        table->init = ObjectClass_ReturnOne;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = vehicleBlock_AttachWithUpdates;
        table->detachFromVehicle = vehicleBlock_DetachFromVehicle;
        table->update = vehicleBlock_Update;
        table->onDriverLeft = vehicleBlock_OnDriverLeft;
    }>();
}

// 0x82607990
const ObjectClass* VehicleBlockConnector_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = vehicleBlock_GetSize;
        table->init = ObjectClass_ReturnOne;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = vehicleBlock_AttachWithUpdates;
        table->detachFromVehicle = vehicleBlock_DetachFromVehicle;
        table->update = vehicleBlock_Update;
        table->onDriverLeft = vehicleBlock_OnDriverLeft;
    }>();
}

// 0x8260DB50
const ObjectClass* VehicleBlockFuel_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = vehicleBlock_GetClassSizes<VehicleBlockFuel, VehicleBlockAmmoParams>;
        table->init = VehicleBlockFuel_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = VehicleBlockFuel_HandleMessage;
        table->attachToVehicle = VehicleBlockFuel_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockFuel_DetachFromVehicle;
        table->update = VehicleBlockFuel_Update;
        table->refill = VehicleBlockAmmo_Refill;
    }>();
}

// 0x8260DBF8
int32_t VehicleBlockFuel_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockFuel*>(object);
    const auto* const params = static_cast<const VehicleBlockAmmoParams*>(created);
    self->capacity = params->capacity;
    self->keptAmount = params->startAmount;
    self->unk488 = params->unk3C8;
    const ModelInstanceEffects* const effects = &self->model->effects;
    self->capsuleEffects[0] = LocatorList_FindByName(effects, kCapsule);
    self->capsuleInstances[0] = LocatorList_FindInstanceByName(effects, kCapsule);
    for (size_t i = 1; i < std::size(self->capsuleEffects) && self->capsuleEffects[i - 1]; ++i)
    {
        self->capsuleEffects[i] = LocatorList_FindNextByName(effects, kCapsule, self->capsuleEffects[i - 1]);
        self->capsuleInstances[i] = self->capsuleEffects[i] ? self->capsuleEffects[i]->instance : nullptr;
    }
    return 1;
}

// 0x8260DCC8
void VehicleBlockFuel_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockFuel*>(object);
    const Entity* const vehicle = self->vehicle;
    const int32_t type = *static_cast<const int32_t*>(message);
    if (type == kObjMsgAvatarPlayingChildImpactSound || type == kBlockMsgPlayingChildSlideSound)
    {
        void* const sound = static_cast<const WorldMessagePlayingChildImpactSound*>(message)->sound->emitter;
        AudioEmitter_SetSliderValue(sound, kTankSlider,
                                    vehicle->resourcesLeft[kResourceEngines] / vehicle->fuelCapacity * 100.0f);
        LevelScript_RecordCueSlider(sound, kTankSlider);
    }
    else if (type == kObjMsgBanjoVehicleSetFuelVisible && vehicle)
    {
        ShowEffects(self, vehicle, kCapsule, static_cast<const WorldMessageFuelVisible*>(message)->isVisible != 0);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8260DDC8
int32_t VehicleBlockFuel_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                         int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x11;
    if (!vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    AddStore(static_cast<VehicleBlockFuel*>(block), vehicle->fuelCapacity, vehicle->resourcesLeft[kResourceEngines]);
    ++vehicle->fuelBlockCount;
    return 1;
}

// 0x8260DE48
void VehicleBlockFuel_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    TakeStore(static_cast<VehicleBlockFuel*>(block), vehicle, vehicle->fuelCapacity, kResourceEngines);
    --vehicle->fuelBlockCount;
    vehicleBlock_DetachFromVehicle(block, vehicle, world);
}

// 0x82234468
void VehicleBlockFuel_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kLevelParam = 11;
    auto* const self = static_cast<VehicleBlockFuel*>(block);
    const float level = vehicle->fuelCapacity > 0.0f ? vehicle->resourcesLeft[kResourceEngines] / vehicle->fuelCapacity : 1.0f;
    for (size_t i = 0; i < std::size(self->capsuleEffects); ++i)
    {
        if (self->capsuleInstances[i])
            self->capsuleInstances[i]->SetParameter(kLevelParam, std::bit_cast<uint32_t>(level));
        if (Effect* const effect = self->capsuleEffects[i])
        {
            effect->firstViewportAlpha = vehicle->firstChameleonOpacity;
            effect->secondViewportAlpha = vehicle->secondChameleonOpacity;
        }
    }
    ShowReplenish(self, vehicle, vehicle->showsFuelReplenish);
    vehicleBlock_Update(block, vehicle, dt);
}

// 0x82618A18
const ObjectClass* VehicleBlockRemoteControl_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = vehicleBlock_GetSize;
        table->init = ObjectClass_ReturnOne;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = VehicleBlockRemoteControl_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockRemoteControl_DetachFromVehicle;
        table->update = vehicleBlock_Update;
        table->onDriverLeft = vehicleBlock_OnDriverLeft;
    }>();
}

// 0x82618AC0. It counts even when the vehicle doesn't take it.
int32_t VehicleBlockRemoteControl_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                        int32_t rotation, uint32_t* shift, uint32_t flags)
{
    ++vehicle->remoteControlCount;
    return vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | 1) != 0;
}

// 0x82618AF8
void VehicleBlockRemoteControl_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    --vehicle->remoteControlCount;
    vehicleBlock_DetachFromVehicle(block, vehicle, world);
}

// 0x8261E780. The Xbox gives its own 1168 bytes.
void VehicleBlockSpoiler_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSpoiler);
    sizes->paramsSize = sizeof(VehicleBlockSpoilerParams);
}

// 0x8261E798
const ObjectClass* VehicleBlockSpoiler_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockSpoiler_GetSize;
        table->init = VehicleBlockSpoiler_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = vehicleBlock_AttachWithUpdates;
        table->detachFromVehicle = vehicleBlock_DetachFromVehicle;
        table->update = vehicleBlock_Update;
    }>();
}

// 0x8261E838
int32_t VehicleBlockSpoiler_Init(Object* object, const ObjCreateParams* params)
{
    static_cast<VehicleBlockSpoiler*>(object)->unk480 =
        static_cast<const VehicleBlockSpoilerParams*>(params)->unk3C0;
    return 1;
}
