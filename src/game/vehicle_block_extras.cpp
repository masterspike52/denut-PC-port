#include "game/vehicle_block_extras.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>

#include "core/caff.h"
#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/avatar_effects.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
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
#include "game/vehicle_spawn.h"
#include "game/water_query.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1;  // the vehicle's vehicleFlags
constexpr uint32_t kHasRobofix = 8;
constexpr int32_t kOnState = 1;
constexpr int32_t kOffState = 3;
constexpr int32_t kLockUntilDone = 3; // vehicleBlock_SetAnimMode's

// A torch's sounds and effects.
constexpr int32_t kSteam = 0;
constexpr int32_t kFlame = 1;

// A self-destruct's state and soundHandles.
constexpr int32_t kAtRest = 0;
constexpr int32_t kCountingDown = 1;
constexpr int32_t kGoingOff = 2;
constexpr int32_t kGoneOff = 3;
constexpr int32_t kButtonSound = 0;
constexpr int32_t kLightSound = 1;
constexpr int32_t kHeldSound = 2;
constexpr int32_t kHeldEndSound = 3;
constexpr int32_t kBlastSound = 4;
constexpr uint8_t kLightValue = 7;

constexpr int32_t kMostBlocks = 250;
constexpr int32_t kFloats = 1; // a weight's weightKind
constexpr float kWeightWait = 0.5f;

VehicleBlockLogOlympicTorch* Torch(VehicleBlock* block)
{
    return static_cast<VehicleBlockLogOlympicTorch*>(block);
}

VehicleBlockRobofix* Robofix(VehicleBlock* block)
{
    return static_cast<VehicleBlockRobofix*>(block);
}

VehicleBlockSelfDestruct* SelfDestruct(VehicleBlock* block)
{
    return static_cast<VehicleBlockSelfDestruct*>(block);
}

VehicleBlockWeight* Weight(VehicleBlock* block)
{
    return static_cast<VehicleBlockWeight*>(block);
}

void Clear(InlineArray& array)
{
    array.end = array.data;
    array.count = 0;
}

// Where the block is in its vehicle's entries, or -1.
int32_t EntryIndex(const Entity* vehicle, const VehicleBlock* block)
{
    int32_t index = 0;
    for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry, ++index)
    {
        if (entry->block == block)
            return index;
    }
    return -1;
}

bool Contains(const InlineArray& blocks, const VehicleBlock* block)
{
    auto* const end = InlineArray_End<VehicleBlock*>(blocks);
    return std::find(InlineArray_Begin<VehicleBlock*>(blocks), end, block) != end;
}

// 0x825EA928. The robofix's effect ended by itself.
void ForgetRobofixEffect(Effect* effect, void* context)
{
    auto* const vehicle = static_cast<Entity*>(context);
    if (vehicle->mendEffect == effect)
        vehicle->mendEffect = nullptr;
}

void EndRobofixEffect(Entity* vehicle)
{
    if (!vehicle->mendEffect)
        return;
    EffectManager_RemoveEffect(vehicle->world->effectManager, vehicle->mendEffect);
    vehicle->mendEffect = nullptr;
}
} // namespace

// 0x826152A0. The Xbox gives its own 1408 bytes.
void VehicleBlockLogOlympicTorch_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockLogOlympicTorch);
    sizes->paramsSize = sizeof(VehicleBlockLogOlympicTorchParams);
}

// 0x826152B8
const ObjectClass* VehicleBlockLogOlympicTorch_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockLogOlympicTorch_GetSize;
        table->init = VehicleBlockLogOlympicTorch_Init;
        table->destroy = ObjectClass_DoNothing;
        table->handleMessage = VehicleBlockLogOlympicTorch_HandleMessage;
        table->attachToVehicle = VehicleBlockLogOlympicTorch_AttachToVehicle;
        table->detachFromVehicle = vehicleBlock_DetachFromVehicle;
        table->update = VehicleBlockLogOlympicTorch_Update;
        table->fire = ObjectClass_DoNothing;
    }>();
}

