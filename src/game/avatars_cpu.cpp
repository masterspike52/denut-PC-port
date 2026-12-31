#include "game/avatars_cpu.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <iterator>

#include "core/memory.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/entity_phantom.h"
#include "game/lift_action.h"
#include "game/multiplayer.h"
#include "game/r1_audio.h"
#include "game/rope.h"
#include "game/rope_ends.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kCalloutTurnedOff = 247;
constexpr int32_t kCalloutTurnedOn = 248;
constexpr int32_t kCalloutZap = 195;
constexpr int32_t kCalloutZapper = 196;
constexpr int32_t kZapperOn = 0;
constexpr int32_t kZapperOff = 1;
constexpr int32_t kZapperSound = 1; // of the entity's soundSlots
constexpr const char* kZappedLocator = "zapped";

constexpr const char* kLiftBody = "polySurface1";
constexpr uint32_t kLiftAtTop = 2;
constexpr uint32_t kLiftStates = 4;
constexpr float kLiftLoop = 20.0f; // how far it goes in a loop of its animation
constexpr int32_t kSoundIndex = 8;
constexpr uint32_t kFirstLiftBone = 2;

constexpr const char* kDiskSlider = "disc_speed";
constexpr float kDiskFullSpeed = 0.4f; // flt_82D8F820

EntityAvatarCPUBrightnessControlUnitState& Brightness(Entity* entity)
{
    return entity->cpuBrightnessControlUnit;
}
EntityAvatarCPUBugZapperState& Zapper(Entity* entity)
{
    return entity->cpuBugZapper;
}
EntityAvatarCPUConsoleAccessHatchState& Hatch(Entity* entity)
{
    return entity->cpuConsoleAccessHatch;
}
EntityAvatarCPULiftState& Lift(Entity* entity)
{
    return entity->cpuLift;
}
EntityAvatarCPUSpinningDiskState& Disk(Entity* entity)
{
    return entity->cpuSpinningDisk;
}

// Ends the slot's bolts, which free themselves.
void EndBolts(EntityAvatarCPUBugZapperSlot& slot)
{
    if (slot.bolts)
    {
        slot.bolts->isStopped = 1;
        slot.bolts = nullptr;
    }
}

void SendZapped(Entity* target, int32_t zapped)
{
    VehicleMessageInt message;
    WorldMessage_Init(&message, kMsgZapperState);
    message.value = zapped;
    SendTo(target, &message);
}

// Starts zapping the entity with the first slot that's free, unless one has it already.
void StartZap(Entity* self, Entity* target, GameWorld* world)
{
    EntityAvatarCPUBugZapperState& own = Zapper(self);
    auto* const slots = own.slots;
    auto* const end = slots + own.slotCount;
    if (std::any_of(slots, end, [target](const auto& slot) { return slot.target == target || slot.lastZapped == target; }))
        return;
    auto* const slot = std::find_if(slots, end, [](const auto& free) { return !free.isZapping; });
    if (slot == end)
        return;

    slot->zapTimeLeft = own.zapTime;
    slot->target = target;
    slot->bolts = new ZapperEffect(world, self, target);
    slot->isZapping = 1;
    if (self->model)
        ModelEffects_StartByName(world, Model(self), kZappedLocator, 5.0f);
    if (target->model)
        ModelEffects_StartByName(world, Model(target), kZappedLocator, 5.0f);
    StopSound(self, kZapperSound);
    Entity_RunCallouts(self, kCalloutZap, nullptr);
    SendZapped(target, 1);
}

// The hook at 0x82D9EBD0, vtable 0x82123210: takes a bone of the lift along with its body and draws its rope there.
class LiftHook final : public AnimBoneHook
{
public:
    // 0x824039B8
    void PlaceBone(const RenderGraph*, uint32_t bone, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        auto* const entity = static_cast<Entity*>(context);
        const Vec4& to = Lift(entity).bodyPosition;
        const Vec4& from = entity->position;
        Matrix44 moved = *local;
        moved.r[3] = Vec4_Add(moved.r[3], Vec4{to.x - from.x, to.y - from.y, to.z - from.z, 0.0f});
        *out = Matrix44_Multiply(moved, *parent);
        Entity_RecordBoneScale(entity, static_cast<int32_t>(bone), 1.0f);
    }
};
const LiftHook kLiftHook{}; // 0x82D9EBD0

