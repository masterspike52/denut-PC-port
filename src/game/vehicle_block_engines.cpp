#include "game/vehicle_block_engines.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/animation.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/replay_recorder.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_physics.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kResourceUsed = 0;
constexpr int32_t kResourceFuel = 2;
constexpr uint32_t kVehicleStepped = 0x80; // of a vehicle's vehicleState
constexpr uint32_t kVehicleCarReversing = 0x100;
constexpr int32_t kDriverPart = 2;
constexpr float kLeastWobbleTime = 1.5f;
constexpr float kLeastWobble = 0.60000002f;
constexpr float kLeastWobbleWait = 8.0f;

VehicleBlockEngine* Engine(VehicleBlock* block)
{
    return static_cast<VehicleBlockEngine*>(block);
}

void SetSlider(const Entity* vehicle, BlockSoundHandle* handle, VehicleBlock* block, const char* name,
               float value)
{
    if (handle && vehicle->blockSounds)
        BlockSoundHandle_SetSlider(handle, block, name, value);
}

// Sets the slider when the value moved away from the last.
void SetChangedSlider(const Entity* vehicle, BlockSoundHandle* handle, VehicleBlock* block, const char* name,
                      float value, float* last)
{
    constexpr float kChange = 0.0099999998f;
    if (*last >= value - kChange && *last <= value + kChange)
        return;
    SetSlider(vehicle, handle, block, name, value);
    *last = value;
}

void StopSound(VehicleBlock* block, BlockSoundHandle* handle)
{
    if (handle && block->vehicle->blockSounds)
        BlockSounds_Stop(block->vehicle->blockSounds, handle, block);
}

BlockSoundHandle* MakeSound(Entity* vehicle, const BlockSoundRecord& record, VehicleBlockSoundCallback callback)
{
    return vehicle->blockSounds ? BlockSounds_AcquireHandle(vehicle->blockSounds, &record, callback) : nullptr;
}

bool AnyRiderSwitchedOff(const Entity* vehicle)
{
    return vehicle->disabledCount > 0 || std::any_of(vehicle->attached, vehicle->attachedEnd,
                                               [](const Entity* attached) { return attached->disabledCount > 0; });
}

// How far its driver's throttle is pressed, and what the engine uses for it.
float StepThrottle(VehicleBlockEngine* self, Entity* vehicle, float dt)
{
    if (AnyRiderSwitchedOff(vehicle))
        return 0.0f;
    const VehicleDriverPad* const pad = Vehicle_GetDriverPad(vehicle, false);
    if (!pad)
        return 0.0f;
    const float most = vehicle->fuelShare;
    float throttle = Vehicle_GetTriggerInput(vehicle, pad, (vehicle->vehicleState & kVehicleCarReversing) == 0);
    throttle = throttle > 0.0f ? std::fmin(throttle, most) : std::fmax(throttle, -most);
    const bool fed = Vehicle_ConsumeResource(vehicle, kResourceUsed, self->consumption * throttle * dt);
    if (!fed && self->isFed)
        vehicleBlock_SetNamedEffectsRunning(self, vehicle->world, "nofuel", true, true);
    self->isFed = fed;
    return throttle;
}
} // namespace

// 0x8260D048. The Xbox gives its own 1424 bytes.
void VehicleBlockEngine_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockEngine);
    sizes->paramsSize = sizeof(VehicleBlockEngineParams);
}

// 0x8260D060
const ObjectClass* VehicleBlockEngine_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockEngine_GetSize;
        table->init = VehicleBlockEngine_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = VehicleBlockEngine_HandleMessage;
        table->attachToVehicle = VehicleBlockEngine_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockEngine_DetachFromVehicle;
        table->update = VehicleBlockEngine_Update;
        table->onDriverEntered = VehicleBlockEngine_OnDriverEntered;
        table->onDriverLeft = VehicleBlockEngine_OnDriverLeft;
        table->addToPhysicsLists = VehicleBlockEngine_AddToPhysicsLists;
    }>();
}