// 0x82615360
int32_t VehicleBlockLogOlympicTorch_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockLogOlympicTorch*>(object);
    const auto* const params = static_cast<const VehicleBlockLogOlympicTorchParams*>(created);
    HeatState& state = self->heat;
    state.owner = reinterpret_cast<Entity*>(self);
    state.isHot = params->startsLit;
    state.isChanging = 0;
    state.isInFlames = 0;
    state.breathHitTimeLeft = 0.0f;
    state.liquidHitTimeLeft = 0.0f;
    state.probeRadius = params->probeRadius;
    state.depthShare = 0.5f;
    state.startsHot = params->startsLit;
    state.breathChangeTime = params->flameHitTime;
    state.flamesChangeTime = params->hotContactTime;
    state.selfHeatTime = 0.0f;
    state.liquidHitChangeTime = params->liquidHitTime;
    state.waterChangeTime = params->underWaterTime;
    state.freezeChangeTime = 0.0f;
    state.burnOutTime = params->selfChangeTime;
    state.recoverTime = params->selfRestoreTime;
    state.wasHitByLiquid = 0;
    state.hasChangedOver = 0;
    state.breathDamageRow = -1;
    state.liquidDamageRow = -1;
    self->emitter = AudioEmitterHandle{nullptr, 0xFFFFFFFF, -1};
    self->flameCue = params->flameCue;
    self->steamCue = params->steamCue;
    self->lastSoundKind = 0;
    self->flamePosition = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    self->flamePositionFound = 0;
    return 1;
}

// 0x82615430. Only an unlit torch can be worked on.
void VehicleBlockLogOlympicTorch_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockLogOlympicTorch*>(object);
    const int32_t type = *static_cast<const int32_t*>(message);
    if (type == kObjMsgObjectGetInteractState)
    {
        static_cast<WorldMessageInteractState*>(message)->state = self->heat.isHot == 0;
        return;
    }
    if (type == kVehicleMsgVehicleRemoved)
    {
        Entity* const vehicle = self->vehicle;
        AudioEmitter_Release(&self->emitter, true, 0);
        if (CalloutEffects_HasRunning(vehicle, &self->calloutEffects))
            CalloutEffects_Stop(vehicle, &self->calloutEffects);
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x826154B8
int32_t VehicleBlockLogOlympicTorch_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                          int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40001;
    return vehicleBlock_AttachToVehicle(block, vehicle, position, rotation, shift, flags | kSlot5Flags) != 0;
}

// 0x826154E8
void VehicleBlockLogOlympicTorch_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr uint8_t kHot = 12; // a contact's material
    auto* const self = Torch(block);
    Vec4 position;
    VehicleBlockLogOlympicTorch_GetFlamePosition(self, &position);
    HeatState_Step(&self->heat, vehicle->world, &position, vehicle);
    if (self->heat.isChanging)
    {
        VehicleBlockLogOlympicTorch_SetFlameOrSteamEffects(self, self->vehicle, kSteam, 1);
        VehicleBlockLogOlympicTorch_SetFlameOrSteamEffects(self, self->vehicle, kFlame, 0);
    }
    else
    {
        VehicleBlockLogOlympicTorch_SetFlameOrSteamEffects(self, self->vehicle, kSteam, 0);
        if (self->heat.isHot)
            VehicleBlockLogOlympicTorch_SetFlameOrSteamEffects(self, self->vehicle, kFlame, 1);
    }
    AudioEmitter_SetPosition(&self->emitter, &position);
    if (self->heat.hasChangedOver && !self->heat.isHot)
        AudioEmitter_Release(&self->emitter, true, 0);
    const InlineArray& contacts = vehicle->collisionInfo.contacts;
    self->heat.isInFlames =
        std::any_of(InlineArray_Begin<CollisionContact>(contacts), InlineArray_End<CollisionContact>(contacts),
                    [self](const CollisionContact& contact) {
                        return contact.part == Caff_Address(self) && contact.otherSurface == kHot;
                    });
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x82615620
void VehicleBlockLogOlympicTorch_SetFlameOrSteamEffects(VehicleBlockLogOlympicTorch* block, Entity* vehicle,
                                                        int32_t flame, int32_t on)
{
    const char* const name = flame ? "flameLocator" : "steamLocator";
    if (on)
        VehicleBlockLogOlympicTorch_PlayFlameOrSteamSound(block, vehicle, flame);
    if (!block->model || !vehicle->world || !vehicle->world->effectManager)
        return;
    const ModelInstanceEffects* const effects = &block->model->effects;
    for (Effect* effect = LocatorList_FindByName(effects, name); effect;
         effect = LocatorList_FindNextByName(effects, name, effect))
    {
        if (on)
            Effect_Activate(effect);
        else
            Effect_Deactivate(effect);
        if (!block->flamePositionFound)
        {
            block->flamePositionFound = 1;
            block->flamePosition = effect->position;
        }
    }
}

