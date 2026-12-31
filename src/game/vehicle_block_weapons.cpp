#include "game/vehicle_block_weapons.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/info_point_display.h"
#include "game/input.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/net_vehicle_fields.h"
#include "game/object_grid.h"
#include "game/profiles.h"
#include "game/replay_saving.h"
#include "game/session.h"
#include "game/target_search.h"
#include "game/ui.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_query.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kNoBone = 0xFF;
constexpr float kDegrees = 0.017453292f;
constexpr float kTurnsAMinute = 0.10471976f;
constexpr int32_t kKind7 = 7;
constexpr int32_t kKindGrenade = 10;
constexpr int32_t kFirstPoint = 19;
constexpr int32_t kLastPoint = 22;
constexpr int32_t kProjectiles = 30;
constexpr int32_t kResourceAmmo = 1;
constexpr float kReturnSpeed = 0.78539819f; // flt_82DA32F4
constexpr size_t kOnlineProjectiles = 0x80;

// Block flags.
constexpr uint32_t kFlagWeapon = 0x1;
constexpr uint32_t kFlagByItself = 0x2;
constexpr uint32_t kFlagAimed = 0x80;
constexpr uint32_t kFlagFiresWhileFrozen = 0x200;
constexpr uint32_t kFlagFiresUnderWater = 0x400;
constexpr uint32_t kFlagGrenadeGunner = 0x800;
// A vehicle's vehicleFlags.
constexpr uint32_t kVehicleEMP = 0x1;
constexpr uint32_t kVehicleFrozen = 0x2;

// The places of its bones in the model's bone roles.
constexpr int32_t kRoleSpin = 77;
constexpr int32_t kRoleSecondSpin = 78;

class WeaponBoneHook final : public AnimBoneHook
{
public:
    // 0x82628188
    void PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        const auto* const turn = static_cast<const VehicleBlockWeaponBone*>(context);
        Matrix44 move, rotation, own;
        Matrix_Translation(&move, local->r[3].x, local->r[3].y, local->r[3].z);
        Matrix_RotationAxis(&rotation, turn->axis == 0 ? 'x' : turn->axis == 1 ? 'y' : 'z', turn->angle);
        Matrix_MultiplyReversed(&move, &rotation, &own);
        Matrix_MultiplyReversed(parent, &own, out);
    }
};
const WeaponBoneHook kWeaponBoneHook{}; // 0x82D9F6C0

VehicleBlockWeapon* Weapon(VehicleBlock* block)
{
    return static_cast<VehicleBlockWeapon*>(block);
}

AvatarProjectile* Projectile(Entity* entity)
{
    return static_cast<AvatarProjectile*>(entity);
}

bool NotFinite(float value)
{
    return !std::isfinite(value);
}

bool CantFire(const Entity* vehicle)
{
    return vehicle->isRewinding || vehicle->isGhost;
}

// The vehicle's flag for the block's id.
bool IsWeaponInWater(const Entity* vehicle, const VehicleBlock* block)
{
    return (vehicle->probeIdFlags[static_cast<uint8_t>(block->id)] & 1) != 0;
}

const Entity* Gunner(const VehicleBlock* block)
{
    return block->firstPoint ? block->firstRider : Vehicle_GetDriverSeatRider(block->vehicle);
}

void StopSound(Entity* vehicle, VehicleBlockWeapon* block, BlockSoundHandle* handle)
{
    if (handle && vehicle->blockSounds)
        BlockSounds_Stop(vehicle->blockSounds, handle, block);
}

BlockSoundHandle* MakeSound(Entity* vehicle, const BlockSoundRecord& record, VehicleBlockSoundCallback callback)
{
    return vehicle->blockSounds ? BlockSounds_AcquireHandle(vehicle->blockSounds, &record, callback) : nullptr;
}

void DropSound(Entity* vehicle, VehicleBlockWeapon* block, BlockSoundHandle*& handle)
{
    if (handle)
        Vehicle_ReleaseBlockSound(vehicle, block, handle);
    handle = nullptr;
}

const CrosshairCursor* FindCursor(const LevelDisplay* cursors, const Entity* player)
{
    for (const CrosshairCursor& cursor : cursors->cursors)
    {
        if (cursor.isShown && reinterpret_cast<const Entity*>(cursor.player) == player)
            return &cursor;
    }
    return nullptr;
}