void PlayCue(Entity* entity, AudioEmitterHandle* sound, const uint32_t* cue, const Vec4* position)
{
    AudioEmitter_PlayCue(&entity->world->audioWorkspace, sound, cue, nullptr, kSoundIndex, position, nullptr, 1.0f);
}

void SetDiskSlider(EntityAvatarCPUSpinningDiskState& own)
{
    AudioEmitter_SetSliderValue(own.cueEmitter.emitter, kDiskSlider, own.currentSpeed / kDiskFullSpeed * 100.0f);
    LevelScript_RecordCueSlider(own.cueEmitter.emitter, kDiskSlider);
}
} // namespace

// 0x823FFEC0
const ObjectClass* EntityAvatarCPUBrightnessControlUnit_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUBrightnessControlUnit_GetSize;
        table.init = EntityAvatarCPUBrightnessControlUnit_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUBrightnessControlUnit_HandleMessage;
        table.step = EntityAvatarCPUBrightnessControlUnit_Step;
        return table;
    }();
    return &objectClass;
}

// 0x823FFEA8. The Xbox's own entity is 2768 bytes.
void EntityAvatarCPUBrightnessControlUnit_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUBrightnessControlUnitParams);
}

// 0x823FFF48. The Xbox leaves the bolt head unset until its message.
int32_t EntityAvatarCPUBrightnessControlUnit_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarCPUBrightnessControlUnitState& own = Brightness(AsEntity(object));
    const auto& unit = *static_cast<const EntityAvatarCPUBrightnessControlUnitParams*>(params);
    own.isTurnedDown = 0;
    own.brightnessChange = unit.brightnessChange;
    own.initialColour = unit.initialColour;
    return 1;
}

// 0x823FFF70
void EntityAvatarCPUBrightnessControlUnit_Step(Entity* entity, GameWorld* world)
{
    const EntityAvatarCPUBrightnessControlUnitState& own = Brightness(entity);
    if (!own.isTurnedDown)
    {
        float colour[4];
        Color_UnpackArgb(own.initialColour, colour);
        const Vec4 tint{colour[0], colour[1], colour[2], 1.0f};
        avatar_SetTintColor(entity, &tint, 1.0f, 1);
        ModelInstance_SetGlow(Model(entity), 1.0f, 1.0f, 1, 1);
    }
    else if (own.isTurnedDown == 1)
    {
        ModelInstance_SetGlow(Model(entity), 0.0f, 1.0f, 1, 1);
    }
    avatar_Step(entity, world);
}

// 0x82400058
void EntityAvatarCPUBrightnessControlUnit_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUBrightnessControlUnitState& own = Brightness(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    switch (type)
    {
    case kObjMsgAvatarGetDrawIndicator:
        if (own.boltHead)
            SendTo(own.boltHead, message);
        return;
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == own.boltHead)
            own.boltHead = nullptr;
        break;
    case kObjMsgSceneBegin:
        Entity_RegisterBoltHead(entity, 1, 1, 0, 0.0f, 0.0f, 0);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.isTurnedDown != 0;
        return;
    case kObjMsgBanjoBoltHeadRegister:
    {
        const auto& bolt = *static_cast<const WorldMessageBoltHeadRegister*>(message);
        if (bolt.turnedEntity == entity)
            own.boltHead = bolt.boltHead;
        break;
    }
    case kObjMsgBanjoBoltHeadActivated:
    case kObjMsgBanjoChallengeObjectsInitialised:
    case kMsgNotifyFinish:
        if (own.isTurnedDown == 1)
        {
            entity->world->environment->records[0].intensity += own.brightnessChange;
            own.isTurnedDown = 0;
            Entity_RunCallouts(entity, kCalloutTurnedOn, nullptr);
        }
        else if (!own.isTurnedDown && type == kObjMsgBanjoBoltHeadActivated)
        {
            entity->world->environment->records[0].intensity -= own.brightnessChange;
            own.isTurnedDown = 1;
            Entity_RunCallouts(entity, kCalloutTurnedOff, nullptr);
        }
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x824001F8
const ObjectClass* EntityAvatarCPUBugZapper_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUBugZapper_GetSize;
        table.init = EntityAvatarCPUBugZapper_Init;
        table.destroy = EntityAvatarCPUBugZapper_Destroy;
        table.handleMessage = EntityAvatarCPUBugZapper_HandleMessage;
        table.step = EntityAvatarCPUBugZapper_Step;
        table.stepAfterPhysics = EntityAvatarCPUBugZapper_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824001E0. The Xbox's own entity is 3120 bytes.
void EntityAvatarCPUBugZapper_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUBugZapperParams);
}