// 0x82615708
void VehicleBlockLogOlympicTorch_PlayFlameOrSteamSound(VehicleBlockLogOlympicTorch* block, Entity* vehicle,
                                                       int32_t kind)
{
    constexpr int32_t kSoundIndex = 4;
    if (block->lastSoundKind == kind)
        return;
    block->lastSoundKind = kind;
    const Vec4 position = block->transform.r[3];
    AudioEmitter_PlayCue(&vehicle->world->audioWorkspace, &block->emitter, kind == kFlame ? &block->flameCue : &block->steamCue,
                         nullptr, kSoundIndex, &position, nullptr, 1.0f);
}

// 0x826157B0
void VehicleBlockLogOlympicTorch_GetFlamePosition(const VehicleBlockLogOlympicTorch* block, Vec4* out)
{
    *out = TransformPoint(Direction(block->flamePosition), block->transform);
}

// 0x826199B8. The Xbox gives its own 1248 bytes.
void vehicleBlockRobofix_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockRobofix);
    sizes->paramsSize = sizeof(VehicleBlockRobofixParams);
}

// 0x826199D0
const ObjectClass* VehicleBlockRobofix_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockRobofix_InitClass>();
}

// 0x82619A18
void vehicleBlockRobofix_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockRobofix_GetSize;
    table->init = vehicleBlockRobofix_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockRobofix_HandleMessage;
    table->attachToVehicle = vehicleBlockRobofix_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockRobofix_DetachFromVehicle;
    table->update = vehicleBlockRobofix_Update;
    table->takeNetPair = vehicleBlockRobofix_TakeNetPair;
    table->fillNetPair = vehicleBlockRobofix_FillNetPair;
}

// 0x82619AC0
int32_t vehicleBlockRobofix_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockRobofix*>(object);
    const auto* const params = static_cast<const VehicleBlockRobofixParams*>(created);
    self->mendInterval = params->mendInterval;
    self->mendShare = params->mendShare;
    self->mendsBelow = params->mendsBelow;
    self->isMending = 0;
    self->effect = params->effect;
    self->soundHandle = nullptr;
    self->sound = params->sound;
    Block_ChangeState(self, kOffState, kLockUntilDone);
    return 1;
}

// 0x82619C38
void vehicleBlockRobofix_HandleMessage(Object* object, void* message)
{
    vehicleBlock_HandleMessage(object, message);
    auto* const self = static_cast<VehicleBlockRobofix*>(object);
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved)
        Block_StopSound(self->vehicle, self, self->soundHandle);
}

// 0x82619CA0
int32_t vehicleBlockRobofix_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                  uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x50001;
    auto* const self = Robofix(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->robofixCount;
    vehicle->mendTime = self->mendInterval;
    vehicle->mendShare = self->mendShare;
    vehicle->mendTimeLeft = 0.0f;
    vehicle->mendEffectId = self->effect;
    vehicle->vehicleFlags |= kHasRobofix;
    self->soundHandle = Block_MakeSound(vehicle, self->sound, vehicleBlock_PlaceAndDuckSound);
    return 1;
}

// 0x82619D50
void vehicleBlockRobofix_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Robofix(block);
    if (--vehicle->robofixCount == 0)
    {
        vehicle->vehicleFlags &= ~kHasRobofix;
        vehicle->mendShare = 0.0f;
        vehicle->mendTime = 0.0f;
        vehicle->mendTimeLeft = -1.0f;
    }
    Block_StopSound(vehicle, self, self->soundHandle);
    Block_DropSound(vehicle, self, self->soundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82619E00
void vehicleBlockRobofix_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kKind = 1; // Vehicle_CountRiders's
    bool mending;
    if (g_isOnline)
    {
        mending = vehicle->mendDelay == 0.0f && vehicle->healthShare < 1.0f;
    }
    else
    {
        const float below = Vehicle_CountRiders(vehicle, kKind) ? Robofix(block)->mendsBelow : 0.0f;
        mending = Vehicle_PickMendedBlock(vehicle, below);
        if (mending)
            vehicle->mendTimeLeft = vehicle->mendTimeLeft <= dt ? 0.0f : vehicle->mendTimeLeft - static_cast<float>(vehicle->mendSpeed) * dt;
    }
    vehicleBlockRobofix_SetActive(block, vehicle, mending);
    vehicleBlock_Update(block, vehicle, dt);
}

// 0x82619F18
void vehicleBlockRobofix_TakeNetPair(VehicleBlock* block, Entity* vehicle, int32_t* pair)
{
    vehicleBlockRobofix_SetActive(block, vehicle, pair[0]);
}

// 0x82619F20
void vehicleBlockRobofix_FillNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[1] = 0;
    pair[0] = Robofix(block)->isMending;
}

