#include "game/vehicle_block_specospy.h"

#include <cmath>
#include <cstdint>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/asset_handlers.h"
#include "game/avatar_specospy.h"
#include "game/camera.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/multiplayer.h"
#include "game/r1_audio.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "libraries/havok.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr uint8_t kThereValue = 0; // the model values that show it empty, and holding its flyer
constexpr uint8_t kHeldValue = 2;

// A block's state.
enum SpyState : int32_t
{
    kReady = 0,
    kFlying = 1,
    kStunned = 3,
};

VehicleBlockSpecospy* Specospy(VehicleBlock* block)
{
    return static_cast<VehicleBlockSpecospy*>(block);
}

void SetState(VehicleBlockSpecospy* self, SpyState state)
{
    self->state = state;
    self->stateChanged = 1;
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

VehicleBlockSoundSlot* PlayingSlot(const VehicleBlockSpecospy* self)
{
    return Block_HasSoundSlot(self, self->soundSlot) ? Block_SoundSlot(self, self->soundSlot) : nullptr;
}

void ReleaseSlot(VehicleBlockSpecospy* self)
{
    if (PlayingSlot(self))
        vehicleBlock_ReleaseSoundSlot(self, &self->soundSlot);
}

void SetSlider(const VehicleBlockSoundSlot* slot, const char* name, float value)
{
    AudioEmitter_SetSliderValue(slot->emitter.emitter, name, value);
    LevelScript_RecordCueSlider(slot->emitter.emitter, name);
}

// Whether the vehicle's own Spec-O-Spies or those of the ones attached are off already.
bool AnyFlying(const Entity* vehicle)
{
    if (vehicle->disabledCount > 0)
        return true;
    for (Entity* const* other = vehicle->attached; other < vehicle->attachedEnd; ++other)
    {
        if ((*other)->disabledCount > 0)
            return true;
    }
    return false;
}
} // namespace

// 0x8261D9A8. The Xbox gives its own 1200 bytes.
void vehicleBlockSpecospy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSpecospy);
    sizes->paramsSize = sizeof(VehicleBlockSpecospyParams);
}

// 0x8261D9C0
const ObjectClass* VehicleBlockSpecospy_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockSpecospy_InitClass>();
}

// 0x8261DA08
void vehicleBlockSpecospy_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockSpecospy_GetSize;
    table->init = vehicleBlockSpecospy_Init;
    table->destroy = vehicleBlockSpecospy_Destroy;
    table->handleMessage = vehicleBlockSpecospy_HandleMessage;
    table->attachToVehicle = vehicleBlockSpecospy_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockSpecospy_DetachFromVehicle;
    table->update = vehicleBlockSpecospy_Update;
    table->secondUpdate = vehicleBlockSpecospy_SecondUpdate;
    table->onDriverLeft = vehicleBlockSpecospy_OnDriverLeft;
    table->fire = vehicleBlockSpecospy_Fire;
    table->stopFire = vehicleBlockSpecospy_StopFire;
    table->canFire = vehicleBlock_CanFireUnlessEmp;
}

// 0x8261DAC0
int32_t vehicleBlockSpecospy_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kFlag = 8; // the block's flags
    constexpr int32_t kSphereSize = 0x20;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kPhantomSize = 0x160;
    constexpr int32_t kPhantomMemoryClass = 49;
    constexpr uint32_t kPhantomFilter = 13;
    constexpr float kRadius = 0.5f;
    auto* const self = static_cast<VehicleBlockSpecospy*>(object);
    const auto* const params = static_cast<const VehicleBlockSpecospyParams*>(created);
    self->flyer = nullptr;
    self->flyerAsset = params->flyerAsset;
    self->unk498 = 0.0f;
    self->unk49C = 0.0f;
    self->cue = params->cue;
    self->soundSlot = -1;
    self->flags |= kFlag;
    vehicleBlock_SetModelValue(self, kThereValue, 0);
    vehicleBlock_SetModelValue(self, kHeldValue, 1);

    HavokReferencedObject* const shape = AllocHavokObject(kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor(reinterpret_cast<HavokSphereShape*>(shape), kRadius);
    const Matrix44 transform{
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}};
    self->phantom =
        hkpSimpleShapePhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), shape, &transform, kPhantomFilter);
    HavokReferencedObject_RemoveReference(shape);
    return 1;
}