// 0x82400288
int32_t EntityAvatarCPUBugZapper_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarCPUBugZapperState& own = Zapper(AsEntity(object));
    const auto& zapper = *static_cast<const EntityAvatarCPUBugZapperParams*>(params);
    own.zappedType = ObjType_FindByName(zapper.zappedTypeName);
    own.zapTime = zapper.zapTime;
    own.state = kZapperOff;
    own.slotCount = zapper.slotCount;
    own.slots = static_cast<EntityAvatarCPUBugZapperSlot*>(
        Mem_Alloc(static_cast<uint32_t>(sizeof(EntityAvatarCPUBugZapperSlot)) * static_cast<uint32_t>(own.slotCount)));
    std::fill_n(own.slots, own.slotCount, EntityAvatarCPUBugZapperSlot{});
    own.boxSizeX = zapper.boxSizeX;
    own.boxSizeY = zapper.boxSizeY;
    own.boxSizeZ = zapper.boxSizeZ;
    return 1;
}

// 0x82400380
void EntityAvatarCPUBugZapper_Destroy(Object* object)
{
    EntityAvatarCPUBugZapperState& own = Zapper(AsEntity(object));
    for (int32_t i = 0; i < own.slotCount; ++i)
        EndBolts(own.slots[i]);
    Mem_Free(own.slots);
}

// 0x824003E8. What has been zapped for long enough goes, as squares that fly off.
void EntityAvatarCPUBugZapper_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUBugZapperState& own = Zapper(entity);
    if (own.state == kZapperOn)
    {
        for (int32_t i = 0; i < own.slotCount; ++i)
        {
            EntityAvatarCPUBugZapperSlot& slot = own.slots[i];
            if (!slot.isZapping)
                continue;
            slot.zapTimeLeft -= entity->frameTime;
            if (slot.zapTimeLeft > 0.0f)
                continue;
            new EntityBreakUpEffect(slot.target->world, slot.target, 1, 0, nullptr, nullptr, nullptr, nullptr);
            slot.lastZapped = slot.target;
            slot.target = nullptr;
            EndBolts(slot);
            slot.isZapping = 0;
        }
    }
    avatar_Step(entity, world);
}