// 0x82619F38
void vehicleBlockRobofix_SetActive(VehicleBlock* block, Entity* vehicle, int32_t on)
{
    auto* const self = Robofix(block);
    if (on && !self->isMending)
    {
        vehicleBlock_SetAnimMode(self, 0);
        Block_ChangeState(self, kOnState, 1);
        Block_PlayAtVehicle(vehicle, self, self->soundHandle);
        Block_SetSlider(vehicle, self, self->soundHandle, "editing_duck", vehicle->editingDuck);
        self->isMending = 1;
    }
    else if (!on && self->isMending)
    {
        vehicleBlock_SetAnimMode(self, 0);
        Block_ChangeState(self, kOffState, kLockUntilDone);
        Block_StopSound(vehicle, self, self->soundHandle);
        self->isMending = 0;
    }
}

// 0x82201030
bool Vehicle_PickMendedBlock(Entity* vehicle, float below)
{
    if (vehicle->vehicleFlags & kHitByEmp)
    {
        vehicle->mendedBlock = nullptr;
    }
    else if (!vehicle->mendedBlock && below > 0.0f)
    {
        VehicleBlock* worst = nullptr;
        if (vehicle->looksForMend)
        {
            vehicle->looksForMend = 0;
            for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
            {
                if (entry->block->healthShare < (worst ? worst->healthShare : below))
                    worst = entry->block;
            }
        }
        if (worst)
            Vehicle_StartMendingBlock(vehicle, worst);
        else
            EndRobofixEffect(vehicle);
    }
    return vehicle->mendedBlock != nullptr;
}

// 0x825EA940
void Vehicle_StartMendingBlock(Entity* vehicle, VehicleBlock* block)
{
    vehicle->mendedBlock = block;
    EndRobofixEffect(vehicle);
    const Vec4 axis = Vehicle_GetMendedBlockAxis(vehicle);
    vehicle->mendEffect = World_SpawnEffect(vehicle->world, &vehicle->mendEffectId, &block->transform.r[3], vehicle->mendTime, &axis,
                                        nullptr, ForgetRobofixEffect, vehicle);
}

// 0x8261BD68. The Xbox gives its own 1712 bytes.
void vehicleBlockSelfDestruct_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockSelfDestruct);
    sizes->paramsSize = sizeof(VehicleBlockSelfDestructParams);
}

// 0x8261BD80
const ObjectClass* VehicleBlockSelfDestruct_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockSelfDestruct_InitClass>();
}

// 0x8261BDC8
void vehicleBlockSelfDestruct_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockSelfDestruct_GetSize;
    table->init = vehicleBlockSelfDestruct_Init;
    table->destroy = vehicleBlockSelfDestruct_Destroy;
    table->handleMessage = vehicleBlockSelfDestruct_HandleMessage;
    table->attachToVehicle = vehicleBlockSelfDestruct_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockSelfDestruct_DetachFromVehicle;
    table->update = vehicleBlockSelfDestruct_Update;
    table->refill = vehicleBlockSelfDestruct_Refill;
    table->secondUpdate = vehicleBlockSelfDestruct_SecondUpdate;
    table->fire = vehicleBlockSelfDestruct_Fire;
    table->canFire = vehicleBlockSelfDestruct_CanFire;
}

// 0x8261BE70. The Xbox resets it before its sounds' handles are cleared, over an object still all zero.
int32_t vehicleBlockSelfDestruct_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kExplosionFlags = 0x200090;
    auto* const self = static_cast<VehicleBlockSelfDestruct*>(object);
    const auto* const params = static_cast<const VehicleBlockSelfDestructParams*>(created);
    self->countdownTime = params->countdownTime;
    self->pieceCount = params->pieceCount;
    self->startLightRate = params->startLightRate;
    self->lightRateGain = (params->endLightRate - params->startLightRate) / params->countdownTime;
    self->state = kAtRest;
    vehicleBlockSelfDestruct_ResetCountdown(self);
    const auto* const world = reinterpret_cast<const GameWorld*>(Caff_Pointer(params->worldAddress));
    const int32_t damage = CollisionDamageTable_FindRow(&world->collisionEffects, params->explosionDamageTypeName);
    Explosion_Init(&self->explosion, nullptr, params->explosionTime, params->endRadius, params->startRadius, params->startStrength,
                         params->endStrength, damage, kExplosionFlags);
    std::fill(std::begin(self->soundHandles), std::end(self->soundHandles), nullptr);
    std::copy(std::begin(params->sounds), std::end(params->sounds), self->sounds);
    return 1;
}

