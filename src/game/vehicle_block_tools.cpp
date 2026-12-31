#include "game/vehicle_block_tools.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/anim_player.h"
#include "game/avatar_projectile.h"
#include "game/effect_manager.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/replay_recorder.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/world_query.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kNoBone = 0xFF;
constexpr uint32_t kFirstRole = 77;
constexpr uint32_t kSecondRole = 78;
constexpr int32_t kOnState = 1;
constexpr int32_t kOffState = 3;
constexpr int32_t kLockUntilDone = 3; // vehicleBlock_SetAnimMode's
constexpr int32_t kLights = 5;        // a chameleon's, the model values 1 to 5
constexpr float kLightStep = 0.2f;
constexpr int32_t kStartTime = 5;     // an effect parameter: the world time it's spawned at
constexpr int32_t kFillLevel = 11;    // and how full a tank is

VehicleBlockDetacher* Detacher(VehicleBlock* block)
{
    return static_cast<VehicleBlockDetacher*>(block);
}

VehicleBlockChameleon* Chameleon(VehicleBlock* block)
{
    return static_cast<VehicleBlockChameleon*>(block);
}

VehicleBlockSmokeSphere* SmokeSphere(VehicleBlock* block)
{
    return static_cast<VehicleBlockSmokeSphere*>(block);
}

VehicleBlockReplenisher* Replenisher(VehicleBlock* block)
{
    return static_cast<VehicleBlockReplenisher*>(block);
}

VehicleBlockLiquidSquirter* Squirter(VehicleBlock* block)
{
    return static_cast<VehicleBlockLiquidSquirter*>(block);
}

int32_t BoneOfRole(const VehicleBlock* block, uint32_t role)
{
    const uint8_t* const roles = Block_BoneRoles(block);
    return roles ? roles[role] : kNoBone;
}

bool HitByEmp(const Entity* vehicle)
{
    return (vehicle->vehicleFlags & kHitByEmp) != 0;
}

// Whether an EMP has the vehicle, or something holds it.
bool IsHeld(const Entity* vehicle)
{
    return HitByEmp(vehicle) || vehicle->editorCount > 0 || vehicle->isPickedUp;
}

Vec4 Rotation(const VehicleBlock* block)
{
    return Quat_Normalize(Quat_FromMatrix(block->transform));
}

// Goes to the state whatever its lock, then locks it.
void ForceState(VehicleBlock* block, int32_t state)
{
    vehicleBlock_SetAnimMode(block, 0);
    Block_ChangeState(block, state, kLockUntilDone);
}

bool HasBlock(const Entity* vehicle, const VehicleBlock* block)
{
    return std::any_of(vehicle->blocks, vehicle->blocksEnd,
                       [block](const VehicleBlockEntry& entry) { return entry.block == block; });
}

// The point the detacher lets go at, or null.
VehicleBlockPoint* FindPoint(const VehicleBlockDetacher* self)
{
    VehicleBlockPoint* const found =
        std::find_if(self->points, self->pointsEnd,
                     [self](const VehicleBlockPoint& point) { return point.modelValue == self->pointModelValue; });
    return found == self->pointsEnd ? nullptr : found;
}

void Push(void* body, float dt, const Vec4& force, const Vec4& point)
{
    hkpEntity_Activate(body);
    HavokMotion_ApplyPointForce(HavokEntity_Motion(body), dt, &force, &point);
}

void SetLights(VehicleBlockChameleon* self, uint8_t value)
{
    for (int32_t i = 0; i < kLights; ++i)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(i + 1), value);
}

void FillUp(VehicleBlockChameleon* self)
{
    self->needsRecharge = 0;
    self->charge = 1.0f;
    SetLights(self, 1);
}

void SetChargeSlider(VehicleBlockChameleon* self, Entity* vehicle, BlockSoundHandle* handle)
{
    Block_SetSlider(vehicle, self, handle, "gadget_recharge", std::min(std::max(self->charge * 100.0f, 0.0f), 100.0f));
}

// Has the smoke sphere smoke, as its button asks.
void StartSmoking(VehicleBlockSmokeSphere* self, Entity* vehicle)
{
    vehicleBlockSmokeSphere_SpawnSmoke(self, vehicle->world);
    Block_StopSound(vehicle, self, self->rechargeSoundHandle);
    Block_QueueAtVehicle(vehicle, self, self->smokeSoundHandle);
}

// Each of the block's "smokeSphere" locators.
template <typename Visit>
void ForSmokeLocators(const VehicleBlock* block, Visit visit)
{
    constexpr const char* kName = "smokeSphere";
    const ModelInstanceEffects* const effects = &block->model->effects;
    for (EffectInstance* locator = LocatorList_FindInstanceByName(effects, kName); locator;)
    {
        visit(locator);
        const Effect* const next = LocatorList_FindNextByName(effects, kName, locator->ownerEffect);
        locator = next ? next->instance : nullptr;
    }
}

// The hook at 0x82D9F634 (vtable 0x8216156C), its context a VehicleBlockReplenisherBone.
class ReplenisherBoneHook final : public AnimBoneHook
{
public:
    // 0x82619578. Turns the bone about its axis where it is, its own rotation left out.
    void PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        const auto* const turn = static_cast<const VehicleBlockReplenisherBone*>(context);
        Matrix44 move, rotation, own;
        Matrix_Translation(&move, local->r[3].x, local->r[3].y, local->r[3].z);
        Matrix_RotationAxis(&rotation, static_cast<char>(turn->axis), turn->angle);
        Matrix_MultiplyReversed(&move, &rotation, &own);
        Matrix_MultiplyReversed(parent, &own, out);
    }
};
const ReplenisherBoneHook kReplenisherBoneHook{}; // 0x82D9F634

// Whether the vehicle has less of the resource than the replenisher keeps it at: full once it has begun.
bool Wants(const VehicleBlockReplenisher* self, float left, float most, bool begun)
{
    return most > 0.0f && (begun ? left < most : left / most < self->startBelowShare);
}

// Whether the vehicle's area group counts as water.
bool GroupIsWater(const Entity* vehicle)
{
    if (!vehicle->area)
        return false;
    const InlineArray& groups = vehicle->world->enclosedAreaSurfaces;
    auto* const end = InlineArray_End<EnclosedAreaSurface>(groups);
    const auto* const group = std::find_if(
        InlineArray_Begin<EnclosedAreaSurface>(groups), end,
        [vehicle](const EnclosedAreaSurface& each) { return each.surfaceKind == vehicle->area->surfaceKind; });
    return group != end && group->hasWater;
}