// Runs over each effect of the model with the name.
template <typename Run>
void EachEffect(const ModelInstanceEffects* effects, const char* name, Run run)
{
    for (EffectInstance* effect = LocatorList_FindInstanceByName(effects, name); effect;)
    {
        run(effect);
        const Effect* const next = LocatorList_FindNextByName(effects, name, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// The pad that aims it, or null.
const WorldPad* AimingPad(VehicleBlockWeapon* self, Entity* vehicle)
{
    if (self->firstPoint)
    {
        if (self->aimsByCrosshair)
            vehicleBlockWeapon_AimByCrosshair(vehicle, self);
        return self->firstRider ? Entity_GetUsablePad(self->firstRider) : nullptr;
    }
    if (!(vehicle->vehicleFlags & kVehicleFrozen) || !(self->flags & kFlagFiresWhileFrozen))
    {
        if (vehicle->disabledCount > 0)
            return nullptr;
        for (Entity* const* it = vehicle->attached; it < vehicle->attachedEnd; ++it)
        {
            if ((*it)->disabledCount > 0)
                return nullptr;
        }
    }
    return reinterpret_cast<const WorldPad*>(Vehicle_GetDriverPad(vehicle, false));
}

// Fires while the trigger is held, or says there's nothing to fire.
void StepTrigger(VehicleBlockWeapon* self, Entity* vehicle, float dt)
{
    constexpr float kEmptyWait = 0.33340001f;
    if (vehicleBlockWeapon_CanFireNow(self))
    {
        vehicleBlockWeapon_FireOrHoldShot(vehicle, self, dt);
    }
    else if (self->emptySoundDelay == 0.0f && vehicle->resourcesLeft[1] < self->ammoPerShot)
    {
        vehicleBlockWeapon_PlayEmptyFire(vehicle, self, &self->muzzlePosition);
        self->emptySoundDelay = RandomUnit() * kEmptyWait;
    }
    Vec4 position, direction;
    if (FlameParticlesEffect* const flames = self->flames;
        flames && vehicleBlock_GetPointWorldPlacement(vehicle, self, static_cast<uint16_t>(self->firePoint), &position, nullptr,
                                       &direction, nullptr))
    {
        flames->traceDirection = direction;
        flames->wantsTrace = 1;
        flames->emitPosition = position;
        flames->emitVelocity = Scale(direction, flames->emitSpeed);
    }
}

// Runs out what is left of a burst once the trigger is let go.
void StepBurst(VehicleBlockWeapon* self, Entity* vehicle, bool active, float dt)
{
    if (!self->firesWhileHeld || self->burstTime == 0.0f)
        return;
    if (self->burstTime >= self->maxBurstTime || (vehicle->vehicleFlags & kVehicleEMP))
    {
        self->burstTime = 0.0f;
        vehicleBlockWeapon_StopShotSounds(vehicle, self);
        if (self->opensToFire)
        {
            vehicleBlock_PlayAnimState(self, 3, 0);
            vehicleBlock_SetAnimMode(self, 3);
        }
        return;
    }
    if (active && vehicleBlockWeapon_CanFireNow(self))
        vehicleBlockWeapon_FireOrHoldShot(vehicle, self, dt);
    else
        self->burstTime += dt;
    self->fireAnimationTimeLeft = self->fireAnimationHoldTime;
}

// Turns it by the pad's left stick, or back to the front without one.
void StepAim(VehicleBlockWeapon* self, Entity* vehicle, const WorldPad* pad, bool active, float dt)
{
    constexpr int32_t kUserPad = 3;
    constexpr int32_t kInvertByte = 7;
    constexpr uint8_t kInvertBit = 0x80;
    if (!pad)
    {
        self->aimYaw = ToZero(self->aimYaw, dt * kReturnSpeed);
        self->aimPitch = ToZero(self->aimPitch, dt * kReturnSpeed);
        if (NotFinite(self->aimYaw))
            self->aimYaw = 0.0f;
        if (self->firesWhileHeld)
            vehicleBlockWeapon_StopShotSounds(vehicle, self);
        return;
    }
    if (!active || (self->pitchBone == kNoBone && self->yawBone == kNoBone))
        return;
    const PadSample& sample = pad->state.samples[pad->state.latestIndex];
    const float y = sample.leftY;
    self->aimYaw = WrapAngle(self->aimYaw - self->yawSpeed * sample.leftX * dt);
    if (NotFinite(self->aimYaw))
        self->aimYaw = 0.0f;
    float sign = 1.0f;
    if (pad->kind == kUserPad)
    {
        const Profile* const user = pad->getProfile(const_cast<WorldPad*>(pad));
        sign = user->globalFlags->data[kInvertByte] & kInvertBit ? 1.0f : -1.0f;
    }
    const float pitch = std::fmax(self->aimPitch + self->pitchSpeed * y * sign * dt, self->minPitchDegrees * kDegrees);
    self->aimPitch = std::fmin(pitch, self->maxPitchDegrees * kDegrees);
}

// The driver a weapon with flag 2 fires for: the vehicle's, or who is at its first part of kind 4.
Entity* DriverFiredFor(const Entity* vehicle)
{
    constexpr int32_t kGunnerPart = 4;
    Entity* driver = Vehicle_GetDriverSeatRider(vehicle);
    if (!driver)
    {
        for (const VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
        {
            if (part->kind == kGunnerPart)
            {
                driver = part->block->firstRider;
                break;
            }
        }
    }
    return vehicle->health != 0.0f && Vehicle_CanUseControls(vehicle) ? driver : nullptr;
}

// Fires at the nearest target it finds.
void StepByItself(VehicleBlockWeapon* self, Entity* vehicle, float dt)
{
    const Entity* const driver = DriverFiredFor(vehicle);
    if (!driver)
        return;
    bool blocked = false;
    if (g_isOnline && !UIManager_Get()->isInLobby)
        blocked = driver->world->level->players[Session_LookupPlayerValue(driver->player)].hasFinished[0] != 0;
    if (!Entity_IsGroupReleased(driver) || blocked || !vehicleBlockWeapon_CanFireNow(self) || vehicle->isRewinding)
        return;
    const ActorStrategy* const strategy = driver->strategy;
    float distance;
    self->target = TargetSearch_FindNearest(&vehicle->world->targets, vehicle, self->targetRange, &distance,
                                        strategy ? strategy->targetKinds : 0, strategy ? strategy->searchFlags : 0,
                                        driver->targetKind | 1, -1, 0);
    if (self->target)
    {
        vehicleBlockWeapon_FireOrHoldShot(vehicle, self, dt);
        self->target = nullptr;
    }
}

// Lets go of the firing animation once it was held long enough.
void StepHeldAnim(VehicleBlockWeapon* self, float dt)
{
    if (self->fireAnimationTimeLeft <= 0.0f)
        return;
    self->fireAnimationTimeLeft -= dt;
    if (self->fireAnimationTimeLeft > 0.0f)
        return;
    if (self->keepsOwnState)
        vehicleBlock_SetAnimMode(self, 0);
    vehicleBlock_PlayAnimStateWithSpeed(self, 8, 0.0f, -1.0f, 0, 0, 0);
    if (self->keepsOwnState)
        vehicleBlock_SetAnimMode(self, 1);
}

void StepTurnSound(VehicleBlockWeapon* self, Entity* vehicle, float oldPitch, float oldYaw, float dt)
{
    constexpr float kPlayOn = 0.2f;
    const float taken = Frame_ShareOver(0.15f, dt);
    const bool moved = oldPitch != self->aimPitch || oldYaw != self->aimYaw;
    float pitch = std::fabs(WrapAngle(self->aimPitch - oldPitch));
    float yaw = std::fabs(WrapAngle(self->aimYaw - oldYaw));
    if (dt > 0.0f)
    {
        pitch *= 1.0f / dt;
        yaw *= 1.0f / dt;
    }
    self->smoothedYawSpeed += (yaw - self->smoothedYawSpeed) * taken;
    self->smoothedPitchSpeed += (pitch - self->smoothedPitchSpeed) * taken;
    if (moved)
        self->turnSoundTimeLeft = kPlayOn;
    else if (self->turnSoundTimeLeft != 0.0f)
        self->turnSoundTimeLeft = std::fmax(self->turnSoundTimeLeft - vehicle->frameTime, 0.0f);
    if (!moved && self->turnSoundTimeLeft <= 0.0f)
        StopSound(vehicle, self, self->turnSoundHandle);
    else if (self->turnSoundHandle)
        Vehicle_PlayBlockSound(vehicle, self, self->turnSoundHandle, true, &vehicle->position);
}

void StepOtherSounds(VehicleBlockWeapon* self, Entity* vehicle)
{
    if (self->explosionSoundHandle && self->explosionSoundTimeLeft != 0.0f)
    {
        self->explosionSoundTimeLeft = std::fmax(self->explosionSoundTimeLeft - vehicle->frameTime, 0.0f);
        if (self->explosionSoundTimeLeft == 0.0f)
            StopSound(vehicle, self, self->explosionSoundHandle);
    }
    if (!self->readySoundHandle)
        return;
    const bool playing = Vehicle_IsBlockSoundPlaying(vehicle, self, self->readySoundHandle);
    if (Gunner(self))
    {
        if (!playing)
            Vehicle_PlayBlockSound(vehicle, self, self->readySoundHandle, true, &vehicle->position);
    }
    else if (playing)
    {
        StopSound(vehicle, self, self->readySoundHandle);
    }
}
} // namespace

// 0x82625000. The Xbox gives its own 0x870 bytes.
void vehicleBlockWeapon_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockWeapon);
    sizes->paramsSize = sizeof(VehicleBlockWeaponParams);
}

// 0x82625018
const ObjectClass* VehicleBlockWeapon_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockWeapon_InitClass>();
}

// 0x82625060
void vehicleBlockWeapon_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockWeapon_GetSize;
    table->init = vehicleBlockWeapon_Init;
    table->destroy = vehicleBlockWeapon_Destroy;
    table->handleMessage = vehicleBlockWeapon_HandleMessage;
    table->createNetObject = vehicleBlockWeapon_CreateNetObject;
    table->attachToVehicle = vehicleBlockWeapon_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockWeapon_DetachFromVehicle;
    table->update = vehicleBlockWeapon_Update;
    table->secondUpdate = vehicleBlockWeapon_SecondUpdate;
    table->onDriverEntered = vehicleBlockWeapon_OnDriverEntered;
    table->onDriverLeft = vehicleBlockWeapon_OnDriverLeft;
    table->fire = vehicleBlockWeapon_Fire;
    table->stopFire = vehicleBlockWeapon_StopFire;
    table->canFire = vehicleBlockWeapon_CanFire;
}