// 0x8261BF70
void vehicleBlockSelfDestruct_Destroy(Object* object)
{
    Explosion& explosion = static_cast<VehicleBlockSelfDestruct*>(object)->explosion;
    InlineArray_Free(&explosion.reachedEntities);
    InlineArray_Free(&explosion.unk64);
    InlineArray_Free(&explosion.reachedBlocks);
}

// 0x8261BFB0
void vehicleBlockSelfDestruct_HandleMessage(Object* object, void* message)
{
    if (*static_cast<const int32_t*>(message) == kVehicleMsgVehicleRemoved)
        vehicleBlockSelfDestruct_StopSounds(static_cast<VehicleBlockSelfDestruct*>(object));
    vehicleBlock_HandleMessage(object, message);
}

// 0x8261C000
int32_t vehicleBlockSelfDestruct_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                       int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x40003;
    auto* const self = SelfDestruct(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->explosion.owner = vehicle;
    Clear(self->explosion.reachedEntities);
    Clear(self->explosion.unk64);
    for (size_t i = 0; i < std::size(self->soundHandles); ++i)
        self->soundHandles[i] = Block_MakeSound(vehicle, self->sounds[i], vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x8261C130
void vehicleBlockSelfDestruct_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    for (BlockSoundHandle*& sound : SelfDestruct(block)->soundHandles)
        Block_DropSound(vehicle, block, sound);
    vehicleBlock_DetachFromVehicle(block, vehicle, world);
}

// 0x8261C1F0. Its light turns over ever faster until the time is up.
void vehicleBlockSelfDestruct_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = SelfDestruct(block);
    const bool emp = (vehicle->vehicleFlags & kHitByEmp) != 0;
    vehicleBlockSelfDestruct_UpdateCountdownSounds(self, vehicle, dt);
    if (self->state == kCountingDown)
    {
        if (emp)
        {
            self->state = kAtRest;
            vehicleBlockSelfDestruct_ResetCountdown(self);
        }
        else
        {
            const float before = self->lightRate;
            self->lightRate = self->lightRateGain * dt + before;
            self->lightPhase += (self->lightRate + before) * (dt * 0.5f);
            while (self->lightPhase >= 1.0f)
            {
                self->lightPhase -= 1.0f;
                self->lightIsOn = self->lightIsOn == 0;
                vehicleBlock_SetModelValue(self, kLightValue, static_cast<uint8_t>(self->lightIsOn));
                if (self->lightIsOn)
                    Block_PlayAtVehicle(vehicle, self, self->soundHandles[kLightSound]);
            }
            self->timeLeft -= dt;
            if (self->timeLeft <= 0.0f)
                self->state = kGoingOff;
        }
    }
    if (emp)
        vehicleBlock_SpawnEMPSmoke(self, vehicle->world);
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x8261C350
void vehicleBlockSelfDestruct_Refill(VehicleBlock* block, Entity*)
{
    auto* const self = SelfDestruct(block);
    if (self->state != kGoneOff)
        return;
    self->state = kAtRest;
    vehicleBlockSelfDestruct_ResetCountdown(self);
}

// 0x8261C370
void vehicleBlockSelfDestruct_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr int32_t kBlastEffect = 77;
    auto* const self = SelfDestruct(block);
    if (self->state == kGoingOff)
    {
        if (self->explosion.isRunning)
        {
            if (Explosion_Step(&self->explosion))
                self->state = kGoneOff;
        }
        else
        {
            Block_PlayAtVehicle(vehicle, self, self->soundHandles[kBlastSound]);
            Vehicle_BreakIntoPieces(vehicle, self->pieceCount);
            const Vec4 position = self->transform.r[3];
            Explosion_Start(&self->explosion, &position, vehicle);
            Entity_RunCalloutsAt(vehicle, kBlastEffect, &position);
        }
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x8261C488
void vehicleBlockSelfDestruct_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    constexpr float kLightSoundTime = 1.0f;
    constexpr float kHeldSoundTime = 4.1999998f;
    auto* const self = SelfDestruct(block);
    if ((vehicle->vehicleFlags & kHitByEmp) || self->state != kAtRest)
        return;
    self->state = kCountingDown;
    Block_PlayAtVehicle(vehicle, self, self->soundHandles[kButtonSound]);
    Block_PlayAtVehicle(vehicle, self, self->soundHandles[kHeldSound]);
    self->lightSoundDelay = kLightSoundTime;
    self->heldSoundTimeLeft = kHeldSoundTime;
}

// 0x8261C528
int32_t vehicleBlockSelfDestruct_CanFire(VehicleBlock* block, Entity* vehicle)
{
    if (vehicle->vehicleFlags & kHitByEmp)
        return 2;
    return SelfDestruct(block)->state != kAtRest ? 0 : 3;
}

// 0x8261C558
void vehicleBlockSelfDestruct_ResetCountdown(VehicleBlockSelfDestruct* block)
{
    block->timeLeft = block->countdownTime;
    block->lightRate = block->startLightRate;
    block->lightIsOn = 1;
    block->lightPhase = 0.0f;
    vehicleBlock_SetModelValue(block, kLightValue, 0);
    vehicleBlockSelfDestruct_StopSounds(block);
}

// 0x8261C6F0
void vehicleBlockSelfDestruct_StopSounds(VehicleBlockSelfDestruct* block)
{
    for (BlockSoundHandle* const sound : block->soundHandles)
        Block_StopSound(block->vehicle, block, sound);
}

// 0x8261C5B8
void vehicleBlockSelfDestruct_UpdateCountdownSounds(VehicleBlockSelfDestruct* block, Entity* vehicle,
                                                                 float dt)
{
    if (block->state != kCountingDown || block->heldSoundTimeLeft <= 0.0f)
        return;
    block->lightSoundDelay -= dt;
    if (block->lightSoundDelay <= 0.0f)
    {
        Block_PlayAtVehicle(vehicle, block, block->soundHandles[kLightSound]);
        block->lightSoundDelay = 1.0f;
    }
    block->heldSoundTimeLeft -= dt;
    BlockSoundHandle* const held = block->soundHandles[kHeldSound];
    if (block->heldSoundTimeLeft > 0.0f)
    {
        if (held && !Vehicle_IsBlockSoundPlaying(vehicle, block, held))
            Block_PlayAtVehicle(vehicle, block, held);
        return;
    }
    Block_PlayAtVehicle(vehicle, block, block->soundHandles[kHeldEndSound]);
    if (Vehicle_IsBlockSoundPlaying(vehicle, block, held))
        Block_StopSound(vehicle, block, held);
}

// 0x825426C0
void Explosion_Start(Explosion* explosion, const Vec4* position,
                                                        const Entity* vehicle)
{
    explosion->timeLeft = explosion->duration;
    explosion->isRunning = 1;
    explosion->position = *position;
    Clear(explosion->reachedBlocks);
    if (vehicle)
    {
        for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
            *static_cast<VehicleBlock**>(InlineArray_Push(&explosion->reachedBlocks)) = entry->block;
    }
    Explosion_Step(explosion);
}

// 0x825DA750
void Vehicle_BreakIntoPieces(Entity* vehicle, int32_t pieces)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    if (grid->sizesAreStale)
        VehicleBlockGrid_UpdateBounds(grid);
    const auto count = static_cast<int32_t>(grid->blockCount);
    if (count <= pieces)
    {
        for (const VehicleBlockEntry* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
        {
            VehicleBlock* const block = entry->block;
            for (VehicleBlockPoint* point = block->points; point < block->pointsEnd; ++point)
                vehicleBlock_SetPointJoin(block, point, nullptr);
        }
        vehicle->groupsAreStale = 1;
        return;
    }

    const auto most = static_cast<uint32_t>(std::nearbyint(static_cast<float>(count) / static_cast<float>(pieces)));
    int32_t taken[kMostBlocks]{};
    InlineArray piece;
    InlineArray_Init(&piece, sizeof(VehicleBlock*), 2 * most, 0);
    int32_t next = 0;
    for (int32_t i = 0; i < pieces; ++i)
    {
        while (next < count && taken[next])
            ++next;
        if (next >= count)
            break;
        VehicleBlock* const first = vehicle->blocks[next].block;
        Clear(piece);
        *static_cast<VehicleBlock**>(InlineArray_Push(&piece)) = first;
        taken[next++] = 1;
        vehicleBlock_GatherPiece(first, most, &piece, taken, vehicle);
        auto* const end = InlineArray_End<VehicleBlock*>(piece);
        for (auto* block = InlineArray_Begin<VehicleBlock*>(piece); block < end; ++block)
        {
            for (const VehicleBlockPoint* point = (*block)->points; point < (*block)->pointsEnd; ++point)
            {
                if (point->joinedBlock && !Contains(piece, point->joinedBlock))
                    vehicleBlock_DisconnectFrom(*block, point->joinedBlock, false);
            }
        }
    }
    InlineArray_Free(&piece);
    vehicle->groupsAreStale = 1;
}

// 0x825DA5F8. The Xbox writes before taken for a neighbour the vehicle doesn't have; here that one is skipped.
bool vehicleBlock_GatherPiece(const VehicleBlock* block, uint32_t most,
                                                                 InlineArray* piece, int32_t* taken,
                                                                 const Entity* vehicle)
{
    constexpr int32_t kMostPoints = 128;
    bool added[kMostPoints]{};
    int32_t points = 0;
    for (const VehicleBlockPoint* point = block->points; point < block->pointsEnd && points < kMostPoints;
         ++point, ++points)
    {
        if (!point->joinedBlock)
            continue;
        const int32_t index = EntryIndex(vehicle, point->joinedBlock);
        if (index < 0 || taken[index])
            continue;
        *static_cast<VehicleBlock**>(InlineArray_Push(piece)) = point->joinedBlock;
        taken[index] = 1;
        if (piece->count >= most)
            return true;
        added[points] = true;
    }
    for (int32_t i = 0; i < points; ++i)
    {
        if (added[i] && vehicleBlock_GatherPiece(block->points[i].joinedBlock, most, piece,
                                                                                    taken, vehicle))
            return true;
    }
    return false;
}

// 0x82628E20. The Xbox gives its own 1328 bytes.
void vehicleBlockWeight_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockWeight);
    sizes->paramsSize = sizeof(VehicleBlockWeightParams);
}