// Shows or hides every "liquidEffect" from the squirter's first on.
void ShowLiquid(VehicleBlockLiquidSquirter* self, bool shown)
{
    for (Effect* locator = self->liquidEffect; locator;
         locator = LocatorList_FindNextByName(&self->model->effects, "liquidEffect", locator))
    {
        if (shown)
            Effect_Activate(locator);
        else
            Effect_Deactivate(locator);
    }
}

void UseLiquid(VehicleBlockLiquidSquirter* self, float step)
{
    self->liquid = std::fmax(self->liquid - self->drainRate * step, 0.0f);
    self->squirtTime += step;
}
} // namespace

// 0x8260A090. The Xbox gives its own 1328 bytes.
void vehicleBlockDetacher_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockDetacher);
    sizes->paramsSize = sizeof(VehicleBlockDetacherParams);
}

// 0x8260A0A8
const ObjectClass* VehicleBlockDetacher_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockDetacher_InitClass>();
}

// 0x8260A0F0
void vehicleBlockDetacher_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockDetacher_GetSize;
    table->init = vehicleBlockDetacher_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockDetacher_HandleMessage;
    table->attachToVehicle = vehicleBlockDetacher_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockDetacher_DetachFromVehicle;
    table->update = vehicleBlockDetacher_Update;
    table->secondUpdate = vehicleBlockDetacher_SecondUpdate;
    table->onDriverLeft = vehicleBlock_OnDriverLeft;
    table->fire = vehicleBlockDetacher_Fire;
    table->canFire = vehicleBlockDetacher_CanFire;
}

// 0x8260A198
int32_t vehicleBlockDetacher_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockDetacher*>(object);
    const auto* const params = static_cast<const VehicleBlockDetacherParams*>(created);
    self->pointModelValue = params->pointModelValue;
    self->pushStrength = params->pushStrength;
    self->soundPlays = 0;
    self->stepsUntilCheck = 0;
    self->detachedBlock = nullptr;
    self->detachedVehicle = nullptr;
    self->detachSoundHandle = nullptr;
    self->detachSound = params->detachSound;
    self->emptySoundHandle = nullptr;
    self->emptySound = params->emptySound;
    self->point = FindPoint(self);
    ForceState(self, kOffState);
    self->pointIsJoined = 0;
    return 1;
}

// 0x8260A358. As a vehicle breaks up it looks for what it let go of among the two halves.
void vehicleBlockDetacher_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockDetacher*>(object);
    const int32_t type = *static_cast<const int32_t*>(message);
    if (type == kObjMsgBanjoSceneVehicleBreakUp)
    {
        const auto* const parts = static_cast<const VehicleMessageBreakUp*>(message);
        if (self->detachedBlock)
        {
            if (HasBlock(parts->vehicle, self->detachedBlock))
                self->detachedVehicle = parts->vehicle;
            else if (HasBlock(parts->newVehicle, self->detachedBlock))
                self->detachedVehicle = parts->newVehicle;
        }
    }
    else if (type == kVehicleMsgVehicleRemoved)
    {
        Block_StopSound(self->vehicle, self, self->detachSoundHandle);
        Block_StopSound(self->vehicle, self, self->emptySoundHandle);
        self->detachedVehicle = nullptr;
        self->detachedBlock = nullptr;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8260A468
int32_t vehicleBlockDetacher_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                             int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40403;
    auto* const self = Detacher(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->detachSoundHandle = Block_MakeSound(vehicle, self->detachSound, vehicleBlock_PlaceSoundAtVehicle);
    self->emptySoundHandle = Block_MakeSound(vehicle, self->emptySound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x8260A508
void vehicleBlockDetacher_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Detacher(block);
    Block_DropSound(vehicle, self, self->detachSoundHandle);
    Block_DropSound(vehicle, self, self->emptySoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8260A578. A few steps after it let go it takes back a join that left the vehicle in one piece.
void vehicleBlockDetacher_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Detacher(block);
    if (self->point)
    {
        const bool joined = self->point->joinedBlock != nullptr;
        if (joined != (self->pointIsJoined != 0))
        {
            ForceState(self, joined ? kOnState : kOffState);
            self->pointIsJoined = joined;
        }
    }
    if (self->stepsUntilCheck)
    {
        if (--self->stepsUntilCheck == 0)
        {
            if (self->detachSoundHandle)
            {
                Block_PlayAtVehicle(vehicle, self, self->detachSoundHandle);
                self->soundPlays = 1;
            }
            if (Vehicle_BuildBlockGroups(vehicle) == 1)
            {
                if (self->detachedBlock && self->vehicle == self->detachedBlock->vehicle)
                    vehicleBlock_JoinNearbyPoints(self, self->detachedBlock);
                self->detachedBlock = nullptr;
            }
        }
    }
    else if (self->soundPlays && !Vehicle_IsBlockSoundPlaying(vehicle, self, self->detachSoundHandle))
    {
        self->soundPlays = 0;
    }
    if (HitByEmp(vehicle))
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x8260A900. Pushes the two vehicles apart once the block it let go of is on another.
void vehicleBlockDetacher_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Detacher(block);
    if (self->detachedBlock && self->detachedVehicle && self->detachedVehicle->rigidBody)
    {
        const Vec4 from = self->detachedBlock->transform.r[3];
        const Vec4 force = Scale(Vec3_Normalize(Sub(from, self->transform.r[3])), self->pushStrength);
        Push(self->detachedVehicle->rigidBody, dt, force, from);
        if (vehicle->rigidBody)
            Push(vehicle->rigidBody, dt, Scale(force, -1.0f), from);
        self->detachedBlock = nullptr;
        self->detachedVehicle = nullptr;
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x8260AAB8
void vehicleBlockDetacher_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    constexpr int32_t kWait = 4;
    auto* const self = Detacher(block);
    if (g_isOnline || HitByEmp(vehicle) || self->soundPlays)
        return;
    VehicleBlock* const joined = self->point ? self->point->joinedBlock : nullptr;
    if (!joined)
    {
        Block_PlayAtVehicle(vehicle, self, self->emptySoundHandle);
        return;
    }
    self->detachedBlock = joined;
    vehicleBlock_DisconnectFrom(joined, self, true);
    self->stepsUntilCheck = kWait;
}

// 0x8260AB68
int32_t vehicleBlockDetacher_CanFire(VehicleBlock* block, Entity* vehicle)
{
    const auto* const self = Detacher(block);
    if (HitByEmp(vehicle))
        return 2;
    return self->point && self->point->joinedBlock ? 3 : 0;
}

// 0x82606990. The Xbox gives its own 2064 bytes.
void vehicleBlockChameleon_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockChameleon);
    sizes->paramsSize = sizeof(VehicleBlockChameleonParams);
}

// 0x826069A8
const ObjectClass* VehicleBlockChameleon_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockChameleon_InitClass>();
}

// 0x826069F0
void vehicleBlockChameleon_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockChameleon_GetSize;
    table->init = vehicleBlockChameleon_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockChameleon_HandleMessage;
    table->attachToVehicle = vehicleBlockChameleon_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockChameleon_DetachFromVehicle;
    table->update = vehicleBlockChameleon_Update;
    table->onDriverLeft = vehicleBlock_OnDriverLeft;
    table->refill = vehicleBlockChameleon_Refill;
    table->fire = vehicleBlockChameleon_Fire;
    table->stopFire = ObjectClass_DoNothing;
    table->takeNetPair = vehicleBlockChameleon_TakeNetPair;
    table->fillNetPair = vehicleBlockChameleon_FillNetPair;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlockChameleon_CanFire;
}