// 0x826251E8
int32_t vehicleBlockWeapon_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const self = static_cast<VehicleBlockWeapon*>(object);
    const auto* const params = static_cast<const VehicleBlockWeaponParams*>(createParams);
    self->projectileAsset = params->projectileAsset;
    self->recoil = params->recoil;
    self->minShotDelay = params->minShotDelay;
    self->maxShotDelay = std::max(params->maxShotDelay, params->minShotDelay);
    self->ammoPerShot = params->ammoPerShot;
    self->skipsPartList = params->skipsPartList;
    self->disabledByEmp = params->disabledByEmp;
    self->triggerIsHeld = 0;
    self->shotLeftToOther = 0;
    self->shotDelay = 0.0f;
    self->heldShotTimeLeft = 0.0f;
    self->heldShotTarget = nullptr;
    self->givesRecoil = 0;
    self->flags |= kFlagWeapon;
    if (params->findsTargets)
        self->flags |= kFlagByItself;
    else
        self->flags &= ~kFlagByItself;
    self->targetRange = params->targetRange;
    self->target = nullptr;
    self->firesWhileHeld = params->firesWhileHeld;
    self->maxBurstTime = params->maxBurstTime;
    self->burstTime = 0.0f;
    self->flames = nullptr;
    self->pitchOrigin = Vec4{params->pitchOrigin[0], params->pitchOrigin[1], params->pitchOrigin[2], 0.0f};
    self->minPitchDegrees = params->minPitch;
    self->aimPitch = params->minPitch * kDegrees;
    self->maxPitchDegrees = params->maxPitch;
    self->yawSpeed = params->yawSpeed * kDegrees;
    self->pitchSpeed = params->pitchSpeed * kDegrees;
    self->aimYaw = 0.0f;
    std::memcpy(self->sounds, params->sounds, sizeof(self->sounds));
    self->shotSoundHandle = nullptr;
    self->emptySoundHandle = nullptr;
    self->turnSoundHandle = nullptr;
    self->explosionSoundHandle = nullptr;
    self->readySoundHandle = nullptr;
    self->emptySoundDelay = 0.0f;
    self->turnSoundTimeLeft = 0.0f;
    self->smoothedYawSpeed = 0.0f;
    self->smoothedPitchSpeed = 0.0f;
    self->explosionSoundTimeLeft = 0.0f;
    self->weaponKind = params->weaponKind;
    if (self->weaponKind == kKindGrenade)
        self->flags |= kFlagGrenadeGunner;

    const uint8_t* const roles = Block_BoneRoles(self);
    const auto role = [&](int32_t index) -> uint32_t { return roles ? roles[index] : kNoBone; };
    self->spinBone = params->spinsWhileFiring ? role(kRoleSpin) : kNoBone;
    self->secondSpinBone = params->spinsWhileFiring ? role(kRoleSecondSpin) : kNoBone;
    self->spinSpeed = 0.0f;
    self->spinAngle = 0.0f;
    self->spinAcceleration = params->spinAcceleration * kTurnsAMinute;
    self->topSpinSpeed = params->topSpinSpeed * kTurnsAMinute;
    self->spinDeceleration = params->spinDeceleration * kTurnsAMinute;
    self->drivenSpinBone = params->spinsWithDriver ? role(kRoleSpin) : kNoBone;
    self->secondDrivenSpinBone = params->spinsWithDriver ? role(kRoleSecondSpin) : kNoBone;
    self->drivenSpinSpeed = 0.0f;
    self->drivenSpinAngle = 0.0f;
    self->drivenSpinAcceleration = params->drivenSpinAcceleration * kTurnsAMinute;
    self->drivenTopSpinSpeed = params->drivenTopSpinSpeed * kTurnsAMinute;
    self->drivenSpinDeceleration = params->drivenSpinDeceleration * kTurnsAMinute;
    if (params->bonesAim)
    {
        self->pitchBone = role(22);
        self->secondPitchBone = role(23);
        self->yawBone = role(0);
    }
    else
    {
        self->pitchBone = role(2);
        self->secondPitchBone = kNoBone;
        self->yawBone = role(1);
    }
    self->yawHook = {1, 0.0f};
    self->pitchHook = {0, 0.0f};

    self->fireAnimationHoldTime = params->fireAnimationHoldTime;
    self->fireAnimationTimeLeft = 0.0f;
    self->shotHoldTime = params->shotHoldTime;
    self->heldProjectile = nullptr;
    self->firePoint = kFirstPoint;
    self->hasRemoteProjectiles = 0;
    std::fill(std::begin(self->remoteProjectiles), std::end(self->remoteProjectiles), nullptr);
    self->aiAngle = params->aiAngle * kDegrees;
    self->aiRange = params->aiRange;
    self->firesAlongY = params->firesAlongY;
    if (params->firesWhileFrozen)
        self->flags |= kFlagFiresWhileFrozen;
    if (params->firesUnderWater)
        self->flags |= kFlagFiresUnderWater;
    self->fitsFireAnimation = params->fitsFireAnimation;
    self->aimsByCrosshair = params->aimsByCrosshair;
    if (params->aimsByCrosshair)
        self->flags |= kFlagAimed;
    self->crosshairAimer = nullptr;
    self->hasCrosshairPoint = 0;
    self->keepsOwnState = params->keepsOwnState;
    self->opensToFire = params->opensToFire;
    self->shotRumble = params->shotRumble;
    if (self->opensToFire)
    {
        if (!Block_StateLocked(self))
            Block_StartState(self, 0);
        vehicleBlock_SetAnimMode(self, 1);
    }
    if (self->weaponKind == kKind7)
        vehicleBlock_SetModelValue(self, 1, 1);
    return 1;
}

// 0x826257A0
void vehicleBlockWeapon_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockWeapon*>(object);
    for (Entity* const projectile : self->remoteProjectiles)
    {
        if (projectile)
            entityAvatarProjectile_Orphan(Projectile(projectile));
    }
    if (FlameParticlesEffect* const flames = self->flames)
    {
        flames->isStopped = 1;
        if (flames->lightHandle != -1)
        {
            FxGravityGun_RemoveEntry(flames->world->environment, flames->lightHandle);
            flames->lightHandle = -1;
        }
    }
}