// 0x82628E38
const ObjectClass* VehicleBlockWeight_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockWeight_InitClass>();
}

// 0x82628E80
void vehicleBlockWeight_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockWeight_GetSize;
    table->init = vehicleBlockWeight_Init;
    table->destroy = ObjectClass_DoNothing;
    table->handleMessage = vehicleBlockWeight_HandleMessage;
    table->attachToVehicle = vehicleBlockWeight_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockWeight_DetachFromVehicle;
    table->update = vehicleBlockWeight_Update;
    table->secondUpdate = vehicleBlockWeight_SecondUpdate;
    table->onDriverLeft = vehicleBlock_OnDriverLeft;
    table->addToPhysicsLists = vehicleBlockWeight_AddToPhysicsLists;
    table->fire = vehicleBlockWeight_Fire;
    table->takeNetPair = vehicleBlockWeight_TakeNetPair;
    table->fillNetPair = vehicleBlockWeight_FillNetPair;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlock_CanFireUnlessEmp;
}

// 0x82628F58
int32_t vehicleBlockWeight_Init(Object* object, const ObjCreateParams* created)
{
    auto* const self = static_cast<VehicleBlockWeight*>(object);
    const auto* const params = static_cast<const VehicleBlockWeightParams*>(created);
    self->weightKind = params->weightKind;
    self->heldUpWeight = params->weightKind ? params->heldUpWeight : 0.0f;
    if (self->weightKind == kFloats)
        Block_ChangeState(self, kOnState, kLockUntilDone);
    self->usesButton = params->usesButton;
    self->isOn = 1;
    self->wantsOn = 1;
    self->needsProbeChange = self->usesButton != 0;
    self->switchDelay = 0.0f;
    self->pressDelay = 0.0f;
    self->heldOnByEditing = 0;
    std::fill(std::begin(self->soundHandles), std::end(self->soundHandles), nullptr);
    std::copy(std::begin(params->sounds), std::end(params->sounds), self->sounds);
    return 1;
}