// 0x82606AC8
int32_t vehicleBlockChameleon_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kFlag = 4;
    auto* const self = static_cast<VehicleBlockChameleon*>(object);
    const auto* const params = static_cast<const VehicleBlockChameleonParams*>(created);
    self->isOn = 0;
    self->charge = 1.0f;
    self->drainRate = 1.0f / params->chargeTime;
    self->rechargeRate = 1.0f / params->rechargeTime;
    self->onSoundHandle = nullptr;
    self->offSoundHandle = nullptr;
    self->rechargeSoundHandle = nullptr;
    self->onSound = params->onSound;
    self->offSound = params->offSound;
    self->rechargeSound = params->rechargeSound;
    for (int32_t i = 0; i < kLights; ++i)
    {
        self->lightOnSoundHandles[i] = nullptr;
        self->lightOffSoundHandles[i] = nullptr;
        self->lightOnSounds[i] = params->lightOnSounds[i];
        self->lightOffSounds[i] = params->lightOffSounds[i];
    }
    self->flags |= kFlag;
    SetLights(self, 1);
    self->needsRecharge = 0;
    return 1;
}

// 0x82606BC8
void vehicleBlockChameleon_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockChameleon*>(object);
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved)
    {
        Block_StopSound(self->vehicle, self, self->onSoundHandle);
        Block_StopSound(self->vehicle, self, self->offSoundHandle);
        Block_StopSound(self->vehicle, self, self->rechargeSoundHandle);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82606C80
int32_t vehicleBlockChameleon_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                              int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x50001;
    auto* const self = Chameleon(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->onSoundHandle = Block_MakeSound(vehicle, self->onSound, vehicleBlock_PlaceSoundAtVehicle);
    self->offSoundHandle = Block_MakeSound(vehicle, self->offSound, vehicleBlock_PlaceSoundAtVehicle);
    self->rechargeSoundHandle = Block_MakeSound(vehicle, self->rechargeSound, vehicleBlockChameleon_SetRechargeSliders);
    for (int32_t i = 0; i < kLights; ++i)
    {
        self->lightOnSoundHandles[i] = Block_MakeSound(vehicle, self->lightOnSounds[i], vehicleBlock_PlaceAndDuckSound);
        self->lightOffSoundHandles[i] = Block_MakeSound(vehicle, self->lightOffSounds[i], vehicleBlock_PlaceSoundAtVehicle);
    }
    return 1;
}

// 0x82606D98
void vehicleBlockChameleon_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Chameleon(block);
    vehicleBlockChameleon_TurnOff(self, vehicle, 0);
    Block_DropSound(vehicle, self, self->onSoundHandle);
    Block_DropSound(vehicle, self, self->offSoundHandle);
    Block_DropSound(vehicle, self, self->rechargeSoundHandle);
    for (int32_t i = 0; i < kLights; ++i)
    {
        Block_DropSound(vehicle, self, self->lightOnSoundHandles[i]);
        Block_DropSound(vehicle, self, self->lightOffSoundHandles[i]);
    }
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82606E78. A light goes out or comes on with each fifth of its charge.
void vehicleBlockChameleon_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Chameleon(block);
    vehicleBlock_Update(self, vehicle, dt);
    Block_TakeNetPair(self, vehicle);
    const float before = self->charge;
    if (self->isOn)
    {
        if (IsHeld(vehicle))
        {
            vehicleBlockChameleon_TurnOff(self, vehicle, 1);
        }
        else
        {
            if (!vehicle->keepsChameleonCharge)
                self->charge -= self->drainRate * dt;
            for (int32_t i = 0; i < kLights; ++i)
            {
                const float level = 1.0f - static_cast<float>(i + 1) * kLightStep;
                if (before > level && self->charge <= level)
                {
                    vehicleBlock_SetModelValue(self, static_cast<uint8_t>(i + 1), 0);
                    Block_PlayAtVehicle(vehicle, self, self->lightOffSoundHandles[i]);
                }
            }
            if (self->charge <= 0.0f)
            {
                self->charge = 0.0f;
                vehicleBlockChameleon_TurnOff(self, vehicle, 0);
            }
        }
    }
    else if (before < 1.0f)
    {
        self->charge += self->rechargeRate * dt;
        for (int32_t i = 0; i < kLights; ++i)
        {
            const float level = 1.0f - static_cast<float>(i) * kLightStep;
            if (before < level && self->charge >= level)
            {
                vehicleBlock_SetModelValue(self, static_cast<uint8_t>(i + 1), 1);
                Block_PlayAtVehicle(vehicle, self, self->lightOnSoundHandles[i]);
                Block_SetSlider(vehicle, self, self->lightOnSoundHandles[i], "editing_duck", vehicle->editingDuck);
            }
        }
        if (self->charge >= 1.0f)
        {
            self->charge = 1.0f;
            Block_StopSound(self->vehicle, self, self->rechargeSoundHandle);
        }
    }
    if (HitByEmp(vehicle))
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
}