// 0x82260C08
void vehicleBlockWeapon_HandleMessage(Object* object, void* message)
{
    constexpr float kExplosionPlays = 0.2f;
    auto* const self = static_cast<VehicleBlockWeapon*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const Entity* const removed = static_cast<const VehicleMessageEntity*>(message)->entity;
        for (Entity*& projectile : self->remoteProjectiles)
        {
            if (projectile == removed)
                projectile = nullptr;
        }
        break;
    }
    case kObjMsgSceneTargetRemoved:
    {
        const auto* const removed =
            reinterpret_cast<const TargetBox*>(static_cast<const VehicleMessageEntity*>(message)->entity);
        if (removed == self->heldShotTarget)
        {
            self->heldShotTarget = nullptr;
            self->heldShotTimeLeft = 0.0f;
        }
        if (removed == self->target)
            self->target = nullptr;
        break;
    }
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const broken = static_cast<const VehicleMessageBreakUp*>(message);
        for (Entity* const entity : self->remoteProjectiles)
        {
            AvatarProjectile* const projectile = Projectile(entity);
            if (projectile && projectile->firingBlock &&
                (projectile->firedFrom == broken->newVehicle || projectile->firedFrom == broken->vehicle))
                projectile->firedFrom = projectile->firingBlock->vehicle;
        }
        break;
    }
    case kObjMsgBanjoSceneVehicleMerge:
    {
        const auto* const merged = static_cast<const VehicleMessageBreakUp*>(message);
        for (Entity* const entity : self->remoteProjectiles)
        {
            AvatarProjectile* const projectile = Projectile(entity);
            if (projectile && projectile->firedFrom == merged->vehicle)
                projectile->firedFrom = merged->mergeTarget;
        }
        break;
    }
    case kVehicleMsgWeaponFire:
    {
        auto* const fire = static_cast<BlockMessageWeaponFire*>(message);
        Entity* const vehicle = self->vehicle;
        const bool manned = self->firstPoint && (self->flags & kFlagWeapon);
        if (manned && !(fire->shooter && self->firstRider == fire->shooter))
            break;
        if ((fire->ignoresOwnVehicle || !vehicleBlockWeapon_IsOwnVehicleInLine(self)) &&
            vehicleBlockWeapon_FireOrHoldShot(vehicle, self, vehicle->frameTime))
            fire->hasFired = 1;
        break;
    }
    case kVehicleMsgVehicleRemoved:
        StopSound(self->vehicle, self, self->turnSoundHandle);
        StopSound(self->vehicle, self, self->readySoundHandle);
        vehicleBlockWeapon_StopShotSounds(self->vehicle, self);
        break;
    case kBlockMsgWeaponFire:
    {
        auto* const fire = static_cast<BlockMessageBlockWeaponFire*>(message);
        bool can = fire->skipsSelfHitTest || !vehicleBlockWeapon_IsOwnVehicleInLine(self);
        if (!fire->skipsCanFireTest)
            can = vehicleBlockWeapon_CanFireNow(self) && can;
        if (can && vehicleBlockWeapon_FireOrHoldShot(fire->vehicle, Weapon(fire->block), fire->vehicle->frameTime))
            fire->hasFired = 1;
        break;
    }
    case kBlockMsgWeaponGetAIParams:
    {
        auto* const values = static_cast<BlockMessageWeaponAIParams*>(message);
        values->hasAnswered = 1;
        values->pointsUp = self->firesAlongY;
        values->range = self->aiRange;
        values->angle = self->aiAngle;
        break;
    }
    case kBlockMsgProjectileExploded:
        if (self->explosionSoundHandle)
        {
            const Vec4& position = static_cast<const BlockMessageProjectileExploded*>(message)->position;
            Vehicle_PlayBlockSound(self->vehicle, self, self->explosionSoundHandle, true, &position);
            self->explosionPosition = position;
        }
        self->explosionSoundTimeLeft = kExplosionPlays;
        break;
    case kBlockMsgIsSyncingProjectiles:
    {
        auto* const syncing = static_cast<BlockMessageSyncingProjectiles*>(message);
        syncing->isWeapon = 1;
        syncing->hasNetProjectile = 0;
        if (self->hasRemoteProjectiles && std::any_of(std::begin(self->remoteProjectiles), std::end(self->remoteProjectiles),
                                        [](const Entity* projectile) { return projectile && projectile->netObject; }))
            syncing->hasNetProjectile = 1;
        break;
    }
    case kObjMsgBanjoVehicleBlockGetFreezeProperties:
    {
        auto* const freeze = static_cast<WorldMessageFreezeProperties*>(message);
        freeze->hidesCrystal = (self->flags & kFlagFiresWhileFrozen) != 0;
        freeze->hidesOverlay = freeze->hidesCrystal;
        return;
    }
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82625130
MultiplayerObject* vehicleBlockWeapon_CreateNetObject(MultiplayerSession* party)
{
    return WeaponBlockNetObject_New(party);
}

// 0x82625810
int32_t vehicleBlockWeapon_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x2060443;
    auto* const self = Weapon(block);
    const int32_t old = self->skipsPartList;
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->armedWeaponCount;
    ++vehicle->weaponCounts[self->weaponKind];
    if (!old)
    {
        auto* const seat = static_cast<VehicleSeat*>(block);
        const int32_t kind = Seat_GetRole(seat);
        *static_cast<VehiclePart*>(InlineArray_Push(&vehicle->partList)) = {kind, seat};
    }
    if (!self->animPlayer)
        self->animPlayer = AnimPlayer_Create(self->model);
    self->ownsAnimPlayer = 0;
    if (self->animPlayer)
    {
        if (Block_IsReplaying())
        {
            for (const uint32_t bone : {self->yawBone, self->pitchBone, self->secondPitchBone, self->spinBone, self->secondSpinBone,
                                        self->drivenSpinBone, self->secondDrivenSpinBone})
                Block_HookBone(self, bone, kAnimBoneHook, block);
        }
        else if (self->secondPitchBone == kNoBone)
        {
            Block_HookBone(self, self->yawBone, kWeaponBoneHook, &self->yawHook);
            Block_HookBone(self, self->pitchBone, kWeaponBoneHook, &self->pitchHook);
        }
        else
        {
            Block_HookBone(self, self->yawBone, kWeaponBoneHook, &self->yawHook);
            Block_HookBone(self, self->pitchBone, kWeaponBoneHook, &self->lowPitchHook);
            Block_HookBone(self, self->secondPitchBone, kWeaponBoneHook, &self->highPitchHook);
        }
    }
    self->shotSoundHandle = MakeSound(vehicle, self->sounds[0], vehicleBlock_PlaceSoundAtVehicle);
    self->emptySoundHandle = MakeSound(vehicle, self->sounds[1], vehicleBlock_PlaceSoundAtVehicle);
    self->turnSoundHandle = MakeSound(vehicle, self->sounds[2], vehicleBlockWeapon_SetTurnSoundSliders);
    self->explosionSoundHandle = MakeSound(vehicle, self->sounds[3], vehicleBlockWeapon_PlaceExplosionSound);
    self->readySoundHandle = MakeSound(vehicle, self->sounds[4], vehicleBlock_PlaceAndDuckSound);
    self->hasMuzzle = 0;
    self->muzzleWasSought = 0;
    if (self->flags & kFlagAimed)
        ++vehicle->aimedWeaponCount;
    return 1;
}

// 0x82625B40
void vehicleBlockWeapon_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Weapon(block);
    if (!self->skipsPartList)
    {
        for (VehiclePart* part = vehicle->parts; part < vehicle->partsEnd; ++part)
        {
            if (part->block == block)
            {
                InlineArray_Remove(&vehicle->partList, part);
                break;
            }
        }
    }
    --vehicle->armedWeaponCount;
    --vehicle->weaponCounts[self->weaponKind];
    if (!self->animPlayer)
        self->animPlayer = AnimPlayer_Create(self->model);
    self->ownsAnimPlayer = 0;
    if (self->animPlayer)
    {
        Block_UnhookBone(self, self->yawBone);
        Block_UnhookBone(self, self->pitchBone);
        Block_UnhookBone(self, self->secondPitchBone);
    }
    self->turnSoundTimeLeft = 0.0f;
    self->smoothedYawSpeed = 0.0f;
    self->smoothedPitchSpeed = 0.0f;
    DropSound(vehicle, self, self->shotSoundHandle);
    DropSound(vehicle, self, self->emptySoundHandle);
    DropSound(vehicle, self, self->turnSoundHandle);
    DropSound(vehicle, self, self->explosionSoundHandle);
    DropSound(vehicle, self, self->readySoundHandle);
    if (self->flags & kFlagAimed)
        --vehicle->aimedWeaponCount;
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82625D50
void vehicleBlockWeapon_OnDriverEntered(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Weapon(block);
    if (self->weaponKind == kKind7)
        vehicleBlock_SetModelValue(self, 1, 0);
    if (self->keepsOwnState && self->animState != 8)
        vehicleBlock_SetAnimMode(self, 0);
    vehicleBlock_OnDriverEntered(self, vehicle);
}