// 0x8225B3A8. One a button works comes on while it's edited.
void vehicleBlockWeight_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockWeight*>(object);
    if (*static_cast<const int32_t*>(message) == kObjMsgBanjoVehicleBlockBeingEditedChange && self->usesButton)
    {
        if (static_cast<const VehicleMessageInt*>(message)->value)
        {
            if (!self->wantsOn)
            {
                if (!self->isOn)
                    self->pressDelay = kWeightWait;
                self->wantsOn = 1;
                self->heldOnByEditing = 1;
            }
        }
        else if (self->heldOnByEditing)
        {
            self->wantsOn = 0;
            self->heldOnByEditing = 0;
            self->pressDelay = kWeightWait;
        }
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82629128
int32_t vehicleBlockWeight_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                 uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x200003;
    constexpr uint32_t kButtonFlags = 0x11000;
    constexpr uint32_t kFloatingFlag = 0x10000000;
    auto* const self = Weight(block);
    ++vehicle->weightCounts[0];
    if (self->weightKind == 0)
        vehicle->extraWeight += self->heldUpWeight;
    else if (self->weightKind == kFloats)
        vehicle->buoyancy += self->heldUpWeight;
    flags |= kSlot5Flags;
    if (self->usesButton)
        flags |= kButtonFlags;
    if (self->weightKind == kFloats)
        flags |= kFloatingFlag;
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags))
        return 0;
    for (size_t i = 0; i < std::size(self->soundHandles); ++i)
        self->soundHandles[i] = Block_MakeSound(vehicle, self->sounds[i], vehicleBlock_PlaceAndDuckSound);
    return 1;
}