// 0x82607140
void vehicleBlockChameleon_Refill(VehicleBlock* block, Entity*)
{
    FillUp(Chameleon(block));
}

// 0x826071A8
void vehicleBlockChameleon_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    vehicleBlockChameleon_TurnOn(block, vehicle);
}

// 0x826071F0
void vehicleBlockChameleon_TakeNetPair(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    auto* const self = Chameleon(block);
    if (pair[0])
    {
        if (self->isOn)
            return;
        FillUp(self);
        vehicleBlockChameleon_TurnOn(self, vehicle);
    }
    else if (self->isOn)
    {
        Vehicle_SetChameleon(vehicle, 0, 0);
        self->isOn = 0;
        FillUp(self);
        Block_StopSound(vehicle, self, self->onSoundHandle);
    }
}

// 0x826073A8
void vehicleBlockChameleon_FillNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = Chameleon(block)->isOn;
}

// 0x826071B0
int32_t vehicleBlockChameleon_CanFire(VehicleBlock* block, Entity* vehicle)
{
    const auto* const self = Chameleon(block);
    if (HitByEmp(vehicle))
        return 2;
    return !self->isOn && self->charge == 1.0f ? 3 : 0;
}

// 0x826073C0
void vehicleBlockChameleon_TurnOn(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Chameleon(block);
    if (self->isOn || self->charge != 1.0f || vehicle->isChameleonOn || HitByEmp(vehicle))
        return;
    self->isOn = 1;
    Vehicle_SetChameleon(vehicle, 1, 0);
    Block_StopSound(vehicle, self, self->offSoundHandle);
    Block_StopSound(vehicle, self, self->rechargeSoundHandle);
    Block_QueueAtVehicle(vehicle, self, self->onSoundHandle);
    self->needsRecharge = 1;
}

// 0x82607560
void vehicleBlockChameleon_SetRechargeSliders(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                              Vec4* position)
{
    Entity* const vehicle = block->vehicle;
    Block_SetSlider(vehicle, block, handle, "editing_duck", vehicle->editingDuck);
    SetChargeSlider(Chameleon(block), vehicle, handle);
    *position = vehicle->position;
}

// 0x82607608
int32_t vehicleBlockChameleon_TurnOff(VehicleBlock* block, Entity* vehicle, uint32_t unk)
{
    auto* const self = Chameleon(block);
    if (!self->isOn)
        return 0;
    self->isOn = 0;
    Vehicle_SetChameleon(vehicle, 0, unk);
    Block_StopSound(vehicle, self, self->onSoundHandle);
    Block_PlayAtVehicle(vehicle, self, self->offSoundHandle);
    vehicleBlockChameleon_StartRechargeSound(self, vehicle);
    return 1;
}

// 0x826076C0
void vehicleBlockChameleon_StartRechargeSound(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Chameleon(block);
    Block_StopSound(vehicle, self, self->onSoundHandle);
    if (!self->rechargeSoundHandle)
        return;
    Block_QueueAtVehicle(vehicle, self, self->rechargeSoundHandle);
    Vehicle_SetBlockSoundSlider(vehicle, self, self->rechargeSoundHandle, "editing_duck", vehicle->editingDuck, false);
    SetChargeSlider(self, vehicle, self->rechargeSoundHandle);
}

// 0x8261C9C8. The Xbox gives its own 1440 bytes.
void vehicleBlockSmokeSphere_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSmokeSphere);
    sizes->paramsSize = sizeof(VehicleBlockSmokeSphereParams);
}

// 0x8261C9E0
const ObjectClass* VehicleBlockSmokeSphere_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockSmokeSphere_InitClass>();
}

// 0x8261CA28
void vehicleBlockSmokeSphere_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockSmokeSphere_GetSize;
    table->init = vehicleBlockSmokeSphere_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockSmokeSphere_HandleMessage;
    table->attachToVehicle = vehicleBlockSmokeSphere_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockSmokeSphere_DetachFromVehicle;
    table->update = vehicleBlockSmokeSphere_Update;
    table->refill = ObjectClass_DoNothing;
    table->fire = vehicleBlockSmokeSphere_Fire;
    table->stopFire = vehicleBlockSmokeSphere_StopFire;
    table->takeNetPair = vehicleBlockSmokeSphere_TakeNetPair;
    table->fillNetPair = vehicleBlockSmokeSphere_FillNetPair;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlockSmokeSphere_CanFire;
}

// 0x8261CAE8
int32_t vehicleBlockSmokeSphere_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kRadiansPerSecond = 0.10471976f; // for one turn a minute
    auto* const self = static_cast<VehicleBlockSmokeSphere*>(object);
    const auto* const params = static_cast<const VehicleBlockSmokeSphereParams*>(created);
    self->effect = nullptr;
    self->effectAsset = params->effectAsset;
    self->effectTime = params->effectTime;
    self->rechargeTime = params->rechargeTime;
    self->timeLeft = 0.0f;
    self->effectOffset = Vec4{params->effectOffset[0], params->effectOffset[1], params->effectOffset[2], 0.0f};
    self->buttonIsHeld = 0;
    self->smokeSoundHandle = nullptr;
    self->smokeSound = params->smokeSound;
    self->rechargeSoundHandle = nullptr;
    self->rechargeSound = params->rechargeSound;
    self->rechargedSoundHandle = nullptr;
    self->rechargedSound = params->rechargedSound;
    self->spinBone = BoneOfRole(self, kFirstRole);
    self->spinAcceleration = params->spinAcceleration * kRadiansPerSecond;
    self->topSpinSpeed = params->topSpinSpeed * kRadiansPerSecond;
    self->spinDeceleration = params->spinDeceleration * kRadiansPerSecond;
    self->spinSpeed = 0.0f;
    self->spinAngle = 0.0f;
    return 1;
}

