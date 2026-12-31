#include "game/vehicle_block_shield.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "core/array.h"
#include "game/anim_player.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_core.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kRoleSpin = 77;
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kLights = 6; // the model values that show its charge
constexpr int32_t kTurningState = 1;
constexpr int32_t kStillState = 3;
constexpr uint32_t kEnergyShieldEffect = 15; // the effect manager's type

// What the shield effect's SetParameter takes.
constexpr int32_t kEffectSize = 10;
constexpr int32_t kEffectCharge = 16;
constexpr int32_t kEffectBreak = 17;

class EnergyShieldBoneHook final : public AnimBoneHook
{
public:
    // 0x8260CFA8
    void PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        Matrix44 move, rotation, own;
        Matrix_Translation(&move, local->r[3].x, local->r[3].y, local->r[3].z);
        Matrix_RotationAxis(&rotation, 'y', *static_cast<const float*>(context));
        Matrix_MultiplyReversed(&move, &rotation, &own);
        Matrix_MultiplyReversed(parent, &own, out);
    }
};
const EnergyShieldBoneHook kEnergyShieldBoneHook{}; // 0x82D9F5A0

VehicleBlockEnergyShield* Shield(VehicleBlock* block)
{
    return static_cast<VehicleBlockEnergyShield*>(block);
}

void AddCharged(Entity* vehicle, VehicleBlock* block)
{
    *static_cast<VehicleBlock**>(Array_Push(&vehicle->chargedShields)) = block;
}

void RemoveCharged(Entity* vehicle, const VehicleBlock* block)
{
    Array* const shields = vehicle->chargedShields;
    for (uint32_t i = 0; i < Array_Count(shields);)
    {
        auto* const entry = reinterpret_cast<VehicleBlock**>(shields->begin) + i;
        if (*entry == block)
            Array_RemoveElement(shields, entry);
        else
            ++i;
    }
}
} // namespace

// 0x8260C258. The Xbox gives its own 1264 bytes.
void vehicleBlockEnergyShield_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockEnergyShield);
    sizes->paramsSize = sizeof(VehicleBlockEnergyShieldParams);
}

// 0x8260C270
const ObjectClass* vehicleBlockEnergyShield_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockEnergyShield_InitClass>();
}

// 0x8260C2B8. 0x8260C708, the Refill there, only jumps to vehicleBlockEnergyShield_RestoreCharge.
void vehicleBlockEnergyShield_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockEnergyShield_GetSize;
    table->init = vehicleBlockEnergyShield_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockEnergyShield_HandleMessage;
    table->attachToVehicle = vehicleBlockEnergyShield_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockEnergyShield_DetachFromVehicle;
    table->update = vehicleBlockEnergyShield_Update;
    table->refill = vehicleBlockEnergyShield_RestoreCharge;
    table->takeNetPair = vehicleBlockEnergyShield_TakeNetPair;
    table->fillNetPair = vehicleBlockEnergyShield_FillNetPair;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->fireRemotely = vehicleBlockEnergyShield_FireRemotely;
}

// 0x8260C370
int32_t vehicleBlockEnergyShield_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kTurn = 6.2831855f;
    auto* const self = static_cast<VehicleBlockEnergyShield*>(object);
    const auto* const params = static_cast<const VehicleBlockEnergyShieldParams*>(created);
    self->player = nullptr;
    self->charge = params->fullCharge;
    self->fullCharge = params->fullCharge;
    self->hitSoundHandle = nullptr;
    self->passesFlaggedDamage = params->passesFlaggedDamage;
    self->hitSound = params->hitSound;
    for (int32_t i = 0; i < kLights; ++i)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(i), 1);
    Block_ChangeState(self, kStillState, 3);
    self->topSpinSpeed = params->spinRate * kTurn;
    self->spinAcceleration = self->topSpinSpeed / params->spinUpTime;
    self->spinDeceleration = self->topSpinSpeed / params->spinDownTime;
    const uint8_t* const roles = Block_BoneRoles(self);
    self->spinBone = static_cast<int16_t>(roles ? roles[kRoleSpin] : kNoBone);
    self->spinAngle = 0.0f;
    self->spinSpeed = 0.0f;
    self->spinTimeLeft = 0.0f;
    return 1;
}