// 0x8261DBD0
void vehicleBlockSpecospy_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockSpecospy*>(object);
    if (self->phantom)
        hkReferencedObject_removeReference(self->phantom);
    self->phantom = nullptr;
}

// 0x8261DC10
void vehicleBlockSpecospy_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockSpecospy*>(object);
    const int32_t type = *static_cast<const int32_t*>(message);
    if (type == kVehicleMsgGetActiveSpecOSpy)
    {
        if (self->vehicle->isSpecospyOut)
            static_cast<VehicleMessageEntity*>(message)->entity = self->flyer;
    }
    else if (type == kVehicleMsgRewindStarting && self->state == kFlying)
    {
        vehicleBlockSpecospy_EndFlight(self, self->vehicle);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261DC98
int32_t vehicleBlockSpecospy_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                   uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 3;
    if (!vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->specospyCount[0];
    return 1;
}

// 0x8261DCE0
void vehicleBlockSpecospy_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    ReleaseSlot(Specospy(block));
    --vehicle->specospyCount[0];
    vehicleBlock_DetachFromVehicle(block, vehicle, world);
}

// 0x8261DD50
void vehicleBlockSpecospy_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Specospy(block);
    if (!self->flyer)
    {
        ObjCreateParams* const params = Asset_AllocCopy(&self->flyerAsset);
        params->worldAddress = Caff_Address(self->vehicle->world);
        const int32_t type = ObjectTypes_Find(ObjCreateParams_ClassName(params));
        self->flyer = reinterpret_cast<Entity*>(Object_Create(type, params, nullptr));
        Mem_Free(params);
    }
    const Vec4 position = self->flyer->position;
    const Vec4 velocity = self->flyer->velocity;
    vehicleBlockSpecospy_UpdateSoundSliders(self, &position, &velocity);
    const bool stunned = vehicle->vehicleFlags & kHitByEmp;
    if (self->state == kReady && stunned)
        SetState(self, kStunned);
    else if (self->state == kFlying)
        vehicleBlockSpecospy_UpdateFlight(self, vehicle);
    else if (self->state == kStunned && !stunned)
        SetState(self, kReady);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x8261DE58
void vehicleBlockSpecospy_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Specospy(block);
    const Matrix44 transform{{{1.0f, 0.0f, 0.0f, 0.0f},
                              {0.0f, 1.0f, 0.0f, 0.0f},
                              {0.0f, 0.0f, 1.0f, 0.0f},
                              TransformPoint(self->localTransform.r[3], vehicle->transform)}};
    hkpShapePhantom_setTransform(self->phantom, &transform);
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
    self->usesFoldedPhantom = 1;
}

// 0x8261E010
void vehicleBlockSpecospy_OnDriverLeft(VehicleBlock* block, Entity* vehicle)
{
    if (Specospy(block)->state == kFlying)
        vehicleBlockSpecospy_EndFlight(Specospy(block), vehicle);
    vehicleBlock_OnDriverLeft(block, vehicle);
}

// 0x8261E060
void vehicleBlockSpecospy_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Specospy(block);
    if (g_isOnline || self->buttonIsHeld || vehicle->specospyNeedsRelease)
        return;
    if (self->state == kFlying)
    {
        vehicleBlockSpecospy_EndFlight(self, vehicle);
    }
    else if (self->state == kReady && !vehicle->isSpecospyOut && !vehicle->isEjectorHeld && !self->shapesAreHeld)
    {
        SetState(self, kFlying);
        vehicle->isSpecospyOut = 1;
        Entity* const spy = self->flyer;
        spy->area = nullptr;
        spy->areaBox = nullptr;
        EnclosedAreas_RemoveEntity(&self->vehicle->world->enclosedAreas, spy);
        EnclosedArea* const group = self->vehicle->area;
        if (group && spy->area != group)
            EnclosedArea_AddEntity(group, spy);
        vehicleBlock_SetModelValue(self, kThereValue, 1);
        vehicleBlock_SetModelValue(self, kHeldValue, 0);
    }
    self->buttonIsHeld = 1;
}