// 0x8261CC08
void vehicleBlockSmokeSphere_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockSmokeSphere*>(object);
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved)
    {
        Block_StopSound(self->vehicle, self, self->smokeSoundHandle);
        Block_StopSound(self->vehicle, self, self->rechargeSoundHandle);
        Block_StopSound(self->vehicle, self, self->rechargedSoundHandle);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261CCA0
int32_t vehicleBlockSmokeSphere_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                      int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x50001;
    auto* const self = SmokeSphere(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->smokeSoundHandle = Block_MakeSound(vehicle, self->smokeSound, vehicleBlock_PlaceSoundAtVehicle);
    self->rechargeSoundHandle = Block_MakeSound(vehicle, self->rechargeSound, vehicleBlockSmokeSphere_UpdateRechargeProp);
    self->rechargedSoundHandle = Block_MakeSound(vehicle, self->rechargedSound, vehicleBlock_PlaceAndDuckSound);
    return 1;
}

// 0x8261CD68
void vehicleBlockSmokeSphere_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = SmokeSphere(block);
    if (self->effect)
        vehicleBlockSmokeSphere_RemoveSmoke(self, world);
    Block_DropSound(vehicle, self, self->smokeSoundHandle);
    Block_DropSound(vehicle, self, self->rechargeSoundHandle);
    Block_DropSound(vehicle, self, self->rechargedSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8261CE08
void vehicleBlockSmokeSphere_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = SmokeSphere(block);
    GameWorld* const world = vehicle->world;
    if (self->timeLeft == 0.0f)
    {
        if (!HitByEmp(vehicle) && self->buttonIsHeld)
            StartSmoking(self, vehicle);
    }
    else
    {
        self->timeLeft -= dt;
        if (self->timeLeft <= 0.0f)
        {
            self->timeLeft = 0.0f;
            vehicleBlockSmokeSphere_PlayRechargedSound(self, vehicle);
        }
        const float shown = self->timeLeft <= self->rechargeTime ? 1.0f - self->timeLeft / self->rechargeTime
                                                         : (self->timeLeft - self->rechargeTime) / self->effectTime;
        if (self->model && world->effectManager)
        {
            if (const EffectInstance* const smoke = LocatorList_FindInstanceByName(&self->model->effects, "internalSmoke"))
                smoke->ownerEffect->strength = std::min(std::max(shown, 0.0f), 1.0f);
        }
    }
    if (self->effect)
    {
        if (IsHeld(vehicle))
        {
            vehicleBlockSmokeSphere_RemoveSmoke(self, world);
        }
        else
        {
            Vec4 position, direction;
            vehicleBlockSmokeSphere_GetSmokePlacement(self, &position, &direction);
            Effect* const effect = self->effect->instance->ownerEffect;
            effect->position = position;
            effect->placedPosition = position;
            effect->axis = direction;
            effect->placedAxis = direction;
        }
    }
    if (self->spinBone != kNoBone)
    {
        if (self->effect)
        {
            if (self->spinSpeed < self->topSpinSpeed)
                self->spinSpeed = std::fmin(self->spinAcceleration * dt + self->spinSpeed, self->topSpinSpeed);
        }
        else if (self->spinSpeed > 0.0f)
        {
            self->spinSpeed = std::fmax(self->spinSpeed - self->spinDeceleration * dt, 0.0f);
        }
        if (self->spinSpeed != 0.0f)
            self->spinAngle = WrapAngle(self->spinSpeed * dt + self->spinAngle);
        vehicleBlock_TurnBone(self, static_cast<uint32_t>(self->spinBone), kAxisZ, self->spinAngle);
    }
    if (HitByEmp(vehicle))
        vehicleBlock_SpawnEMPSmoke(self, world);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x8261D0D0
void vehicleBlockSmokeSphere_Fire(VehicleBlock* block, Entity*, int32_t)
{
    SmokeSphere(block)->buttonIsHeld = 1;
}

// 0x8261D0E0
void vehicleBlockSmokeSphere_StopFire(VehicleBlock* block, Entity*, int32_t)
{
    SmokeSphere(block)->buttonIsHeld = 0;
}

// 0x8261D128
void vehicleBlockSmokeSphere_TakeNetPair(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    auto* const self = SmokeSphere(block);
    if (!vehicle->world)
        return;
    if (!pair[0])
        vehicleBlockSmokeSphere_RemoveSmoke(self, vehicle->world);
    else if (self->timeLeft == 0.0f)
        StartSmoking(self, vehicle);
}

// 0x8261D1E0
void vehicleBlockSmokeSphere_FillNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = SmokeSphere(block)->buttonIsHeld;
}

// 0x8261D0F0
int32_t vehicleBlockSmokeSphere_CanFire(VehicleBlock* block, Entity* vehicle)
{
    if (HitByEmp(vehicle))
        return 2;
    return SmokeSphere(block)->timeLeft == 0.0f ? 3 : 0;
}

// 0x8261D1F8
void vehicleBlockSmokeSphere_GetSmokePlacement(const VehicleBlock* block, Vec4* position, Vec4* direction)
{
    const auto* const self = static_cast<const VehicleBlockSmokeSphere*>(block);
    const Vec4 rotation = Rotation(self);
    *position = Add(self->transform.r[3], Quat_Rotate(rotation, self->effectOffset));
    *direction = Quat_Rotate(rotation, kAxisZ);
}

// 0x8261D578
void vehicleBlockSmokeSphere_OnSmokeEnded(Effect* effect, void* context)
{
    auto* const self = static_cast<VehicleBlockSmokeSphere*>(context);
    Entity* const vehicle = self->vehicle;
    if (self->effect == effect)
        self->effect = nullptr;
    Block_StopSound(vehicle, self, self->smokeSoundHandle);
    if (!self->rechargeSoundHandle)
        return;
    Block_QueueAtVehicle(vehicle, self, self->rechargeSoundHandle);
    Vehicle_SetBlockSoundSlider(vehicle, self, self->rechargeSoundHandle, "editing_duck", vehicle->editingDuck, false);
    Block_SetRechargeSlider(vehicle, self, self->rechargeSoundHandle, self->timeLeft, self->rechargeTime);
}

// 0x8261D688
void vehicleBlockSmokeSphere_SpawnSmoke(VehicleBlock* block, GameWorld* world)
{
    auto* const self = SmokeSphere(block);
    Vec4 position, direction;
    vehicleBlockSmokeSphere_GetSmokePlacement(self, &position, &direction);
    self->effect = World_SpawnEffect(world, &self->effectAsset, &position, self->effectTime, &direction, nullptr,
                                     vehicleBlockSmokeSphere_OnSmokeEnded, self);
    self->timeLeft = self->rechargeTime + self->effectTime;
    if (!world->effectManager || !self->model)
        return;
    const uint32_t now = std::bit_cast<uint32_t>(world->clock.time);
    ForSmokeLocators(self, [now](EffectInstance* locator) { locator->SetParameter(kStartTime, now); });
}

// 0x8261D770
void vehicleBlockSmokeSphere_UpdateRechargeProp(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                                Vec4* position)
{
    const auto* const self = SmokeSphere(block);
    const Entity* const vehicle = block->vehicle;
    Block_SetSlider(vehicle, block, handle, "editing_duck", vehicle->editingDuck);
    Block_SetRechargeSlider(vehicle, block, handle, self->timeLeft, self->rechargeTime);
    *position = vehicle->position;
}

// 0x8261D828
void vehicleBlockSmokeSphere_PlayRechargedSound(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = SmokeSphere(block);
    Block_StopSound(vehicle, self, self->smokeSoundHandle);
    if (!Vehicle_IsBlockSoundPlaying(vehicle, self, self->rechargeSoundHandle))
        return;
    Block_StopSound(vehicle, self, self->rechargeSoundHandle);
    Block_QueueAtVehicle(vehicle, self, self->rechargedSoundHandle);
    Vehicle_SetBlockSoundSlider(vehicle, self, self->rechargedSoundHandle, "editing_duck", vehicle->editingDuck, false);
}

// 0x8261D8F8
void vehicleBlockSmokeSphere_RemoveSmoke(VehicleBlock* block, GameWorld* world)
{
    auto* const self = SmokeSphere(block);
    if (!self->effect)
        return;
    EffectManager_RemoveEffect(world->effectManager, self->effect);
    self->effect = nullptr;
    if (world->effectManager)
    {
        ForSmokeLocators(self, [](EffectInstance* locator) {
            locator->ownerEffect->isActive = 0;
            Effect_RecordDeactivate(locator->ownerEffect);
        });
    }
    self->timeLeft = self->rechargeTime;
}

// 0x82618B08. The Xbox gives its own 1296 bytes.
void VehicleBlockReplenisher_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockReplenisher);
    sizes->paramsSize = sizeof(VehicleBlockReplenisherParams);
}