// 0x8260C578
void vehicleBlockEnergyShield_HandleMessage(Object* object, void* message)
{
    if (*static_cast<const int32_t*>(message) == kObjMsgBanjoVehicleDamaged)
    {
        const auto* const damaged = static_cast<const WorldMessageVehicleDamaged*>(message);
        vehicleBlockEnergyShield_AbsorbDamage(static_cast<VehicleBlock*>(object), damaged->vehicle,
                                              damaged->damage, static_cast<int32_t>(damaged->damageFlags));
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8260C5D8
int32_t vehicleBlockEnergyShield_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                                 int32_t rotation, uint32_t* shift, uint32_t flags)
{
    if (!vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | 0x10001))
        return 0;
    auto* const self = Shield(block);
    self->player = vehicle->ownerPlayer;
    ++vehicle->shieldCount;
    if (self->charge > 0.0f)
    {
        AddCharged(vehicle, self);
        vehicle->activeShield = self;
    }
    else
    {
        vehicle->activeShield = nullptr;
    }
    if (Block_KeepAnimPlayer(self) && self->spinBone != kNoBone)
    {
        if (Block_IsReplaying())
            Block_HookBone(self, static_cast<uint32_t>(self->spinBone), kAnimBoneHook, self);
        else
            Block_HookBone(self, static_cast<uint32_t>(self->spinBone), kEnergyShieldBoneHook, &self->spinAngle);
    }
    self->hitSoundHandle = Block_MakeSound(vehicle, self->hitSound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x8260C710
void vehicleBlockEnergyShield_DetachFromVehicle(VehicleBlock* block, Entity* vehicle,
                                                GameWorld* world)
{
    auto* const self = Shield(block);
    RemoveCharged(vehicle, self);
    vehicle->activeShield = nullptr;
    --vehicle->shieldCount;
    if (!self->animPlayer)
        self->animPlayer = AnimPlayer_Create(self->model);
    if (self->spinBone != kNoBone)
        Block_UnhookBone(self, static_cast<uint32_t>(self->spinBone));
    Block_DropSound(vehicle, self, self->hitSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8260C7F0. An EMP takes it off the vehicle's charged ones; after a hit its bone turns for a while, slower with
// less charge.
void vehicleBlockEnergyShield_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kLeastShare = 0.025f;
    auto* const self = Shield(block);
    Block_TakeNetPair(self, vehicle);
    if (vehicle->vehicleFlags & kHitByEmp)
    {
        if (Vehicle_HasEnergyShield(vehicle, self))
        {
            RemoveCharged(vehicle, self);
            vehicle->activeShield = nullptr;
        }
    }
    else if (self->charge > 0.0f && !Vehicle_HasEnergyShield(vehicle, self))
    {
        AddCharged(vehicle, self);
        vehicle->activeShield = nullptr;
    }

    const float share = self->charge / self->fullCharge;
    float speed = 0.0f;
    if (self->spinTimeLeft > 0.0f)
    {
        speed = self->topSpinSpeed * share;
        if (self->spinTimeLeft > dt)
        {
            self->spinTimeLeft -= dt;
        }
        else
        {
            self->spinTimeLeft = 0.0f;
            vehicleBlock_SetAnimMode(self, 0);
            Block_ChangeState(self, kStillState, 3);
        }
    }
    const float change = std::max(share, kLeastShare) * dt;
    if (self->spinSpeed < speed)
        self->spinSpeed = std::min(change * self->spinAcceleration + self->spinSpeed, speed);
    else if (self->spinSpeed > speed)
        self->spinSpeed = std::max(self->spinSpeed - change * self->spinDeceleration, speed);

    self->spinAngle = WrapAngle(dt * self->spinSpeed + self->spinAngle);
    if (self->spinBone != kNoBone)
        vehicleBlock_TurnBone(self, static_cast<uint32_t>(self->spinBone), kAxisZ, self->spinAngle);
    if (vehicle->vehicleFlags & kHitByEmp)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x8260CB98
void vehicleBlockEnergyShield_TakeNetPair(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    if (pair[0])
        vehicleBlockEnergyShield_RestoreCharge(block, vehicle);
    else
        Shield(block)->charge = 0.0f;
}

// 0x8260CBB8
void vehicleBlockEnergyShield_FillNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[0] = Shield(block)->charge > 0.0f;
    pair[1] = 0;
}

// 0x8260CBE8
void vehicleBlockEnergyShield_FireRemotely(VehicleBlock*, Entity* vehicle)
{
    constexpr float kDamage = 5.0f;
    Vehicle_ShowShieldHit(vehicle, vehicle->world, kDamage);
}

// 0x8260CC08
void vehicleBlockEnergyShield_RestoreCharge(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Shield(block);
    self->charge = self->fullCharge;
    if (!Vehicle_HasEnergyShield(vehicle, self))
        AddCharged(vehicle, self);
    vehicle->activeShield = self->charge > 0.0f ? self : nullptr;
    for (int32_t i = 0; i < kLights; ++i)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(i), 1);
}

// 0x8260CCA8. Its lights go out with the charge, and the more damage the longer its bone turns.
void vehicleBlockEnergyShield_AbsorbDamage(VehicleBlock* shield, Entity* vehicle, float damage, int32_t damageFlags)
{
    constexpr float kLightSteps = 7.0f;
    constexpr float kTimeForDamage = 0.25f;
    constexpr float kMostTime = 3.0f;
    auto* const self = Shield(shield);
    if (self->passesFlaggedDamage && (damageFlags & 1))
        return;
    const float before = self->charge;
    self->charge = before - damage;
    Block_PlayAtVehicle(vehicle, self, self->hitSoundHandle);
    Vehicle_ShowShieldHit(vehicle, vehicle->world, damage);
    if (self->charge <= 0.0f)
    {
        self->charge = 0.0f;
        RemoveCharged(vehicle, self);
        vehicle->activeShield = nullptr;
        if (vehicle->shieldEffectInstance)
            vehicle->shieldEffectInstance->SetParameter(kEffectBreak, 0);
    }

    const float whole = 1.0f / self->fullCharge;
    const int32_t litBefore = std::min(static_cast<int32_t>(before * kLightSteps * whole), kLights);
    const int32_t lit = std::min(static_cast<int32_t>(self->charge * kLightSteps * whole), kLights);
    for (int32_t i = lit; i < litBefore; ++i)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(i), 0);

    if (self->spinTimeLeft == 0.0f)
    {
        vehicleBlock_SetAnimMode(self, 0);
        Block_ChangeState(self, kTurningState, 3);
    }
    self->spinTimeLeft = std::min(damage * kTimeForDamage + self->spinTimeLeft, kMostTime);
    if (self->netObject && NetObj_IsLocal(self->netObject))
        static_cast<VehicleBlockNetObject*>(self->netObject)->SignalPairChange();
}

// 0x825E9128
void Vehicle_ShowShieldHit(Entity* vehicle, GameWorld* world, float damage)
{
    if (damage <= 0.0f)
        return;
    if (!vehicle->shieldEffect && world->effectManager)
    {
        EffectSpawnBlock block;
        EffectParams_Init(&block);
        block.position = vehicle->position;
        *reinterpret_cast<Matrix44*>(block.transform) = g_identityMatrix;
        block.placedPosition = vehicle->position;
        block.placedAxis = {0.0f, 1.0f, 0.0f, 0.0f};
        block.placedXAxis = {1.0f, 0.0f, 0.0f, 0.0f};
        block.placedYAxis = {0.0f, 0.0f, -1.0f, 0.0f};
        block.placementFlags[0] = 1;
        block.placementFlags[3] = 1;
        block.boneIndex = 0xFFFFFFFF;
        Effect* const effect =
            EffectManager_CreateEffectOfType(world->effectManager, kEnergyShieldEffect, nullptr, &block, false, true, 0,
                                             world->clock.time, nullptr, nullptr);
        vehicle->shieldEffect = effect;
        if (effect)
        {
            vehicle->shieldEffectInstance = effect->instance;
            effect->isActive = 0;
            LevelScript_AddEffect(effect, nullptr, &block, false, 0, nullptr, true, -1.0f, kEnergyShieldEffect);
            Effect_RecordDeactivate(effect);
        }
    }
    if (!vehicle->shieldEffectInstance)
        return;
    const int32_t x = VehicleBlockGrid_GetSize(&vehicle->blockGrid, 0);
    const int32_t y = VehicleBlockGrid_GetSize(&vehicle->blockGrid, 1);
    const int32_t z = VehicleBlockGrid_GetSize(&vehicle->blockGrid, 2);
    const float radius = static_cast<float>(std::sqrt(static_cast<double>(x * x + y * y + z * z))) * 0.5f + 1.0f;
    vehicle->shieldEffectInstance->SetParameter(kEffectSize, std::bit_cast<uint32_t>(radius));
    vehicle->shieldEffectInstance->SetParameter(kEffectCharge, std::bit_cast<uint32_t>(damage));
}