// 0x8261E170
void vehicleBlockSpecospy_StopFire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    Specospy(block)->buttonIsHeld = 0;
    vehicle->specospyNeedsRelease = 0;
}

// 0x8261E180
void vehicleBlockSpecospy_EndFlight(VehicleBlockSpecospy* block, Entity* vehicle)
{
    if (block->state != kFlying)
        return;
    vehicle->specospyNeedsRelease = 1;
    Entity* const spy = block->flyer;
    EntityAvatarSpecospyState& own = spy->specospy;
    if (own.state)
    {
        Entity_RemoveFromVisibleList(spy);
        Entity_RemoveFromPhysicalList(spy, true);
        if (own.isCameraInUse)
        {
            CameraSystem_RemoveCamera(&own.camera);
            own.isCameraInUse = 0;
        }
        own.state = 0;
    }
    spy->onlyCamera = nullptr;
    --vehicle->disabledCount;
    SetState(block, kReady);
    ReleaseSlot(block);
    vehicle->isSpecospyOut = 0;
    vehicleBlock_SetModelValue(block, kThereValue, 0);
    vehicleBlock_SetModelValue(block, kHeldValue, 1);
}

// 0x8261E268. Sends its flyer off as it's switched on, then waits for that to come to an end.
void vehicleBlockSpecospy_UpdateFlight(VehicleBlockSpecospy* block, Entity* vehicle)
{
    constexpr float kAbove = 0.2f;
    if (block->stateChanged)
    {
        const Vec4 rotation = vehicle->rotation;
        const Vec4 position = Add(block->transform.r[3], Quat_Rotate(rotation, Vec4{0.0f, kAbove, 0.0f, 0.0f}));
        const VehicleDriverPad* const steering = AnyFlying(vehicle) ? nullptr : Vehicle_GetDriverPad(vehicle, false);
        EntityAvatarSpecospy_Launch(block->flyer, vehicle, &position, &rotation, steering);
        block->stateChanged = 0;
        ++vehicle->disabledCount;
        vehicleBlockSpecospy_StartSound(block);
    }
    if (block->flyer->specospy.state != kFlying)
    {
        --vehicle->disabledCount;
        SetState(block, kReady);
    }
}

// 0x8261E468
void vehicleBlockSpecospy_StartSound(VehicleBlockSpecospy* block)
{
    ReleaseSlot(block);
    if (block->cue)
        vehicleBlock_PlaySoundInSlot(block, &block->cue, &kNowhere, 1, &block->soundSlot);
}

// 0x8261E530
void vehicleBlockSpecospy_UpdateSoundSliders(VehicleBlockSpecospy* block, const Vec4* position, const Vec4* velocity)
{
    constexpr float kQuarterTurn = 1.5707964f;
    constexpr float kHalfTurn = 3.1415927f;
    constexpr float kFullBank = 0.39269909f;
    constexpr float kMost = 90.0f;
    constexpr float kFastest = 50.0f;
    VehicleBlockSoundSlot* const slot = PlayingSlot(block);
    if (!slot)
        return;
    if (!slot->isTaken || !AudioEmitter_IsPlaying(&slot->emitter))
    {
        vehicleBlock_ReleaseSoundSlot(block, &block->soundSlot);
        return;
    }
    if (block->flyer)
    {
        float angles[3];
        Entity_GetWorldAngles(block->flyer, angles);
        const float bank = std::fabs(angles[2]);
        SetSlider(slot, "specospy_bankangle",
                  bank <= kQuarterTurn ? Math_Remap(bank, 0.0f, kFullBank, 0.0f, kMost)
                                       : Math_Remap(bank, kHalfTurn - kFullBank, kHalfTurn, kMost, 0.0f));
        SetSlider(slot, "specospy_pitchangle", Math_Remap(angles[0], -kQuarterTurn, kQuarterTurn, kMost, -kMost));
    }
    SetSlider(slot, "specospy_speed", Math_Remap(Length3(*velocity), 0.0f, kFastest, 0.0f, 100.0f));
    AudioEmitter_SetPosition(&slot->emitter, position);
}