// 0x82618B20
const ObjectClass* VehicleBlockReplenisher_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockReplenisher_GetSize;
        table->init = VehicleBlockReplenisher_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = vehicleBlock_HandleMessage;
        table->attachToVehicle = VehicleBlockReplenisher_AttachToVehicle;
        table->detachFromVehicle = VehicleBlockReplenisher_DetachFromVehicle;
        table->update = VehicleBlockReplenisher_Update;
        table->refill = VehicleBlockReplenisher_Refill;
    }>();
}

// 0x82618BC8
int32_t VehicleBlockReplenisher_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kPercent = 0.01f;
    auto* const self = static_cast<VehicleBlockReplenisher*>(object);
    const auto* const params = static_cast<const VehicleBlockReplenisherParams*>(created);
    self->refillShare = params->refillShare * kPercent;
    self->startBelowShare = params->startBelowShare * kPercent;
    self->unk488 = params->unk3C8;
    self->turnTimeLeft = 0.0f;
    self->unk490 = 3;
    self->givesAmmo = 0;
    self->givesFuel = 0;
    self->soundHandle = nullptr;
    self->sound = params->sound;
    self->firstBone = {static_cast<uint16_t>(BoneOfRole(self, kFirstRole)), 'x', 0.0f, 0.0f};
    self->secondBone = {static_cast<uint16_t>(BoneOfRole(self, kSecondRole)), 'y', 0.0f, 0.0f};
    self->bonesTurn = 0;
    Block_ChangeState(self, kOffState, kLockUntilDone);
    return 1;
}

// 0x82618DE0
int32_t VehicleBlockReplenisher_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                      int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 1;
    auto* const self = Replenisher(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->soundHandle = Block_MakeSound(vehicle, self->sound, vehicleBlock_PlaceAndDuckSound);
    if (Block_KeepAnimPlayer(self))
    {
        Block_HookBone(self, self->firstBone.bone, kReplenisherBoneHook, &self->firstBone);
        Block_HookBone(self, self->secondBone.bone, kReplenisherBoneHook, &self->secondBone);
    }
    ++vehicle->replenisherCount;
    return 1;
}

// 0x82618EB0
void VehicleBlockReplenisher_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Replenisher(block);
    if (!self->animPlayer)
        self->animPlayer = AnimPlayer_Create(self->model);
    if (self->animPlayer)
    {
        Block_UnhookBone(self, self->firstBone.bone);
        Block_UnhookBone(self, self->secondBone.bone);
    }
    Block_DropSound(vehicle, self, self->soundHandle);
    --vehicle->replenisherCount;
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82618F70. Gives ammo and fuel back, half as fast when it does both.
void VehicleBlockReplenisher_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kFuel = 0;
    constexpr int32_t kAmmo = 1;
    auto* const self = Replenisher(block);
    const bool ammo = Wants(self, vehicle->resourcesLeft[kAmmo], vehicle->ammoCapacity, self->givesAmmo != 0);
    const bool fuel = Wants(self, vehicle->resourcesLeft[kFuel], vehicle->fuelCapacity, self->givesFuel != 0);
    if (ammo || fuel)
    {
        const float share = self->refillShare * dt * (ammo && fuel ? 0.5f : 1.0f);
        if (ammo)
            vehicle->resourcesLeft[kAmmo] = std::fmin(share * vehicle->ammoCapacity + vehicle->resourcesLeft[kAmmo], vehicle->ammoCapacity);
        if (fuel)
            vehicle->resourcesLeft[kFuel] = std::fmin(share * vehicle->fuelCapacity + vehicle->resourcesLeft[kFuel], vehicle->fuelCapacity);
        self->turnTimeLeft = 1.0f;
    }
    else if (self->turnTimeLeft > 0.0f)
    {
        self->turnTimeLeft -= dt;
    }
    self->givesAmmo = ammo;
    self->givesFuel = fuel;
    vehicle->showsAmmoReplenish = ammo;
    vehicle->showsFuelReplenish = fuel;
    VehicleBlockReplenisher_UpdateBones(self, dt);
    const bool plays = Vehicle_IsBlockSoundPlaying(vehicle, self, self->soundHandle);
    if (self->turnTimeLeft <= 0.0f)
    {
        if (plays)
            Block_StopSound(vehicle, self, self->soundHandle);
    }
    else if (!plays)
    {
        Block_PlayAtVehicle(vehicle, self, self->soundHandle);
        Block_SetSlider(vehicle, self, self->soundHandle, "editing_duck", vehicle->editingDuck);
    }
    if (HitByEmp(vehicle))
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x826191A8
void VehicleBlockReplenisher_Refill(VehicleBlock* block, Entity*)
{
    Replenisher(block)->turnTimeLeft = 0.0f;
}