// 0x82400538
void EntityAvatarCPUBugZapper_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUBugZapperState& own = Zapper(entity);
    if (own.state == kZapperOn)
    {
        EntityPhantom_Update(&own.boxPhantom, nullptr, nullptr);
        for (Entity** found = InlineArray_Begin<Entity*>(own.boxPhantom.entities);
             found < InlineArray_End<Entity*>(own.boxPhantom.entities); ++found)
        {
            if ((*found)->tag == own.zappedType)
                StartZap(entity, *found, world);
        }
        for (int32_t i = 0; i < own.slotCount; ++i)
        {
            const EntityAvatarCPUBugZapperSlot& slot = own.slots[i];
            if (slot.isZapping && slot.target)
                PullTo(slot.target, own.zapPoint, Vec4{});
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82400870
void EntityAvatarCPUBugZapper_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUBugZapperState& own = Zapper(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
        EntityPhantom_SetUpBox(&own.boxPhantom, entity, own.boxSizeX, own.boxSizeY, own.boxSizeZ, nullptr, nullptr, 0, 0);
        EntityPhantom_AddToWorld(&own.boxPhantom);
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        EntityPhantom_DropEntity(&own.boxPhantom, removed);
        if (removed == object)
            EntityPhantom_TearDown(&own.boxPhantom);
        break;
    }
    case kObjMsgSceneBegin:
    {
        Entity_RegisterBoltHead(entity, 1, 1, 0, 0.0f, 0.0f, 0);
        EntityAvatarCPUBugZapper_ShowEffects(entity, 0);
        const Effect* const locator = LocatorList_FindByName(&Model(entity)->effects, kZappedLocator);
        own.zapPoint = locator ? Vec4_Add(entity->position, locator->placedPosition) : entity->position;
        break;
    }
    case kObjMsgBanjoBoltHeadActivated:
        if (own.state == kZapperOn)
            EntityAvatarCPUBugZapper_SetState(entity, kZapperOff);
        else if (own.state == kZapperOff)
            EntityAvatarCPUBugZapper_SetState(entity, kZapperOn);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x824009B8
void EntityAvatarCPUBugZapper_SetState(Entity* entity, int32_t state)
{
    EntityAvatarCPUBugZapperState& own = Zapper(entity);
    if (state == kZapperOn)
    {
        if (!CalloutEffects_HasRunning(entity, &own.switchEffects))
        {
            StartEffects(entity, kCalloutTurnedOn, &own.switchEffects);
            StartEffects(entity, kCalloutZapper, &own.switchEffects);
        }
        EntityAvatarCPUBugZapper_ShowEffects(entity, 1);
        Entity_SetModelValue(entity, 2, 1, false);
    }
    else if (state == kZapperOff)
    {
        if (!CalloutEffects_HasRunning(entity, &own.switchEffects))
        {
            StartEffects(entity, kCalloutTurnedOff, &own.switchEffects);
            StartEffects(entity, kCalloutZapper, &own.switchEffects);
        }
        EntityAvatarCPUBugZapper_ShowEffects(entity, 0);
        Entity_SetModelValue(entity, 2, 0, false);
        CalloutEffects_Stop(entity, &own.switchEffects);
        Entity_RunCallouts(entity, kCalloutTurnedOff, nullptr);
        Entity_SetBoltHeadActive(entity, 1);
        for (int32_t i = 0; i < own.slotCount; ++i)
        {
            EntityAvatarCPUBugZapperSlot& slot = own.slots[i];
            if (slot.target)
            {
                StopPulling(slot.target);
                SendZapped(slot.target, 0);
            }
            slot.isZapping = 0;
            slot.lastZapped = nullptr;
            slot.target = nullptr;
            EndBolts(slot);
        }
    }
    own.state = state;
}

// 0x82400C10
void EntityAvatarCPUBugZapper_ShowEffects(Entity* entity, int32_t value)
{
    if (HasEffects(entity))
        SetEffects(entity, "effectLocator1", value);
}

// 0x821E2FF0
const ObjectClass* EntityAvatarCPUConsoleAccessHatch_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUConsoleAccessHatch_GetSize;
        table.init = EntityAvatarCPUConsoleAccessHatch_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUConsoleAccessHatch_HandleMessage;
        return table;
    }();
    return &objectClass;
}

// 0x82400CB0. The Xbox's own entity is 2816 bytes.
void EntityAvatarCPUConsoleAccessHatch_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUConsoleAccessHatchParams);
}

// 0x82400CC8
int32_t EntityAvatarCPUConsoleAccessHatch_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUConsoleAccessHatchState& own = Hatch(entity);
    const auto& hatch = *static_cast<const EntityAvatarCPUConsoleAccessHatchParams*>(params);
    own.startPosition = entity->position;
    own.movedPosition = Vec4_FromFloats(hatch.movedPosition);
    own.challengeBits = hatch.challengeBits;
    return 1;
}

// 0x82400D18
void EntityAvatarCPUConsoleAccessHatch_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    const EntityAvatarCPUConsoleAccessHatchState& own = Hatch(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if ((type == kMsgFullyInitialised || type == kMsgNotifyFinish) && (entity->world->level->gameRef & own.challengeBits))
        MoveTo(entity, type == kMsgFullyInitialised ? own.movedPosition : own.startPosition);
    avatar_HandleMessage(object, message);
}

// 0x824031E0
const ObjectClass* EntityAvatarCPULift_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPULift_GetSize;
        table.init = EntityAvatarCPULift_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPULift_HandleMessage;
        table.step = EntityAvatarCPULift_Step;
        table.stepAfterPhysics = EntityAvatarCPULift_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824031C8. The Xbox's own entity is 2880 bytes.
void EntityAvatarCPULift_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPULiftParams);
}