// 0x8260D110
int32_t VehicleBlockEngine_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const self = static_cast<VehicleBlockEngine*>(object);
    const auto* const params = static_cast<const VehicleBlockEngineParams*>(createParams);
    self->consumption = params->consumption;
    self->fuel = params->fuel;
    self->drivenModelValue = params->drivenModelValue;
    self->restartsSounds = 0;
    self->engineEntry = params->engineEntry;
    self->runningSoundHandle = nullptr;
    self->stopSoundHandle = nullptr;
    std::copy(std::begin(params->sounds), std::end(params->sounds), self->sounds);
    self->smoothedRpmShare = 0.0f;
    self->wobblePeriod = kLeastWobbleTime;
    self->wobbleStrength = kLeastWobble;
    self->wobbleChangeDelay = kLeastWobbleWait;
    self->bubbles = LocatorList_FindByName(&self->model->effects, "bubbles");
    return 1;
}

// 0x8260D1D0
void VehicleBlockEngine_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockEngine*>(object);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kVehicleMsgRestartEngineSounds)
    {
        self->restartsSounds = 1;
    }
    else if (type == kVehicleMsgVehicleRemoved)
    {
        StopSound(self, self->runningSoundHandle);
        StopSound(self, self->stopSoundHandle);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8260D278
int32_t VehicleBlockEngine_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                           int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x4041001;
    auto* const self = Engine(block);
    ++vehicle->engineCount;
    vehicle->engineFuelUse += self->consumption;
    vehicle->thirdCapacity += self->fuel;
    vehicle->resourcesLeft[kResourceFuel] = std::fmin(vehicle->resourcesLeft[kResourceFuel] + self->fuel, vehicle->thirdCapacity);
    self->runningSoundHandle = MakeSound(vehicle, self->sounds[0], VehicleBlockEngine_SetThrottleSliders);
    self->stopSoundHandle = MakeSound(vehicle, self->sounds[1], vehicleBlock_PlaceSoundAtVehicle);
    if (vehicle->blockSounds && self->runningSoundHandle)
    {
        if (BlockSoundGroup* const group = self->runningSoundHandle->group)
        {
            group->callbackContext = vehicle;
            group->onSlotEmptied = Vehicle_RestartEngineSounds;
        }
    }
    return vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags);
}

// 0x8260D390
void VehicleBlockEngine_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Engine(block);
    --vehicle->engineCount;
    vehicle->engineFuelUse = std::fmax(vehicle->engineFuelUse - self->consumption, 0.0f);
    vehicle->thirdCapacity -= self->fuel;
    Vehicle_ConsumeResource(vehicle, kResourceFuel, self->fuel);
    for (BlockSoundHandle** const handle : {&self->runningSoundHandle, &self->stopSoundHandle})
    {
        if (*handle)
            Vehicle_ReleaseBlockSound(vehicle, self, *handle);
        *handle = nullptr;
    }
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8260D448
void VehicleBlockEngine_SetThrottleSliders(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                           Vec4* position)
{
    constexpr float kWobbles = 90.0f; // the throttle it starts at
    constexpr float kTurn = 6.2831855f;
    auto* const self = Engine(block);
    const Entity* const vehicle = self->vehicle;
    const float throttle = self->smoothedRpmShare * 100.0f;
    SetChangedSlider(vehicle, handle, self, "engine_throttle", throttle, &self->lastThrottleSlider);
    SetChangedSlider(vehicle, handle, self, "chameleon_engine", Math_Remap(vehicle->chameleonEngine, 0.0f, 1.0f, 0.0f, 100.0f),
                     &self->lastChameleonSlider);
    float wobble = 0.0f;
    if (throttle > kWobbles)
    {
        self->wobbleTime += vehicle->frameTime;
        if (self->wobbleChangeDelay != 0.0f)
            self->wobbleChangeDelay = std::fmax(self->wobbleChangeDelay - vehicle->frameTime, 0.0f);
        if (self->wobbleChangeDelay == 0.0f)
        {
            const bool time = RandomUnit() >= 0.5f;
            if (time)
                self->wobblePeriod = RandomUnit() * 2.0f + kLeastWobbleTime;
            else
                self->wobbleStrength = RandomUnit() * 0.39999998f + kLeastWobble;
            self->wobbleChangeDelay = RandomUnit() * 2.0f + kLeastWobbleWait;
        }
        const float turns = self->wobbleTime / self->wobblePeriod;
        wobble = Math_PolynomialCos((turns - std::floor(turns)) * kTurn) * self->wobbleStrength;
    }
    SetSlider(vehicle, handle, self, "engine_wobbler", wobble);
    *position = vehicle->position;
}