// 0x82625DD0
void vehicleBlockWeapon_OnDriverLeft(VehicleBlock* block, Entity* vehicle)
{
    if (Weapon(block)->weaponKind == kKind7)
        vehicleBlock_SetModelValue(block, 1, 1);
    vehicleBlock_OnDriverLeft(block, vehicle);
}

// 0x82625E28
void vehicleBlockWeapon_SecondUpdate(VehicleBlock* block, Entity* vehicle, float)
{
    auto* const self = Weapon(block);
    if (self->firstPoint && self->aimsByCrosshair)
        vehicleBlockWeapon_UpdateCrosshairPoint(vehicle, self);
    if (self->givesRecoil)
    {
        if (vehicle_core::IsLocal(vehicle))
        {
            const Vec4 impulse = self->recoilImpulse;
            const Vec4 point = self->recoilPoint;
            hkpEntity_Activate(vehicle->rigidBody);
            HavokMotion_ApplyPointImpulse(HavokEntity_Motion(vehicle->rigidBody), &impulse, &point);
        }
        self->givesRecoil = 0;
    }
    if (vehicle->editorCount <= 0)
        vehicleBlock_OfferFreePlaces(self, vehicle, nullptr, 1, 0, 0);
}

// 0x82625F18
void vehicleBlockWeapon_Fire(VehicleBlock* block, Entity*, int32_t)
{
    Weapon(block)->triggerIsHeld = 1;
}

// 0x82625F28
void vehicleBlockWeapon_StopFire(VehicleBlock* block, Entity*, int32_t)
{
    Weapon(block)->triggerIsHeld = 0;
}

// 0x82625F38
int32_t vehicleBlockWeapon_CanFire(VehicleBlock* block, Entity* vehicle)
{
    const auto* const self = Weapon(block);
    if (vehicle->health == 0.0f || vehicle->resourcesLeft[1] < self->ammoPerShot)
        return 0;
    if ((vehicle->vehicleFlags & kVehicleFrozen) && !(self->flags & kFlagFiresWhileFrozen))
        return 1;
    if (self->disabledByEmp && (vehicle->vehicleFlags & kVehicleEMP))
        return 2;
    return !(self->flags & kFlagFiresUnderWater) && IsWeaponInWater(vehicle, self) ? 0 : 3;
}

// 0x82625FD0
bool vehicleBlockWeapon_CanFireNow(const VehicleBlockWeapon* block)
{
    const Entity* const vehicle = block->vehicle;
    if (vehicle->health == 0.0f || block->shotDelay != 0.0f || block->heldShotTimeLeft != 0.0f ||
        vehicle->resourcesLeft[1] < block->ammoPerShot)
        return false;
    if ((vehicle->vehicleFlags & kVehicleFrozen) && !(block->flags & kFlagFiresWhileFrozen))
        return false;
    if (block->disabledByEmp && (vehicle->vehicleFlags & kVehicleEMP))
        return false;
    return (block->flags & kFlagFiresUnderWater) || !IsWeaponInWater(vehicle, block);
}

// 0x826261A0
void vehicleBlockWeapon_SetTurnSoundSliders(BlockSoundHandle* handle, int32_t, VehicleBlock* block, Vec4* position)
{
    const auto* const self = Weapon(block);
    BlockSoundHandle_SetSlider(handle, block, "servo_yaw", std::clamp(self->smoothedYawSpeed * 50.0f, 0.0f, 100.0f));
    BlockSoundHandle_SetSlider(handle, block, "servo_pitch", std::clamp(self->smoothedPitchSpeed * 100.0f, 0.0f, 100.0f));
    *position = block->vehicle->position;
}

// 0x821D0B20
void vehicleBlockWeapon_PlaceExplosionSound(BlockSoundHandle*, int32_t, VehicleBlock* block,
                                                    Vec4* position)
{
    *position = Weapon(block)->explosionPosition;
}

// 0x82626268
AvatarProjectile* vehicleBlockWeapon_LaunchProjectile(VehicleBlockWeapon* block, Entity* vehicle,
                                                            TargetBox* target, int32_t online,
                                                            const Vec4& position, const Vec4& rotation,
                                                            const Vec4& direction, const Vec4& velocity)
{
    AvatarProjectile* projectile = block->heldProjectile;
    if (!projectile)
    {
        for (Entity* const entity : block->remoteProjectiles)
        {
            if (entity && !Projectile(entity)->state && !entity->netObject && entity->world)
            {
                projectile = Projectile(entity);
                break;
            }
        }
    }
    block->heldProjectile = nullptr;
    if (!projectile)
        return nullptr;
    if (g_isOnline)
    {
        if (g_makesNetObjects && projectile->firingBlock && !projectile->firingBlock->netObject)
            return nullptr;
        if (online && g_localProjectileNetObjs.size() >= kOnlineProjectiles)
            return nullptr;
    }
    auto* const shooter = const_cast<Entity*>(Gunner(block));
    uint32_t kinds = 0;
    uint32_t flags = 0;
    if (shooter)
    {
        if (const ActorStrategy* const strategy = shooter->strategy)
        {
            flags = strategy->searchFlags;
            kinds = strategy->targetKinds;
        }
        if (projectile->targetBox)
            projectile->targetBox->allegiance = shooter->targetKind;
        projectile->targetKind = shooter->targetKind;
    }
    if (g_isOnline && g_makesNetObjects && online)
    {
        MultiplayerObject* const net = entityAvatarProjectile_CreateNetObject(g_slaveParty);
        projectile->netObject = net;
        projectile->isNetworked = 1;
        NetObj_SetLinkedObject(net, reinterpret_cast<Object*>(static_cast<Entity*>(projectile)));
        static_cast<ObjNetObj*>(net)->OnObjectLinked();
    }
    projectile->muzzleInBody = TransformPoint(position, vehicle->inverseTransform);
    projectile->directionInBody = InverseRotate(vehicle->rotation, direction);
    entityAvatarProjectile_Launch(projectile, &position, &rotation, &direction, &velocity, kinds, flags, shooter, target, false);
    return projectile;
}

// 0x826265B0
bool vehicleBlockWeapon_FireOrHoldShot(Entity* vehicle, VehicleBlockWeapon* block, float dt)
{
    if (block->netObject)
        VehicleBlockNetObject_SignalShot(block->netObject);
    bool fired = false;
    if (block->shotHoldTime <= 0.0f || (block->firesWhileHeld && block->burstTime != 0.0f))
    {
        fired = vehicleBlockWeapon_FireShot(vehicle, block, dt, false) != nullptr;
        block->heldShotTimeLeft = 0.0f;
    }
    else
    {
        for (Entity* const entity : block->remoteProjectiles)
        {
            if (entity && !Projectile(entity)->state && !entity->netObject && entity->world)
            {
                block->heldProjectile = Projectile(entity);
                vehicleBlockWeapon_PlayFireAnimation(block);
                block->heldShotTimeLeft = block->shotHoldTime;
                block->heldShotTarget = block->target;
                fired = true;
                break;
            }
        }
    }
    if (fired)
        Vehicle_ConsumeResource(vehicle, kResourceAmmo, block->ammoPerShot);
    else if (block->netObject && NetObj_IsLocal(block->netObject))
        block->shotDelay = std::max(block->shotDelay, kXboxFrameTime); // tells the others as often as on the Xbox
    return fired;
}