// 0x82403270. The Xbox leaves the action, its body and the state its sound is for unset until later.
int32_t EntityAvatarCPULift_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPULiftState& own = Lift(entity);
    const auto& lift = *static_cast<const EntityAvatarCPULiftParams*>(params);
    const float distance = std::fabs(lift.travel);
    own.waitTime = lift.waitTime;
    own.travel = lift.travel;
    own.state = 3;
    own.speed = distance / lift.travelTime;
    own.motorStrength = lift.motorStrength;
    own.motorDamping = lift.motorDamping;
    own.moveCue = lift.moveCue;
    own.stopCue = lift.stopCue;
    own.animation = lift.animation;
    own.animationShare = 0.0f;
    own.cueEmitter = AudioEmitterHandle{nullptr, 0xFFFFFFFF, -1};
    own.bodyPosition = entity->position;
    own.previousPosition = entity->position;
    own.animationTravel = Vec4{0.0f, kLiftLoop, 0.0f, 0.0f};
    if (own.animation)
    {
        AnimMixParams mix;
        mix.blendType = 32;
        mix.layerFade = 0.2f;
        mix.endMode = 64;
        mix.playFade = 0.2f;
        avatar_PlayAnimInSlot(entity, 0, &mix, &own.animation);
    }
    if (entity->animPlayer)
    {
        const auto bones = static_cast<uint32_t>(ModelInstance_GetBoneCount(entity->model));
        for (uint32_t bone = kFirstLiftBone; bone < bones; ++bone)
            AnimPlayer_HookBone(entity->animPlayer, static_cast<uint16_t>(bone), &kLiftHook, entity);
    }
    entity->sphereRadius = Size(entity) + distance;
    return 1;
}

// 0x82403430
void EntityAvatarCPULift_Step(Entity* entity, GameWorld* world)
{
    if (!g_isOnline)
    {
        AudioEmitter_SetPosition(&Lift(entity).cueEmitter, &Lift(entity).bodyPosition);
        EntityAvatarCPULift_UpdateMotion(entity);
    }
    avatar_Step(entity, world);
}

// 0x82403498. It stands still while the world's group 2 is held.
void EntityAvatarCPULift_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    if (!g_isOnline)
    {
        EntityAvatarCPULiftState& own = Lift(entity);
        own.liftAction->isRunning = !world->holds.holdCounts[2] && world->holds.releaseTimers[2] <= 0.0f;
        own.bodyPosition = HavokRigidBody_GetCurrentPosition(own.body);
        own.state = static_cast<int32_t>(own.liftAction->phase);
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82403540
void EntityAvatarCPULift_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPULiftState& own = Lift(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneAvatarRemoved &&
        static_cast<const WorldMessageAvatarInserted*>(message)->object == object)
    {
        StopHandle(&own.cueEmitter);
        if (own.liftAction && HavokAction_World(own.liftAction))
        {
            WorldPhysics_RemoveAction(&entity->world->physics, own.liftAction);
            hkpArrayAction_RemoveEntity(own.liftAction, avatar_FindPhysicsPartsByName(entity, kLiftBody, nullptr)->body);
            HavokReferencedObject_RemoveReference(own.liftAction);
        }
    }
    avatar_HandleMessage(object, message);

    if (type == kObjMsgSceneBegin)
    {
        HavokRigidBody* const body = avatar_FindPhysicsPartsByName(entity, kLiftBody, nullptr)->body;
        if (g_isOnline)
        {
            hkpRigidBody_SetMotionType(body, 6, 1, 0);
            Avatar_HoldAnimLayer(entity, 0);
        }
        else
        {
            hkpRigidBody_SetDeactivatorType(body, 1);
            hkpEntity_Activate(body);
            own.bodyPosition = HavokEntity_Position(body);
            own.liftAction = NewAction<HavokActionLift>(HavokConstraint_Data(hkpEntity_GetConstraint(body, 0)),
                                                 std::max(own.travel, 0.0f), std::min(own.travel, 0.0f), own.speed,
                                                 own.speed, own.waitTime, own.motorStrength, own.motorDamping, 0, 3);
            hkpArrayAction_AddEntity(own.liftAction, body);
            own.body = body;
            AddAction(&entity->world->physics, own.liftAction);
        }
        ++entity->noCarryCount;
    }
    else if (type == kObjMsgBanjoAvatarStickyBallCheckAttach)
    {
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
    }
}