// 0x825F98F8
void Vehicle_RestartEngineSounds(void* context)
{
    if (!context)
        return;
    WorldMessage message{kVehicleMsgRestartEngineSounds};
    vehicle_core::Send(static_cast<Entity*>(context), &message);
}

// 0x8260D708
void VehicleBlockEngine_Start(GameWorld* world, VehicleBlockEngine* block)
{
    Entity* const vehicle = block->vehicle;
    StopSound(block, block->stopSoundHandle);
    if (block->runningSoundHandle)
    {
        block->smoothedRpmShare = 0.0f;
        Vehicle_PlayBlockSound(vehicle, block, block->runningSoundHandle, true, &vehicle->position);
    }
    vehicleBlock_SetNamedEffectsRunning(block, world, "startup", true, true);
    vehicleBlock_SetNamedEffectsRunning(block, world, "running", true, false);
}

// 0x8260D7B0
void VehicleBlockEngine_Stop(GameWorld* world, VehicleBlockEngine* block)
{
    Entity* const vehicle = block->vehicle;
    if (block->runningSoundHandle)
    {
        if (Vehicle_IsBlockSoundPlaying(vehicle, block, block->runningSoundHandle))
            StopSound(block, block->runningSoundHandle);
        if (block->stopSoundHandle)
        {
            const Vec4 position = block->transform.r[3];
            Vehicle_PlayBlockSound(vehicle, block, block->stopSoundHandle, true, &position);
        }
    }
    vehicleBlock_SetNamedEffectsRunning(block, world, "startup", false, false);
    vehicleBlock_SetNamedEffectsRunning(block, world, "running", false, false);
    vehicleBlock_SetNamedEffectsRunning(block, world, "flame", false, false);
    vehicleBlock_SetNamedEffectsRunning(block, world, "flare", false, false);
}

// 0x8260D8D0
void VehicleBlockEngine_SetRunningAnimSpeed(VehicleBlock* block, float rate)
{
    constexpr int32_t kRunningState = 2;
    if (!Block_Bones(block) || !block->animation || block->animState != kRunningState)
        return;
    const float length = AnimClip_GetLength(&block->animation->clip);
    AnimClipNode_SetDuration(block->animation, (length * 0.25f - length) * rate + length);
}

// 0x8260D968
void VehicleBlockEngine_OnDriverEntered(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Engine(block);
    vehicleBlock_OnDriverEntered(self, vehicle);
    if (vehicle->fuelCapacity == 0.0f)
    {
        if (!Block_StateLocked(self))
            Block_StartState(self, 0);
        vehicleBlock_SetAnimMode(self, 3);
        return;
    }
    if (!vehicle->world)
        return;
    VehicleBlockEngine_Start(vehicle->world, self);
    if (self->drivenModelValue != -1)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(self->drivenModelValue), 1);
}

// 0x8260DAD8
void VehicleBlockEngine_OnDriverLeft(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Engine(block);
    vehicleBlock_OnDriverLeft(self, vehicle);
    if (vehicle->world)
    {
        VehicleBlockEngine_Stop(vehicle->world, self);
        if (self->drivenModelValue != -1)
            vehicleBlock_SetModelValue(self, static_cast<uint8_t>(self->drivenModelValue), 0);
    }
    vehicleBlock_SetAnimMode(self, 0);
}

// 0x8223A118
void VehicleBlockEngine_AddToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    *static_cast<VehicleEngineEntry*>(InlineArray_Push(&lists->engines)) = Engine(block)->engineEntry;
}