// 0x82629228
void vehicleBlockWeight_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Weight(block);
    --vehicle->weightCounts[0];
    if (self->weightKind == 0)
        vehicle->extraWeight -= self->heldUpWeight;
    else if (self->weightKind == kFloats)
        vehicle->buoyancy -= self->heldUpWeight;
    for (BlockSoundHandle*& sound : self->soundHandles)
        Block_DropSound(vehicle, self, sound);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8224AE60. A press takes a random time to work, so many don't all go at once.
void vehicleBlockWeight_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Weight(block);
    vehicleBlock_Update(self, vehicle, dt);
    if (!self->usesButton)
        return;
    Block_TakeNetPair(self, vehicle);
    if (self->isOn != self->wantsOn && self->pressDelay == 0.0f)
    {
        self->switchDelay = RandomUnit() * 0.45f + 0.05f;
        self->pressDelay = 1.0f;
        return;
    }
    if (self->switchDelay > 0.0f)
    {
        if (self->switchDelay > dt)
        {
            self->switchDelay -= dt;
        }
        else
        {
            vehicleBlockWeight_PlaySwitch(self, vehicle, self->wantsOn);
            self->switchDelay = 0.0f;
            self->needsProbeChange = 1;
            self->isOn = self->wantsOn;
        }
    }
    self->pressDelay = std::fmax(self->pressDelay - dt, 0.0f);
}

// 0x821CD130. A floating one that comes on lets the vehicle sink again only from as deep as it can.
void vehicleBlockWeight_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kLess = 7.5f;
    constexpr float kMostOfAll = 0.9f;
    auto* const self = Weight(block);
    if (self->needsProbeChange && self->weightKind != kFloats)
    {
        self->needsProbeChange = 0;
    }
    else if (self->needsProbeChange && vehicle && vehicle->probeAction)
    {
        RigidBodyProbe* const probe = static_cast<HavokActionRigidBodyPhysics*>(vehicle->probeAction)->probe;
        if (probe)
            probe->unk4C = self->isOn == 0;
        if (self->isOn)
        {
            if (probe)
            {
                probe->unk104 = std::fmin(std::fmax(vehicle->probeShareVolume - kLess, 0.0f), probe->totalVolume * kMostOfAll);
                vehicle->probeVolumeShare = probe->totalVolume > 0.0f ? probe->unk104 / probe->totalVolume : 0.0f;
            }
            vehicle->probeShareVolume = probe ? probe->unk104 : 0.0f;
        }
        self->needsProbeChange = 0;
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x82629320
void vehicleBlockWeight_AddToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    if (auto* const entry = static_cast<VehicleBoatEntry*>(InlineArray_Push(&lists->boatEntries)))
        *entry = VehicleBoatEntry{Weight(block)->heldUpWeight, static_cast<uint32_t>(block->id)};
}

// 0x826292D0
void vehicleBlockWeight_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Weight(block);
    if (!self->usesButton || self->pressDelay != 0.0f || (vehicle->vehicleFlags & kHitByEmp))
        return;
    self->pressDelay = kWeightWait;
    self->wantsOn = self->isOn == 0;
}

// 0x82629368
void vehicleBlockWeight_TakeNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    auto* const self = Weight(block);
    if (self->pressDelay <= 0.0f)
    {
        if (self->isOn == pair[0])
            return;
        self->pressDelay = kWeightWait;
    }
    self->wantsOn = pair[0];
}

// 0x82274210
void vehicleBlockWeight_FillNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    const auto* const self = Weight(block);
    pair[1] = 0;
    pair[0] = self->heldOnByEditing ? 0 : self->wantsOn;
}

// 0x826293A0
void vehicleBlockWeight_PlaySwitch(VehicleBlockWeight* block, Entity* vehicle, int32_t on)
{
    vehicleBlock_SetAnimMode(block, 0);
    Block_ChangeState(block, on ? kOnState : kOffState, kLockUntilDone);
    BlockSoundHandle* const sound = block->soundHandles[on ? 0 : 1];
    Block_PlayAtVehicle(vehicle, block, sound);
    Block_SetSlider(vehicle, block, sound, "editing_duck", vehicle->editingDuck);
}
