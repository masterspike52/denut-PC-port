#include "game/vehicle_block_ram.h"

#include <cmath>
#include <cstdint>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "game/avatar_effects.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/level_shapes.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kOnState = 1;
constexpr int32_t kOffState = 3;

VehicleBlockRam* Ram(VehicleBlock* block)
{
    return static_cast<VehicleBlockRam*>(block);
}

// Unlike most classes' change, held in holdsAnimState and made even while that's set.
void ChangeState(VehicleBlockRam* self, int32_t state)
{
    if (self->animMode != 3 && self->animMode != 1)
        Block_StartState(self, state, 1);
    vehicleBlock_SetAnimMode(self, 3);
}

Vec4 Rotation(const VehicleBlock* block)
{
    return Quat_Normalize(Quat_FromMatrix(block->transform));
}
} // namespace

// 0x82617548. The Xbox gives its own 1424 bytes.
void VehicleBlockRam_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockRam);
    sizes->paramsSize = sizeof(VehicleBlockRamParams);
}

// 0x82617560
const ObjectClass* VehicleBlockRam_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockRam_GetSize;
        table->init = VehicleBlockRam_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = VehicleBlockRam_HandleMessage;
        table->attachToVehicle = VehicleBlockRam_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockRam_DetachFromVehicle;
        table->update = VehicleBlockRam_Update;
        table->secondUpdate = VehicleBlockRam_SecondUpdate;
    }>();
}

// 0x82617608
int32_t VehicleBlockRam_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kMilesAnHour = 0.4470278f;
    constexpr float kMinusDegree = -0.017453292f;
    auto* const self = static_cast<VehicleBlockRam*>(object);
    const auto* const params = static_cast<const VehicleBlockRamParams*>(created);
    self->usesSpeed = params->usesSpeed;
    self->isOn = 0;
    self->wasOn = 0;
    self->onSpeed = params->onSpeed * kMilesAnHour;
    self->fastTime = 0.0f;
    self->mostFastTime = params->mostFastTime;
    self->unk49C = params->unk40C;
    ChangeState(self, kOffState);
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    self->onDamageType = CollisionDamageTable_FindRow(&world->collisionEffects, params->onDamageTypeName);
    self->offSoundHandle = nullptr;
    self->offSound = params->offSound;
    self->onSoundHandle = nullptr;
    self->onSound = params->onSound;
    self->weakHitEffect = params->effects[0];
    self->strongHitEffect = params->effects[1];
    self->unk534 = params->effects[2];
    self->surfaceEffect = params->effects[3];
    self->secondSurfaceEffect = params->effects[4];
    self->thirdSurfaceEffect = params->effects[5];
    self->effectInterval = params->effectInterval;
    self->pushesAway = params->pushesAway;
    self->pushStrength = params->pushStrength;
    self->pushTilt = params->pushTilt * kMinusDegree;
    self->pushInterval = params->pushInterval;
    return 1;
}