// 0x826171E8
void NetField_IncrementWrapping(NetField* field)
{
    uint32_t value = static_cast<uint32_t>(field->GetLocalValue()) + 1;
    const uint32_t limit = field->desc->maxWord + 1;
    if (value >= limit)
        value -= limit;
    NetField_SetUIntInRange(field, value);
}

// 0x826282B8
void VehicleBlockNetObject_SignalShot(MultiplayerObject* net)
{
    MultiplayerObject* const aim = static_cast<VehicleBlockNetObject*>(net)->aimNetObject;
    if (aim && NetObj_IsLocal(aim))
        NetField_IncrementWrapping(&static_cast<WeaponControlsNetFields*>(aim->fields)->fireSignal);
    else if (NetObj_IsLocal(net))
        NetField_IncrementWrapping(&static_cast<VehicleBlockNetFields*>(net->fields)->activation);
}

// 0x826266E8
AvatarProjectile* vehicleBlockWeapon_FireShot(Entity* vehicle, VehicleBlockWeapon* block, float dt, bool held)
{
    constexpr float kFullSpeed = 5.0f;
    constexpr float kLeads = 0.5f;
    if (!block->hasMuzzle)
        return nullptr;
    Vec4 position = block->muzzlePosition;
    Vec4 velocity = kNowhere;
    Vec4 direction;
    if (block->hasCrosshairPoint)
    {
        direction = Vec3_Normalize(Sub(block->crosshairPoint, position));
    }
    else
    {
        velocity = block->muzzleVelocity;
        direction = block->muzzleDirection;
    }
    if (Dot3(direction, Vec3_Normalize(velocity)) > kLeads)
        position = MulAdd(velocity, dt, position);
    if (block->firesAlongY && Axis_GetSignedIndex(kBlockTurnYAxes[block->turn]) == 0)
    {
        const Vec4 turn = Quat_Normalize(Quat_FromMatrix(block->transform));
        velocity.x *= Math_Remap(std::fabs(Quat_Rotate(turn, kAxisX).y), 0.0f, 1.0f, 0.0f, 1.0f);
        velocity.y *= Math_Remap(std::fabs(Quat_Rotate(turn, kAxisY).y), 0.0f, 1.0f, 0.0f, 1.0f);
        velocity.z *= Math_Remap(std::fabs(Quat_Rotate(turn, kAxisZ).y), 0.0f, 1.0f, 0.0f, 1.0f);
    }
    if (!block->firesWhileHeld)
    {
        const float speed = Length3(block->vehicle->angularVelocity);
        direction = Vector3_RotateAboutY(direction, -(Math_Remap(speed, 0.0f, kFullSpeed, 0.0f, 1.0f) *
                                                 block->vehicle->shotDropPerSpeed));
    }
    int32_t online = 0;
    if (g_isOnline)
    {
        ObjCreateParams* const params = Asset_AllocCopy(&block->projectileAsset);
        online = params ? static_cast<const AvatarProjectileParams*>(params)->usesNetObject : 0;
        Mem_Free(params);
        if (vehicle->netObject && !NetObj_IsLocal(vehicle->netObject) && online)
        {
            if (!held)
            {
                vehicleBlockWeapon_PlayFireAnimation(block);
                block->shotLeftToOther = 1;
            }
            return nullptr;
        }
    }
    AvatarProjectile* const projectile = vehicleBlockWeapon_LaunchProjectile(
        block, vehicle, held ? block->heldShotTarget : block->target, online, position, block->muzzleRotation, direction, velocity);
    if (projectile)
        vehicleBlockWeapon_OnShotFired(vehicle, block, projectile, dt, held, position, direction);
    else
        vehicleBlockWeapon_PlayEmptyFire(vehicle, block, &position);
    return projectile;
}

// 0x82626E08
void vehicleBlockWeapon_OnShotFired(Entity* vehicle, VehicleBlockWeapon* block, AvatarProjectile* projectile,
                                               float dt, bool held, const Vec4& position, const Vec4& direction)
{
    constexpr int32_t kCalloutFired = 252;
    ParticleSpawnParams params{};
    params.flags = 5;
    params.position[0] = position.x;
    params.position[1] = position.y;
    params.position[2] = position.z;
    vehicleBlockWeapon_StartFireParticles(vehicle, block);
    Entity_RunCallouts(projectile, kCalloutFired, &params);
    if (block->shotRumble)
        Vehicle_RumbleDriverPad(vehicle, &block->shotRumble);
    if (block->recoil > 0.0f)
    {
        block->recoilImpulse = Scale(direction, -block->recoil);
        block->givesRecoil = 1;
        block->recoilPoint = position;
    }
    if (block->firesWhileHeld)
        block->burstTime += dt;
    if (block->shotSoundHandle)
        Vehicle_PlayBlockSound(vehicle, block, block->shotSoundHandle, true, &position);
    if (!held)
        vehicleBlockWeapon_PlayFireAnimation(block);
    block->shotDelay = RandomRange(block->minShotDelay, block->maxShotDelay);
}

// 0x826270A8
void vehicleBlockWeapon_StartFireParticles(Entity* vehicle, VehicleBlock* block)
{
    constexpr int32_t kStart = 5; // parameters of the effects
    constexpr int32_t kStop = 6;
    constexpr int32_t kVelocity = 12;
    constexpr int32_t kTime = 22;
    if (!vehicle->world->effectManager)
        return;
    const ModelInstanceEffects* const effects = &block->model->effects;
    const float time = vehicle->world->clock.time;
    const Vec4 velocity = vehicle->velocity;
    const auto velocityValue = reinterpret_cast<uintptr_t>(&velocity);
    EachEffect(effects, "fireParticles", [&](EffectInstance* effect) {
        if (Weapon(block)->weaponKind != kKind7)
            effect->SetParameter(kVelocity, velocityValue);
        effect->SetParameter(kStart, 0);
        effect->SetParameter(kTime, std::bit_cast<uint32_t>(time));
    });
    EachEffect(effects, "firingParticles", [&](EffectInstance* effect) {
        effect->SetParameter(kVelocity, velocityValue);
        effect->SetParameter(kStop, 0);
    });
}

// 0x82626FF8
void vehicleBlockWeapon_PlayEmptyFire(Entity* vehicle, VehicleBlockWeapon* block, const Vec4* position)
{
    if (block->keepsOwnState)
        vehicleBlock_SetAnimMode(block, 0);
    vehicleBlock_PlayAnimState(block, 9, 0);
    if ((!block->firesWhileHeld || vehicle->resourcesLeft[1] < block->ammoPerShot) && block->emptySoundHandle)
        Vehicle_PlayBlockSound(vehicle, block, block->emptySoundHandle, true, position);
}