// 0x821DE380
float Vehicle_GetMeanRpmShare(const Entity* vehicle)
{
    const EntityAvatarVehicleState& parts = vehicle->vehicleParts;
    if (!parts.carCount)
        return 0.0f;
    float sum = 0.0f;
    for (uint32_t i = 0; i < parts.carCount; ++i)
        sum += parts.cars[i]->rpm / vehicle->driveSummary.maxRpm;
    return std::clamp(sum / static_cast<float>(parts.carCount), 0.0f, 1.0f);
}

// 0x82240418
bool vehicleBlock_IsInWater(const VehicleBlock* block, const Entity* vehicle, float* depth)
{
    if (!(vehicle->probeIdFlags[static_cast<uint8_t>(block->id)] & 1))
        return false;
    if (!depth)
        return true;
    for (const WaterContact* it = InlineArray_Begin<WaterContact>(vehicle->waterContacts);
         it < InlineArray_End<WaterContact>(vehicle->waterContacts); ++it)
    {
        if (static_cast<int16_t>(it->blockId) == block->id)
        {
            *depth = it->depth;
            return true;
        }
    }
    return false;
}

// 0x82612BC8
void vehicleBlock_SetNamedEffectsRunning(const VehicleBlock* block, const GameWorld* world,
                                         const char* name, bool start, bool restart)
{
    constexpr int32_t kRestart = 5; // a parameter of the effects
    if (!block->model || !world->effectManager)
        return;
    const ModelInstanceEffects* const effects = &block->model->effects;
    EffectInstance* effect = LocatorList_FindInstanceByName(effects, name);
    while (effect)
    {
        if (start)
        {
            if (restart)
                effect->SetParameter(kRestart, 0);
            Effect_Activate(effect->ownerEffect);
        }
        else
        {
            Effect_Deactivate(effect->ownerEffect);
        }
        const Effect* const next = LocatorList_FindNextByName(effects, name, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// 0x822356A8
void VehicleBlockEngine_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kTaken = 0.0625f;
    constexpr float kFlames = 0.60000002f;
    constexpr float kIdle = 0.1f;
    constexpr float kBubbles = 3.0f;
    constexpr float kFlareWait = 60.0f;
    auto* const self = Engine(block);
    GameWorld* const world = vehicle->world;
    vehicleBlock_Update(self, vehicle, dt);
    if (!(vehicle->vehicleState & kVehicleStepped))
    {
        VehicleBlockEngine_SetRunningAnimSpeed(self, 0.0f);
        return;
    }
    VehicleBlockEngine_SetRunningAnimSpeed(self, Vehicle_GetMeanRpmShare(vehicle));
    const float throttle = StepThrottle(self, vehicle, dt);
    self->smoothedRpmShare += (Vehicle_GetMeanRpmShare(vehicle) - self->smoothedRpmShare) * Frame_ShareOver(kTaken, dt);
    if (self->restartsSounds)
    {
        if (vehicle->fuelCapacity != 0.0f && Vehicle_CountRiders(vehicle, kDriverPart) > 0)
            VehicleBlockEngine_Start(world, self);
        self->restartsSounds = 0;
    }
    if (world)
    {
        const bool flames = self->smoothedRpmShare > kFlames;
        if (flames != (self->flameIsOn != 0))
        {
            vehicleBlock_SetNamedEffectsRunning(self, world, "flame", flames, false);
            self->flameIsOn = flames;
        }
    }
    if (self->lastThrottle < kIdle && throttle > self->lastThrottle && self->framesUntilFlare == 0.0f)
    {
        vehicleBlock_SetNamedEffectsRunning(self, world, "flare", true, true);
        self->framesUntilFlare = kFlareWait;
    }
    self->lastThrottle = throttle;
    self->framesUntilFlare = std::max(self->framesUntilFlare - dt * kXboxFrameRate, 0.0f);
    if (self->bubbles)
    {
        float depth;
        self->bubbles->isActive = vehicleBlock_IsInWater(self, vehicle, &depth) && depth > kBubbles;
    }
}