// 0x82617818
void VehicleBlockRam_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockRam*>(object);
    switch (*static_cast<const int32_t*>(message))
    {
    case kBlockMsgAvatarFindDamageType:
        static_cast<BlockMessageFindDamageType*>(message)->damageType =
            self->isOn && self->usesSpeed ? self->onDamageType : self->ownDamageType;
        return;
    case kObjMsgSceneRigidBodyRemoved:
    {
        const void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (self->pushedBody && (!body || self->pushedBody == body))
            self->pushedBody = nullptr;
        break;
    }
    case kVehicleMsgVehicleRemoved:
        Block_StopSound(self->vehicle, self, self->offSoundHandle);
        Block_StopSound(self->vehicle, self, self->onSoundHandle);
        break;
    case kVehicleMsgGotContact:
        if (self->isOn || !self->usesSpeed)
        {
            const CollisionContact* const contact = static_cast<const VehicleMessageContact*>(message)->contact;
            VehicleBlockRam_SpawnHitEffects(self, self->vehicle, contact->otherSurface, contact->approachSpeed);
            if (self->pushesAway)
            {
                const Vec4 axis = Vec3_Normalize(Quat_Rotate(Rotation(self), kAxisX));
                float sine;
                float cosine;
                Math_SinCos(self->pushTilt * 0.5f, &sine, &cosine);
                const Vec4 tilt{axis.x * sine, axis.y * sine, axis.z * sine, cosine};
                self->pushedBody = contact->otherBody;
                self->pushDirection = Quat_Rotate(tilt, Direction(contact->velocity));
                self->pushPoint = contact->point;
            }
        }
        break;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82617D20
int32_t VehicleBlockRam_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                              uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40001;
    constexpr uint32_t kStepsFlag = 2;
    constexpr uint32_t kPushesFlag = 0x200;
    auto* const self = Ram(block);
    flags |= kSlot5Flags;
    if (self->usesSpeed || self->pushesAway)
        flags |= kStepsFlag;
    if (self->pushesAway)
        flags |= kPushesFlag;
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags))
        return 0;
    self->offSoundHandle = Block_MakeSound(vehicle, self->offSound, vehicleBlock_PlaceSoundAtVehicle);
    self->onSoundHandle = Block_MakeSound(vehicle, self->onSound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x82617DF0
void VehicleBlockRam_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Ram(block);
    Block_DropSound(vehicle, self, self->offSoundHandle);
    Block_DropSound(vehicle, self, self->onSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82617E60
void VehicleBlockRam_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Ram(block);
    if (self->isOn && !self->wasOn)
    {
        vehicleBlock_SetAnimMode(self, 0);
        ChangeState(self, kOnState);
        Block_StopSound(vehicle, self, self->offSoundHandle);
        Block_PlayAtVehicle(vehicle, self, self->onSoundHandle);
    }
    else if (!self->isOn && self->wasOn)
    {
        vehicleBlock_SetAnimMode(self, 0);
        ChangeState(self, kOffState);
        Block_StopSound(vehicle, self, self->onSoundHandle);
        Block_PlayAtVehicle(vehicle, self, self->offSoundHandle);
    }
    self->wasOn = self->isOn;
    if (self->hitEffectDelay != 0.0f)
        self->hitEffectDelay = std::fmax(self->hitEffectDelay - vehicle->frameTime, 0.0f);
    if (self->surfaceEffectDelay != 0.0f)
        self->surfaceEffectDelay = std::fmax(self->surfaceEffectDelay - vehicle->frameTime, 0.0f);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x826181C0
void VehicleBlockRam_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kOffShare = 0.9f; // of the speed that turns it on
    constexpr float kLeastTime = 0.0001f;
    auto* const self = Ram(block);
    if (self->usesSpeed)
    {
        if (!Vehicle_CountRiders(vehicle, 1))
        {
            self->fastTime = 0.0f;
            self->isOn = 0;
        }
        else
        {
            const float speed =
                Dot3(HavokRigidBody_LinearVelocity(vehicle->rigidBody), Quat_Rotate(Rotation(self), kAxisZ));
            if (speed > self->onSpeed)
            {
                self->isOn = 1;
                self->fastTime = std::fmin(self->fastTime + dt, self->mostFastTime);
            }
            else if (self->isOn && speed < self->onSpeed * kOffShare)
            {
                self->fastTime = std::fmax(self->fastTime - dt, 0.0f);
                if (self->fastTime < kLeastTime)
                    self->isOn = 0;
            }
        }
    }
    self->pushDelay = std::fmax(self->pushDelay - dt, 0.0f);
    if (self->pushesAway && self->pushedBody)
    {
        RigidBody_PushAtPoint(self->pushedBody, &self->pushPoint, &self->pushDirection, self->pushStrength, kXboxFrameTime);
        self->pushDelay = self->pushInterval;
    }
    self->pushedBody = nullptr;
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x826185E8
void VehicleBlockRam_SpawnHitEffects(VehicleBlock* block, const Entity* vehicle, int32_t surface,
                                              float strength)
{
    constexpr uint16_t kHitPoint = 19;
    constexpr float kLeast = 1.0f;
    constexpr float kStrong = 10.0f;
    auto* const self = Ram(block);
    GameWorld* const world = vehicle->world;
    if (!world || strength < kLeast)
        return;
    const AssetId* hit = &self->weakHitEffect;
    const AssetId* onSurface = nullptr;
    if (strength >= kStrong)
    {
        hit = &self->strongHitEffect;
        switch (surface)
        {
        case 2:
        case 4:
        case 10:
            onSurface = &self->secondSurfaceEffect;
            break;
        case 6:
            onSurface = &self->surfaceEffect;
            break;
        case 9:
        case 22:
            onSurface = &self->thirdSurfaceEffect;
            break;
        default:
            break;
        }
    }
    Vec4 position;
    Vec4 rotation;
    Vec4 direction;
    if (!vehicleBlock_GetPointWorldPlacement(vehicle, self, kHitPoint, &position, &rotation, &direction, nullptr))
    {
        position = vehicle->position;
        rotation = vehicle->rotation;
    }
    direction = Quat_Rotate(rotation, kAxisZ);
    if (self->hitEffectDelay == 0.0f && *hit)
    {
        World_SpawnEffect(world, hit, &position, 0.0f, &direction, nullptr, nullptr, nullptr);
        self->hitEffectDelay = self->effectInterval;
    }
    if (self->surfaceEffectDelay == 0.0f && onSurface && *onSurface)
    {
        World_SpawnEffect(world, onSurface, &position, self->effectInterval, &direction, nullptr, nullptr, nullptr);
        self->surfaceEffectDelay = self->effectInterval;
    }
}