// 0x82627230
void vehicleBlockWeapon_PlayFireAnimation(VehicleBlockWeapon* block)
{
    if (block->fireAnimationHoldTime == 0.0f)
    {
        if (block->opensToFire)
        {
            if (block->animState != 1 && block->animState != 2)
            {
                vehicleBlock_SetAnimMode(block, 0);
                vehicleBlock_PlayAnimState(block, 1, 0);
            }
            return;
        }
        if (block->keepsOwnState)
            vehicleBlock_SetAnimMode(block, 0);
        if (vehicleBlock_PlayAnimState(block, 8, 0) && block->fitsFireAnimation && block->animation)
            AnimClipNode_SetDuration(block->animation, block->minShotDelay);
    }
    else
    {
        block->fireAnimationTimeLeft = block->fireAnimationHoldTime;
        if (block->keepsOwnState)
            vehicleBlock_SetAnimMode(block, 0);
        vehicleBlock_PlayAnimStateWithSpeed(block, 8, 0.0f, 1.0f, 0, 0, 1);
    }
    if (block->keepsOwnState)
        vehicleBlock_SetAnimMode(block, 1);
}

// 0x82627368
void vehicleBlockWeapon_CreateProjectiles(VehicleBlockWeapon* block, Entity* vehicle)
{
    constexpr float kLongestLife = 99.0f;
    constexpr int32_t kMostOnline = 15;
    if (block->hasRemoteProjectiles)
        return;
    if (auto* const params = static_cast<AvatarProjectileParams*>(Asset_AllocCopy(&block->projectileAsset)))
    {
        const Vec4& position = block->vehicle->position;
        params->notNetworked = 1;
        params->isRemote = !Block_IsLocal(block);
        params->worldAddress = Caff_Address(vehicle->world);
        params->position[0] = position.x;
        params->position[1] = position.y;
        params->position[2] = position.z;
        params->firingBlock = Caff_Address(block);
        int32_t count = kProjectiles;
        if (block->minShotDelay > 0.0f && params->flightTime <= kLongestLife)
            count = static_cast<int32_t>(params->flightTime / block->minShotDelay) + 1;
        if (g_isOnline)
            count = std::clamp(count, 0, kMostOnline);
        if (Block_IsReplaying())
            count = 1;
        count = std::clamp(count, 1, kProjectiles);
        for (int32_t i = 0; i < count; ++i)
        {
            const int32_t type = ObjectTypes_Find(ObjCreateParams_ClassName(params));
            block->remoteProjectiles[i] = reinterpret_cast<Entity*>(Object_Create(type, params, nullptr));
        }
        Mem_Free(params);
    }
    block->hasRemoteProjectiles = 1;
}

// 0x82627508
void vehicleBlockWeapon_UpdateFiringSpin(Entity* vehicle, VehicleBlockWeapon* block, float dt)
{
    if (block->spinBone == kNoBone && block->secondSpinBone == kNoBone)
        return;
    const bool idle = !block->triggerIsHeld && (!block->firesWhileHeld || block->burstTime == 0.0f) && !block->shotLeftToOther;
    if ((vehicle->vehicleFlags & kVehicleEMP) || CantFire(vehicle) || idle)
    {
        if (block->spinSpeed > 0.0f)
            block->spinSpeed = std::fmax(block->spinSpeed - block->spinDeceleration * dt, 0.0f);
    }
    else
    {
        block->shotLeftToOther = 0;
        if (block->spinSpeed < block->topSpinSpeed)
            block->spinSpeed = std::fmin(block->spinSpeed + block->spinAcceleration * dt, block->topSpinSpeed);
    }
    if (block->spinSpeed != 0.0f)
        block->spinAngle = WrapAngle(block->spinSpeed * dt + block->spinAngle);
    if (block->spinBone != kNoBone)
        vehicleBlock_TurnBone(block, block->spinBone, kAxisZ, block->spinAngle);
    if (block->secondSpinBone != kNoBone)
        vehicleBlock_TurnBone(block, block->secondSpinBone, kAxisZ, block->spinAngle);
}

// 0x82627688
void vehicleBlockWeapon_UpdateDrivenSpin(VehicleBlockWeapon* block, float dt)
{
    constexpr int32_t kDriverPart = 2;
    if (block->drivenSpinBone == kNoBone)
        return;
    if (Vehicle_CountRiders(block->vehicle, kDriverPart) > 0)
        block->drivenSpinSpeed = std::fmin(block->drivenSpinSpeed + block->drivenSpinAcceleration * dt, block->drivenTopSpinSpeed);
    else if (block->drivenSpinSpeed > 0.0f)
        block->drivenSpinSpeed = std::fmax(block->drivenSpinSpeed - block->drivenSpinDeceleration * dt, 0.0f);
    if (block->drivenSpinSpeed > 0.0f)
        block->drivenSpinAngle = WrapAngle(block->drivenSpinSpeed * dt + block->drivenSpinAngle);
    vehicleBlock_TurnBone(block, block->drivenSpinBone, kAxisZ, block->drivenSpinAngle);
    if (block->secondDrivenSpinBone != kNoBone)
        vehicleBlock_TurnBone(block, block->secondDrivenSpinBone, kAxisZ, block->drivenSpinAngle);
}

// 0x82627788
void vehicleBlockWeapon_UpdateMuzzle(VehicleBlockWeapon* block, float dt)
{
    const Vec4* const axis = block->firesAlongY ? &kAxisY : nullptr;
    const bool known = block->muzzleWasSought != 0;
    if (known)
    {
        block->lastMuzzlePosition = block->muzzlePosition;
        block->lastMuzzleDirection = block->muzzleDirection;
        block->lastMuzzleRotation = block->muzzleRotation;
    }
    block->hasMuzzle = vehicleBlock_GetMuzzlePlacement(block, &block->muzzlePosition, &block->muzzleDirection, &block->muzzleRotation, axis);
    if (known)
    {
        block->muzzleVelocity =
            block->hasMuzzle && dt > 0.0f ? Scale(Sub(block->muzzlePosition, block->lastMuzzlePosition), 1.0f / dt) : kNowhere;
        return;
    }
    block->lastMuzzlePosition = block->muzzlePosition;
    block->lastMuzzleDirection = block->muzzleDirection;
    block->lastMuzzleRotation = block->muzzleRotation;
    block->muzzleWasSought = 1;
    block->muzzleVelocity = kNowhere;
}

// 0x8225E700
int32_t vehicleBlock_GetMuzzlePlacement(VehicleBlock* block, Vec4* position, Vec4* direction, Vec4* rotation,
                                      const Vec4* axis)
{
    int32_t kind = block->firePoint;
    for (int32_t i = kFirstPoint; i <= kLastPoint; ++i)
    {
        if (const int32_t found = vehicleBlock_GetPointWorldPlacement(block->vehicle, block, static_cast<uint16_t>(kind), position,
                                                       rotation, direction, axis))
        {
            block->firePoint = kind;
            return found;
        }
        kind = kind >= kLastPoint ? kFirstPoint : kind + 1;
    }
    return 0;
}

// 0x826278E0
void vehicleBlockWeapon_UpdateAimOrigin(VehicleBlockWeapon* block)
{
    const Vec4 yaw{0.0f, std::sin(block->aimYaw * 0.5f), 0.0f, std::cos(block->aimYaw * 0.5f)};
    const Vec4 offset = Quat_Rotate(block->vehicle->rotation, Quat_Rotate(yaw, block->pitchOrigin));
    block->aimOrigin = Add(block->transform.r[3], offset);
}

// 0x82627B40
void vehicleBlockWeapon_StopShotSounds(Entity* vehicle, VehicleBlockWeapon* block)
{
    StopSound(vehicle, block, block->shotSoundHandle);
    StopSound(vehicle, block, block->emptySoundHandle);
    StopSound(vehicle, block, block->explosionSoundHandle);
}