// 0x826191B8
void VehicleBlockReplenisher_UpdateBones(VehicleBlock* block, float dt)
{
    constexpr float kSpeedUp = 2.0943952f;
    constexpr float kTopSpeed = 6.2831855f;
    auto* const self = Replenisher(block);
    const bool turns = self->turnTimeLeft > 0.0f;
    if (turns != (self->bonesTurn != 0))
    {
        ForceState(self, turns ? kOnState : kOffState);
        self->bonesTurn = turns;
    }
    for (VehicleBlockReplenisherBone* const bone : {&self->firstBone, &self->secondBone})
    {
        bone->speed = turns ? std::fmin(dt * kSpeedUp + bone->speed, kTopSpeed)
                            : std::fmax(bone->speed - dt * kSpeedUp, 0.0f);
        bone->angle = WrapAngle(bone->speed * dt + bone->angle);
    }
}

// 0x82614280. The Xbox gives its own 1536 bytes.
void vehicleBlockLiquidSquirter_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockLiquidSquirter);
    sizes->paramsSize = sizeof(VehicleBlockLiquidSquirterParams);
}

// 0x82614298
const ObjectClass* VehicleBlockLiquidSquirter_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockLiquidSquirter_InitClass>();
}

// 0x826142E0
void vehicleBlockLiquidSquirter_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockLiquidSquirter_GetSize;
    table->init = vehicleBlockLiquidSquirter_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockLiquidSquirter_HandleMessage;
    table->attachToVehicle = vehicleBlockLiquidSquirter_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockLiquidSquirter_DetachFromVehicle;
    table->update = vehicleBlockLiquidSquirter_Update;
    table->secondUpdate = vehicleBlockLiquidSquirter_SecondUpdate;
    table->enterWorld = vehicleBlock_EnterWorld;
    table->leaveWorld = vehicleBlock_LeaveWorld;
    table->addShapes = vehicleBlock_AddShapes;
    table->refill = vehicleBlockLiquidSquirter_Refill;
    table->fire = vehicleBlockLiquidSquirter_Fire;
    table->stopFire = vehicleBlockLiquidSquirter_StopFire;
    table->takeNetPair = vehicleBlock_TakeNetPairAsSwitch<VehicleBlockLiquidSquirter>;
    table->fillNetPair = vehicleBlockLiquidSquirter_FillNetPair;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlockLiquidSquirter_CanFire;
}

// 0x826143E0
int32_t vehicleBlockLiquidSquirter_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockLiquidSquirter*>(object);
    const auto* const params = static_cast<const VehicleBlockLiquidSquirterParams*>(created);
    self->minSquirtTime = params->minSquirtTime;
    self->tankTime = params->tankTime;
    self->drainRate = 1.0f / params->tankTime;
    self->tankShowTime = params->tankShowTime;
    self->shownFillRate = 1.0f / params->tankShowTime;
    self->isInFlubber = 0;
    self->squirtTime = 0.0f;
    self->reach = params->reach;
    self->hitRadius = params->hitRadius;
    self->shownLiquid = 1.0f;
    self->liquid = 1.0f;
    self->unk480 = params->unk3CC;
    self->squirtSoundHandle = nullptr;
    self->fillSoundHandle = nullptr;
    self->landSoundHandle = nullptr;
    self->emptySoundHandle = nullptr;
    self->squirtSound = params->squirtSound;
    self->fillSound = params->fillSound;
    self->landSound = params->landSound;
    self->emptySound = params->emptySound;
    self->tankEffect = LocatorList_FindByName(&self->model->effects, "liquidTank");
    self->tankInstance = self->tankEffect ? self->tankEffect->instance : nullptr; // the Xbox reads through a null one
    return 1;
}