// 0x824037A0
void EntityAvatarCPULift_UpdateMotion(Entity* entity)
{
    EntityAvatarCPULiftState& own = Lift(entity);
    if (own.bodyPosition.x != own.previousPosition.x || own.bodyPosition.y != own.previousPosition.y || own.bodyPosition.z != own.previousPosition.z)
    {
        const float direction = own.state ? 1.0f : -1.0f;
        own.animationShare += direction * (Vec4_Distance3(own.bodyPosition, own.previousPosition) / Vec4_Length3(own.animationTravel)) * 0.25f;
        if (own.animationShare < 0.0f)
            own.animationShare = std::max(own.animationShare + 1.0f, 0.0f);
        else if (own.animationShare > 1.0f)
            own.animationShare = std::min(own.animationShare - 1.0f, 1.0f);
    }
    Avatar_SetAnimLayerTime(entity, 0, own.animationShare);
    Avatar_HoldAnimLayer(entity, 0);

    const auto state = static_cast<uint32_t>(own.state);
    if (state < kLiftStates && own.cueState != own.state)
    {
        StopHandle(&own.cueEmitter);
        const uint32_t* const cue = state < kLiftAtTop ? &own.moveCue : &own.stopCue;
        if (*cue)
            PlayCue(entity, &own.cueEmitter, cue, &own.bodyPosition);
    }
    own.previousPosition = own.bodyPosition;
    own.cueState = own.state;
}

// 0x82403BB0
const ObjectClass* EntityAvatarCPUSpinningDisk_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUSpinningDisk_GetSize;
        table.init = EntityAvatarCPUSpinningDisk_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUSpinningDisk_HandleMessage;
        table.step = EntityAvatarCPUSpinningDisk_Step;
        table.stepAfterPhysics = EntityAvatarCPUSpinningDisk_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// The Xbox's own entity is 2816 bytes; it shares EntityAvatarFxMotionBlur_GetSize.
void EntityAvatarCPUSpinningDisk_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUSpinningDiskParams);
}

// 0x82403C40. The Xbox leaves the speed and the part to the scene's start.
int32_t EntityAvatarCPUSpinningDisk_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarCPUSpinningDiskState& own = Disk(AsEntity(object));
    const auto& disk = *static_cast<const EntityAvatarCPUSpinningDiskParams*>(params);
    std::copy(std::begin(disk.actSpeeds), std::end(disk.actSpeeds), own.actSpeeds);
    own.cueEmitter = AudioEmitterHandle{nullptr, 0xFFFFFFFF, -1};
    own.cue = disk.cue;
    return 1;
}

// 0x82403CB0
void EntityAvatarCPUSpinningDisk_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUSpinningDiskState& own = Disk(entity);
    Vec4 position = entity->position;
    position.y += 1.0f;
    if (own.cue && !AudioEmitter_IsPlaying(&own.cueEmitter))
    {
        SetDiskSlider(own);
        PlayCue(entity, &own.cueEmitter, &own.cue, &position);
    }
    SetDiskSlider(own);
    AudioEmitter_SetPosition(&own.cueEmitter, &position);
    avatar_Step(entity, world);
}

// 0x82403DE8
void EntityAvatarCPUSpinningDisk_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    HavokRigidBody* const body = Disk(entity).diskPart->body;
    if (!hkpEntity_IsActive(body))
        hkpEntity_Activate(body);
    avatar_StepAfterPhysics(entity, world);
}

// 0x82403E38
void EntityAvatarCPUSpinningDisk_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUSpinningDiskState& own = Disk(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        own.diskPart = avatar_FindPhysicsPartsByName(entity, "LargeDisk", nullptr);
        HavokRigidBody* const body = own.diskPart->body;
        hkpRigidBody_SetDeactivatorType(body, 1);
        void* const constraint = hkpEntity_GetConstraint(body, 0);
        void* const data = HavokConstraint_Data(constraint);
        own.currentSpeed = 0.0f;
        if (g_isOnline)
        {
            own.currentSpeed = own.actSpeeds[6];
        }
        else
        {
            int32_t index = 0;
            uint8_t kind = 0;
            WorldChallenges_FindActOfLevel(&entity->world->assetId, &index, &kind);
            if (kind)
                own.currentSpeed = own.actSpeeds[std::min(kind - 1, 6)];
        }
        HavokLimitedHinge_SetVelocityMotor(data, -FLT_MAX, FLT_MAX, own.currentSpeed, false);
        hkpLimitedHingeConstraintData_SetMotorEnabled(data, constraint, true);
    }
    else if (type == kObjMsgSceneEnd)
    {
        StopHandle(&own.cueEmitter);
    }
    avatar_HandleMessage(object, message);
}