// 0x82627BD8
void vehicleBlockWeapon_AimByCrosshair(Entity* vehicle, VehicleBlockWeapon* block)
{
    constexpr float kYawScale = -0.89999998f;
    if (block->firstPoint && (block->firstRider != nullptr) != (block->crosshairAimer != nullptr))
        block->crosshairAimer = block->firstRider;
    if (block->hasCrosshairPoint)
    {
        const Vec4& turn = kBlockTurns[block->turn];
        Vec4 way;
        if (block->hasMuzzle)
            way = InverseRotate(turn, InverseRotate(vehicle->rotation, Sub(block->crosshairPoint, block->muzzlePosition)));
        else
            way = InverseRotate(turn, Sub(InverseRotate(vehicle->rotation, Sub(block->crosshairPoint, vehicle->position)),
                                          block->localTransform.r[3]));
        Vector3_ToPitchYaw(&block->aimPitch, &block->aimYaw, way);
        return;
    }
    if (!block->crosshairAimer)
        return;
    const GameWorld* const world = block->crosshairAimer->world;
    const LevelDisplay* const cursors = world && world->level ? world->level->display : nullptr;
    float point[2];
    if (!cursors || !LevelDisplay_GetCrosshairPoint(cursors, block->crosshairAimer, point, 1))
        return;
    block->aimYaw = point[0] * kYawScale;
    block->aimPitch = -point[1];
    if (NotFinite(block->aimYaw))
        block->aimYaw = 0.0f;
}

// 0x8255A700
int32_t LevelDisplay_GetCrosshairPoint(const LevelDisplay* cursors,
                                                              const Entity* player, float* out, int32_t centred)
{
    const CrosshairCursor* const cursor = FindCursor(cursors, player);
    if (!cursor)
        return 0;
    out[0] = cursor->x;
    out[1] = cursor->y;
    if (centred)
    {
        Viewport_ApplyAspect();
        const float scale = Layout_PixelsPerUnit() / static_cast<float>(g_currentViewport.height);
        out[0] = (out[0] - Layout_Width() * 0.5f) * scale;
        out[1] = (320.0f - out[1]) * scale;
    }
    return 1;
}

// 0x82628038
void vehicleBlockWeapon_UpdateCrosshairPoint(Entity* vehicle, VehicleBlockWeapon* block)
{
    constexpr float kNear = 1.0f;
    constexpr float kFar = 100.0f;
    constexpr float kRadius = 0.15f;
    constexpr uint32_t kMask = 4;
    block->hasCrosshairPoint = 0;
    const Entity* const player = block->crosshairAimer;
    const GameWorld* const world = player ? player->world : nullptr;
    const LevelDisplay* const cursors = world && world->level ? world->level->display : nullptr;
    float point[2];
    if (!cursors || !LevelDisplay_GetCrosshairPoint(cursors, player, point, 0))
        return;
    Vec4 from, to;
    Viewport_PointToWorld(point, kNear, &from);
    Viewport_PointToWorld(point, kFar, &to);
    projectile::Query query(vehicle->world);
    query.Ignore(vehicle);
    WorldQuery_SphereCast(query.entry, &from, &to, kRadius, kMask, 0, 0, 0);
    block->crosshairPoint = to;
    block->hasCrosshairPoint = 1;
}

// 0x823A8320
void Viewport_PointToWorld(const float* point, float depth, Vec4* out)
{
    Viewport_ApplyAspect();
    const Camera* const camera = g_currentCamera;
    const float scale = 1.0f / camera->projectionScale;
    const float x = point[0] * Layout_PixelsPerUnit() - static_cast<float>(g_currentViewport.width) * 0.5f;
    const float y = point[1] * Layout_PixelsPerUnit() - static_cast<float>(g_currentViewport.height) * 0.5f;
    *out = TransformPoint(Vec4{x * (-1.0f / camera->viewportAspect) * -depth * scale, y * -depth * scale, -depth, 0.0f},
                          g_inverseViewMatrix);
}

// 0x82550120
bool vehicleBlockWeapon_IsOwnVehicleInLine(VehicleBlock* block)
{
    constexpr uint32_t kMask = 4;
    Entity* const vehicle = block->vehicle;
    Vec4 from, direction, rotation;
    vehicleBlock_GetMuzzlePlacement(block, &from, &direction, &rotation, nullptr);
    const float reach = vehicle->modelScale * vehicle->capsuleRadius * vehicle->scaleZ * 2.0f;
    Vec4 to = MulAdd(Vec3_Normalize(direction), reach, from);
    projectile::Query query(vehicle->world);
    if (!WorldQuery_CastRay(query.entry, &from, &to, kMask, 0, 0))
        return false;
    for (int32_t i = 0; i < query.entry->resultCount; ++i)
    {
        if (projectile::HitEntity(query.entry->results[i]) == vehicle)
            return true;
    }
    return false;
}

// 0x821D0B30
void vehicleBlockWeapon_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kActorPad = 2;
    auto* const self = Weapon(block);
    vehicleBlockWeapon_CreateProjectiles(self, vehicle);
    vehicleBlock_Update(self, vehicle, dt);
    vehicleBlockWeapon_UpdateMuzzle(self, dt);
    vehicleBlockWeapon_UpdateAimOrigin(self);
    const bool firing = self->triggerIsHeld && !CantFire(vehicle);
    const WorldPad* const pad = AimingPad(self, vehicle);
    const float oldPitch = self->aimPitch;
    const float oldYaw = self->aimYaw;
    const bool active = pad && pad->kind != kActorPad;
    if (!Vehicle_IsBlockSoundPlaying(vehicle, self, self->emptySoundHandle))
        self->emptySoundDelay = std::fmax(self->emptySoundDelay - dt, 0.0f);
    if (self->heldShotTimeLeft > 0.0f)
    {
        self->heldShotTimeLeft -= dt;
        if (self->heldShotTimeLeft <= 0.0f)
        {
            vehicleBlockWeapon_FireShot(vehicle, self, dt, true);
            self->heldShotTimeLeft = 0.0f;
        }
    }
    if (self->flags & kFlagByItself)
    {
        StepByItself(self, vehicle, dt);
    }
    else
    {
        if ((!pad || active) && firing)
            StepTrigger(self, vehicle, dt);
        if (!firing || (vehicle->vehicleFlags & kVehicleEMP))
            StepBurst(self, vehicle, active, dt);
        StepAim(self, vehicle, pad, active, dt);
    }
    StepHeldAnim(self, dt);
    StepTurnSound(self, vehicle, oldPitch, oldYaw, dt);
    StepOtherSounds(self, vehicle);
    self->yawHook.angle = self->aimYaw;
    self->pitchHook.angle = self->aimPitch;
    self->lowPitchHook.angle = std::fmin(self->aimPitch, 0.0f);
    self->highPitchHook.angle = std::fmax(self->aimPitch, 0.0f);
    self->shotDelay = std::fmax(self->shotDelay - dt, 0.0f);
    if (vehicle->vehicleFlags & kVehicleEMP)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    if (!Block_IsReplaying())
    {
        vehicleBlockWeapon_UpdateFiringSpin(vehicle, self, dt);
        vehicleBlockWeapon_UpdateDrivenSpin(self, dt);
    }
    if (self->yawBone != kNoBone && self->model)
    {
        void** const model = reinterpret_cast<void**>(self->model);
        for (int32_t i = 0; i < ModelInstance_GetBoneCount(model); ++i)
            vehicleBlock_RecordBone(self, static_cast<uint32_t>(i), 0);
    }
}