// 0x826144F0
void vehicleBlockLiquidSquirter_HandleMessage(Object* object, void* message)
{
    constexpr float kLandedTime = 0.2f;
    auto* const self = static_cast<VehicleBlockLiquidSquirter*>(object);
    Entity* const vehicle = self->vehicle;
    switch (*static_cast<const int32_t*>(message))
    {
    case kVehicleMsgInFlubber:
        self->isInFlubber = 1;
        break;
    case kVehicleMsgVehicleRemoved:
        Block_StopSound(vehicle, self, self->squirtSoundHandle);
        Block_StopSound(vehicle, self, self->fillSoundHandle);
        Block_StopSound(vehicle, self, self->landSoundHandle);
        break;
    case kBlockMsgProjectileExploded:
        if (self->landSoundHandle)
        {
            const Vec4& where = static_cast<const BlockMessageProjectileExploded*>(message)->position;
            Vehicle_PlayBlockSound(vehicle, self, self->landSoundHandle, true, &where);
            self->landPosition = where;
        }
        self->landSoundTimeLeft = kLandedTime;
        break;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x826145E8
int32_t vehicleBlockLiquidSquirter_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                         int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x150013;
    auto* const self = Squirter(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->squirtSoundHandle = Block_MakeSound(vehicle, self->squirtSound, vehicleBlock_PlaceSoundAtVehicle);
    self->fillSoundHandle = Block_MakeSound(vehicle, self->fillSound, vehicleBlock_PlaceSoundAtVehicle);
    self->landSoundHandle = Block_MakeSound(vehicle, self->landSound, vehicleBlockLiquidSquirter_PlaceLandSound);
    self->emptySoundHandle = Block_MakeSound(vehicle, self->emptySound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x826146D8
void vehicleBlockLiquidSquirter_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Squirter(block);
    Block_DropSound(vehicle, self, self->squirtSoundHandle);
    Block_DropSound(vehicle, self, self->fillSoundHandle);
    Block_DropSound(vehicle, self, self->landSoundHandle);
    Block_DropSound(vehicle, self, self->emptySoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82614B90. Water, or flubber, fills it.
void vehicleBlockLiquidSquirter_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr uint8_t kInWater = 1;
    auto* const self = Squirter(block);
    Block_TakeNetPair(self, vehicle);
    if ((vehicle->probeIdFlags[static_cast<uint8_t>(self->id)] & kInWater) != 0 || GroupIsWater(vehicle) || self->isInFlubber)
        self->liquid = 1.0f;
    vehicleBlockLiquidSquirter_UpdateLiquidEffect(vehicle, self);
    vehicleBlockLiquidSquirter_UpdateTank(vehicle, self);
    if (self->landSoundTimeLeft != 0.0f)
    {
        self->landSoundTimeLeft = std::fmax(self->landSoundTimeLeft - vehicle->frameTime, 0.0f);
        if (self->landSoundTimeLeft == 0.0f)
            Block_StopSound(vehicle, self, self->landSoundHandle);
    }
    self->isInFlubber = 0;
    if (HitByEmp(vehicle))
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x82614780. Tells all in the way of the liquid that it hit them, but the player's avatar and the vehicle.
void vehicleBlockLiquidSquirter_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr uint32_t kMask = 4;
    auto* const self = Squirter(block);
    if (self->liquidEffect && self->switchState)
    {
        const Vec4 down = Quat_Rotate(Rotation(self), kAxisY);
        const Vec4 from = MulAdd(down, -self->hitRadius, self->liquidEffect->placedPosition);
        Vec4 to = MulAdd(self->liquidEffect->placedAxis, self->reach, from);
        projectile::Query query(vehicle->world);
        query.Ignore(static_cast<Entity*>(vehicle->world->background));
        query.Ignore(self->vehicle);
        WorldQuery_SphereCast(query.entry, &from, &to, self->hitRadius, kMask, 0, 0, 0);
        const int32_t count = query.entry->resultCount;
        for (int32_t i = 0; i < count; ++i)
        {
            WorldMessageHitByLiquid message{};
            message.type = kObjMsgAvatarHitByLiquid;
            projectile::Send(projectile::HitEntity(query.entry->results[i]), &message);
        }
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x82614D50
void vehicleBlockLiquidSquirter_Refill(VehicleBlock* block, Entity*)
{
    auto* const self = Squirter(block);
    self->shownLiquid = 0.0f;
    self->liquid = 0.0f;
}

// 0x82614D68
void vehicleBlockLiquidSquirter_Fire(VehicleBlock* block, Entity*, int32_t)
{
    Squirter(block)->switchState = 1;
}

// 0x82614D78
void vehicleBlockLiquidSquirter_StopFire(VehicleBlock* block, Entity*, int32_t)
{
    Squirter(block)->switchState = 0;
}

// 0x82614D88
int32_t vehicleBlockLiquidSquirter_CanFire(VehicleBlock* block, Entity* vehicle)
{
    if (HitByEmp(vehicle))
        return 2;
    return Squirter(block)->liquid <= 0.0f ? 0 : 3;
}

// 0x82614DD0
void vehicleBlockLiquidSquirter_FillNetPair(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    const auto* const self = Squirter(block);
    pair[1] = 0;
    if (Block_IsLocal(reinterpret_cast<const Object*>(vehicle)))
        pair[0] = self->liquid > 0.0f && self->switchState && !HitByEmp(vehicle);
    else
        pair[0] = self->switchState;
}

// 0x82614E68. It keeps squirting for at least minSquirtTime; another machine's never runs dry.
void vehicleBlockLiquidSquirter_UpdateLiquidEffect(Entity* vehicle, VehicleBlock* block)
{
    constexpr uint32_t kReady = 1;
    auto* const self = Squirter(block);
    if (!self->liquidEffect)
        self->liquidEffect = LocatorList_FindByName(&self->model->effects, "liquidEffect");
    bool ready = self->liquid > 0.0f;
    if (g_isOnline && !Block_IsLocal(reinterpret_cast<const Object*>(vehicle)))
        ready = true;
    self->flags = ready ? self->flags | kReady : self->flags & ~kReady;
    if (HitByEmp(vehicle))
    {
        self->squirtTime = 0.0f;
        ready = false;
    }
    const float step = vehicle->frameTime;
    if (self->switchState && self->squirtTime == 0.0f && !ready)
    {
        self->switchState = 0;
        Block_PlayAtBlock(vehicle, self, self->emptySoundHandle);
    }
    else if (self->switchState && ready)
    {
        Block_PlayAtBlock(vehicle, self, self->squirtSoundHandle);
        UseLiquid(self, step);
        ShowLiquid(self, true);
    }
    else if (self->squirtTime <= 0.0f || self->squirtTime >= self->minSquirtTime)
    {
        self->squirtTime = 0.0f;
        Block_StopSound(vehicle, self, self->squirtSoundHandle);
        ShowLiquid(self, false);
    }
    else
    {
        UseLiquid(self, step);
    }
}

// 0x826150E8. The tank follows what is left, with a sound as it fills.
void vehicleBlockLiquidSquirter_UpdateTank(Entity* vehicle, VehicleBlock* block)
{
    auto* const self = Squirter(block);
    const float step = vehicle->frameTime * self->shownFillRate;
    if (self->shownLiquid > self->liquid)
    {
        self->shownLiquid = std::fmax(self->shownLiquid - step, self->liquid);
    }
    else if (self->shownLiquid < self->liquid)
    {
        self->shownLiquid += step;
        if (self->shownLiquid > self->liquid)
        {
            self->shownLiquid = self->liquid;
            Block_StopSound(vehicle, self, self->fillSoundHandle);
        }
        else
        {
            Block_PlayAtBlock(vehicle, self, self->fillSoundHandle);
            Block_SetSlider(vehicle, self, self->fillSoundHandle, "water_squirter_refill_amount", self->shownLiquid);
        }
    }
    if (!vehicle->world->effectManager || !self->model || !self->tankEffect)
        return;
    self->tankEffect->firstViewportAlpha = vehicle->firstChameleonOpacity;
    self->tankEffect->secondViewportAlpha = vehicle->secondChameleonOpacity;
    if (!Block_IsReplaying())
        self->tankInstance->SetParameter(kFillLevel, std::bit_cast<uint32_t>(self->shownLiquid));
}

// 0x82615290
void vehicleBlockLiquidSquirter_PlaceLandSound(BlockSoundHandle*, int32_t, VehicleBlock* block,
                                                            Vec4* position)
{
    *position = Squirter(block)->landPosition;
}
