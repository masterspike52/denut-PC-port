#include "game/vehicle_block_vacomatic.h"

#include <algorithm>
#include <cstdint>
#include <vector>

#include "core/array.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/actor_body.h"
#include "game/asset_handlers.h"
#include "game/avatar_callouts.h"
#include "game/avatar_effects.h"
#include "game/avatars_nutty_acres.h"
#include "game/entity.h"
#include "game/multiplayer.h"
#include "game/state_attack.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_messages.h"
#include "libraries/havok.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kSuckPoint = 19; // the kinds of its model's points
constexpr int32_t kBlowPoint = 20;
constexpr uint8_t kEditedValue = 1; // its model's value

VehicleBlockVacomatic* Vacomatic(VehicleBlock* block)
{
    return static_cast<VehicleBlockVacomatic*>(block);
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

HavokReferencedObject* MakeBox(const Vec4& half)
{
    constexpr int32_t kBoxSize = 0x30;
    constexpr int32_t kShapeMemoryClass = 39;
    return hkpBoxShape_ctor(AllocHavokObject(kBoxSize, kShapeMemoryClass), &half, 0.0f);
}

HavokReferencedObject* MakePhantom(HavokReferencedObject* shape)
{
    constexpr int32_t kPhantomSize = 0x160;
    constexpr int32_t kPhantomMemoryClass = 49;
    constexpr uint32_t kPhantomFilter = 0x13;
    const Matrix44 transform{
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}};
    return hkpSimpleShapePhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), shape, &transform,
                                      kPhantomFilter);
}

void DropReference(HavokReferencedObject*& object)
{
    if (object)
        HavokReferencedObject_RemoveReference(object);
    object = nullptr;
}

Vec4 HalfSize(const float (&size)[3])
{
    return Vec4{size[0] * 0.5f, size[1] * 0.5f, size[2] * 0.5f, 0.0f};
}

// Places the phantom turned as the block is, its middle the offset from the point.
void MovePhantom(HavokReferencedObject* phantom, const Vec4& rotation, const Vec4& offset, const Vec4& point)
{
    Matrix44 transform;
    hkRotation_setFromQuaternion(&transform, &rotation);
    transform.r[3] = Add(Quat_Rotate(rotation, Direction(offset)), point);
    hkpShapePhantom_setTransform(phantom, &transform);
}

// The objects of what overlaps the phantom, null for a body without one.
class Overlaps final : public HavokCdBodyPairCollector
{
public:
    void AddCdBodyPair(const HavokCdBody*, const HavokCdBody* other) override
    {
        while (const HavokCdBody* const parent = HavokCdBody_Parent(other))
            other = parent;
        void* const owner = HavokCollidable_Owner(other);
        auto* const entity = owner ? static_cast<Entity*>(HavokEntity_UserData(owner)) : nullptr;
        entities.push_back(entity);
        if (entity && HavokCollidable_Entity(other))
            solid = true;
    }

    std::vector<Entity*> entities;
    bool solid = false; // set once one of them is an entity's rather than a phantom's
};

VacomaticHeld* HeldBegin(const VehicleBlockVacomatic* self)
{
    return reinterpret_cast<VacomaticHeld*>(self->heldEntities->begin);
}

VacomaticHeld* HeldEnd(const VehicleBlockVacomatic* self)
{
    return reinterpret_cast<VacomaticHeld*>(self->heldEntities->end);
}

bool IsHeld(const VehicleBlockVacomatic* self, const Entity* entity)
{
    return std::any_of(HeldBegin(self), HeldEnd(self),
                       [entity](const VacomaticHeld& held) { return held.entity == entity; });
}

void EndEffects(VehicleBlockVacomatic* self)
{
    for (VacomaticEffects& effects : self->blowOutEffects)
    {
        if (!effects.isRunning)
            continue;
        CalloutEffects_Stop(self->vehicle, &effects.effects);
        effects.isRunning = 0;
    }
}

ParticleSpawnParams ParamsAt(const Vec4& position)
{
    ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    params.flags = 1;
    params.position[0] = position.x;
    params.position[1] = position.y;
    params.position[2] = position.z;
    return params;
}

void AskToSuckUp(const VehicleBlockVacomatic* self, Entity* entity, int32_t take, WorldMessageSuckUpQuery* message)
{
    WorldMessage_Init(message, kObjMsgAvatarSuckUpQuery);
    message->takesIt = take;
    message->suckPosition = self->suckPosition;
    message->blowPosition = self->blowPosition;
    message->blowDirection = self->blowDirection;
    entity->objectClass->handleMessage(reinterpret_cast<Object*>(entity), message);
}

// Takes it in, when it lets itself be.
void TakeIn(VehicleBlockVacomatic* self, Entity* vehicle, Entity* entity)
{
    WorldMessageSuckUpQuery message;
    AskToSuckUp(self, entity, 1, &message);
    if (message.callout)
    {
        for (VacomaticEffects& effects : self->blowOutEffects)
        {
            if (effects.isRunning)
                continue;
            ParticleSpawnParams params = ParamsAt(self->blowPosition);
            if (vehicle->world)
                AvatarCallout_RunWithId(entity->callouts, message.callout, AvatarCallout_RunKeepingEffects, &params, vehicle,
                                     &effects.effects);
            effects.isRunning = 1;
            break;
        }
    }
    if (message.isAccepted)
    {
        ParticleSpawnParams params = ParamsAt(self->suckPosition);
        Entity_RunCallouts(vehicle, self->takeInCallout, &params);
        auto* const held = static_cast<VacomaticHeld*>(Array_Push(&self->heldEntities));
        held->entity = entity;
        held->timeLeft = self->holdTime;
    }
}

// Counts down what it holds, and blows it out as its time is up.
void BlowOut(VehicleBlockVacomatic* self, Entity* vehicle, const Vec4& velocity, float dt)
{
    for (VacomaticHeld* held = HeldBegin(self); held < HeldEnd(self);)
    {
        held->timeLeft -= dt;
        if (held->timeLeft > 0.0f)
        {
            ++held;
            continue;
        }
        ParticleSpawnParams params = ParamsAt(self->blowPosition);
        Entity_RunCallouts(vehicle, self->blowOutCallout, &params);
        ActorMoveToMessage message{};
        WorldMessage_Init(&message, kObjMsgAvatarMoveToPosition);
        message.position = self->blowPosition;
        message.velocity = velocity;
        held->entity->objectClass->handleMessage(reinterpret_cast<Object*>(held->entity), &message);
        Array_RemoveElement(self->heldEntities, held);
    }
}
} // namespace

// 0x82623180. The Xbox gives its own 2096 bytes.
void vehicleBlockVacomatic_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockVacomatic);
    sizes->paramsSize = sizeof(VehicleBlockVacomaticParams);
}

// 0x82623198
const ObjectClass* VehicleBlockVacomatic_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockVacomatic_InitClass>();
}

// 0x826231E0
void vehicleBlockVacomatic_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockVacomatic_GetSize;
    table->init = vehicleBlockVacomatic_Init;
    table->destroy = vehicleBlockVacomatic_Destroy;
    table->handleMessage = vehicleBlockVacomatic_HandleMessage;
    table->attachToVehicle = vehicleBlockVacomatic_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockVacomatic_DetachFromVehicle;
    table->update = vehicleBlockVacomatic_Update;
    table->secondUpdate = vehicleBlockVacomatic_SecondUpdate;
    table->enterWorld = vehicleBlockVacomatic_EnterWorld;
    table->leaveWorld = vehicleBlockVacomatic_LeaveWorld;
    table->onDriverEntered = vehicleBlockVacomatic_OnDriverEntered;
    table->onDriverLeft = vehicleBlockVacomatic_OnDriverLeft;
}

// 0x82623298
int32_t vehicleBlockVacomatic_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kHeldRoom = 5;
    auto* const self = static_cast<VehicleBlockVacomatic*>(object);
    const auto* const params = static_cast<const VehicleBlockVacomaticParams*>(created);
    self->takeInCallout = AvatarCallout_FindId(params->takeInCallout);
    self->blowOutCallout = AvatarCallout_FindId(params->blowOutCallout);
    self->holdTime = params->holdTime;
    self->onSoundHandle = nullptr;
    self->onSound = params->onSound;
    self->secondOnSoundHandle = nullptr;
    self->secondOnSound = params->secondOnSound;
    self->blockedSoundHandle = nullptr;
    self->blockedSound = params->blockedSound;
    self->offSoundHandle = nullptr;
    self->offSound = params->offSound;

    self->pullHalfSize = HalfSize(params->pullBoxSize);
    self->pullOffset = Vec4{0.0f, 0.0f, self->pullHalfSize.z, 0.0f};
    self->pullShape = MakeBox(self->pullHalfSize);
    self->pullPhantom = MakePhantom(self->pullShape);
    self->takeInHalfSize = HalfSize(params->takeInBoxSize);
    self->takeInOffset = Vec4{0.0f, 0.0f, self->takeInHalfSize.z, 0.0f};
    self->takeInShape = MakeBox(self->takeInHalfSize);
    self->takeInPhantom = MakePhantom(self->takeInShape);
    self->freeHalfSize = HalfSize(params->freeBoxSize);
    self->freeOffset = Vec4{0.0f, 0.0f, -params->freeBoxDistance, 0.0f};
    self->freeShape = MakeBox(self->freeHalfSize);
    self->freePhantom = MakePhantom(self->freeShape);

    self->suckPointKind = kSuckPoint;
    self->blowPointKind = kBlowPoint;
    self->blowOutSpeed = params->blowOutSpeed;
    self->onRequests = 0;
    self->unk664 = params->unk544;
    self->heldEntities = Array_Create(sizeof(VacomaticHeld), kHeldRoom);
    vehicleBlock_SetModelValue(self, kEditedValue, 0);
    self->ownsAnimPlayer = 0;
    return 1;
}

// 0x826236D8
void vehicleBlockVacomatic_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockVacomatic*>(object);
    DropReference(self->pullPhantom);
    DropReference(self->pullShape);
    DropReference(self->takeInPhantom);
    DropReference(self->takeInShape);
    DropReference(self->freePhantom);
    DropReference(self->freeShape);
    if (self->heldEntities)
        Mem_Free(self->heldEntities);
    self->heldEntities = nullptr;
}

// 0x82623828
void vehicleBlockVacomatic_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockVacomatic*>(object);
    switch (*static_cast<const int32_t*>(message))
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        for (VacomaticHeld* held = HeldBegin(self); held < HeldEnd(self);)
        {
            if (held->entity == removed)
                Array_RemoveElement(self->heldEntities, held);
            else
                ++held;
        }
        break;
    }
    case kObjMsgSceneEnd:
        EndEffects(self);
        break;
    case kVehicleMsgVehicleRemoved:
        vehicleBlockVacomatic_StopSounds(self);
        EndEffects(self);
        break;
    case kObjMsgBanjoVehicleBlockBeingEditedChange:
        vehicleBlock_SetModelValue(self, kEditedValue, static_cast<const VehicleMessageInt*>(message)->value != 0);
        break;
    case kObjMsgBanjoVehicleBlockGetEditHelperSwitch:
    {
        auto* const answer = static_cast<WorldMessageEditHelperSwitch*>(message);
        answer->modelValueIndex = kEditedValue;
        answer->modelValue = 0;
        return;
    }
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82623970
int32_t vehicleBlockVacomatic_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x260003;
    auto* const self = Vacomatic(block);
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    self->onSoundHandle = Block_MakeSound(vehicle, self->onSound, vehicleBlock_PlaceSoundAtVehicle);
    self->secondOnSoundHandle = Block_MakeSound(vehicle, self->secondOnSound, vehicleBlock_PlaceSoundAtVehicle);
    self->blockedSoundHandle = Block_MakeSound(vehicle, self->blockedSound, vehicleBlock_PlaceSoundAtVehicle);
    self->offSoundHandle = Block_MakeSound(vehicle, self->offSound, vehicleBlock_PlaceSoundAtVehicle);
    return 1;
}

// 0x82623A60
void vehicleBlockVacomatic_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Vacomatic(block);
    Block_DropSound(vehicle, self, self->onSoundHandle);
    Block_DropSound(vehicle, self, self->secondOnSoundHandle);
    Block_DropSound(vehicle, self, self->blockedSoundHandle);
    Block_DropSound(vehicle, self, self->offSoundHandle);
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x82623B08
void vehicleBlockVacomatic_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kFull = 100.0f;
    constexpr float kFadeRate = 200.0f;
    constexpr const char* kSlider = "vacuum_blocked_volume";
    auto* const self = Vacomatic(block);
    if (!g_isOnline)
    {
        if (self->onRequests)
        {
            Entity* const own = self->vehicle;
            bool fading = false;
            if (self->isBlocked)
            {
                if (!self->wasBlocked)
                {
                    Block_StopSound(own, self, self->offSoundHandle);
                    self->blockedVolume = 0.0f;
                    Block_PlayAtVehicle(own, self, self->blockedSoundHandle);
                }
                fading = self->blockedVolume < kFull;
                if (fading)
                    self->blockedVolume = std::min(self->blockedVolume + dt * kFadeRate, kFull);
            }
            else
            {
                if (self->wasBlocked)
                {
                    Block_StopSound(own, self, self->offSoundHandle);
                    Block_StopSound(own, self, self->blockedSoundHandle);
                    self->blockedVolume = kFull;
                }
                fading = self->blockedVolume > 0.0f;
                if (fading)
                    self->blockedVolume = std::max(self->blockedVolume - dt * kFadeRate, 0.0f);
            }
            if (fading)
            {
                Block_SetSlider(vehicle, self, self->onSoundHandle, kSlider, self->blockedVolume);
                Block_SetSlider(vehicle, self, self->secondOnSoundHandle, kSlider, self->blockedVolume);
            }
        }
        self->wasBlocked = self->isBlocked;
        for (VacomaticEffects& effects : self->blowOutEffects)
        {
            if (!effects.isRunning)
                continue;
            if (CalloutEffects_HasRunning(vehicle, &effects.effects))
            {
                CalloutEffects_MoveTo(vehicle, &effects.effects, &self->blowPosition);
            }
            else
            {
                effects.effects.attachedFxCount = 0;
                effects.effects.effectCount = 0;
                effects.isRunning = 0;
            }
        }
    }
    vehicleBlock_Update(self, vehicle, dt);
}

// 0x82623D78. Pulls and takes in what's in front of it, and blows out what it held long enough.
void vehicleBlockVacomatic_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Vacomatic(block);
    if (g_isOnline)
        return;
    vehicleBlock_GetPointWorldPlacement(vehicle, self, static_cast<uint16_t>(self->suckPointKind), &self->suckPosition, nullptr, &self->suckDirection,
                         nullptr);
    vehicleBlock_GetPointWorldPlacement(vehicle, self, static_cast<uint16_t>(self->blowPointKind), &self->blowPosition, nullptr, &self->blowDirection,
                         nullptr);

    // What it blows out leaves at its speed from the vehicle's at the point.
    void* const body = vehicle->rigidBody;
    const Vec4 arm = Sub(self->blowPosition, HavokEntity_CenterOfMass(body));
    const Vec4 turn = HavokRigidBody_AngularVelocity(body);
    const Vec4 around{turn.y * arm.z - turn.z * arm.y, turn.z * arm.x - turn.x * arm.z, turn.x * arm.y - turn.y * arm.x,
                      0.0f};
    const Vec4 velocity =
        MulAdd(self->blowDirection, self->blowOutSpeed, Add(around, HavokRigidBody_LinearVelocity(body)));

    bool blocked = false;
    if (self->pullPhantom && self->takeInPhantom && self->freePhantom && self->onRequests)
    {
        const Vec4 rotation = Quat_FromMatrix(self->transform);
        MovePhantom(self->freePhantom, rotation, self->freeOffset, self->blowPosition);
        Overlaps behind;
        HavokPhantom_GetPenetrations(self->freePhantom, &behind);
        blocked = behind.solid;
        self->isBlocked = blocked;
        if (!blocked)
        {
            MovePhantom(self->pullPhantom, rotation, self->pullOffset, self->suckPosition);
            MovePhantom(self->takeInPhantom, rotation, self->takeInOffset, self->suckPosition);
            Overlaps pulled;
            HavokPhantom_GetPenetrations(self->pullPhantom, &pulled);
            for (Entity* const entity : pulled.entities)
            {
                if (!entity || entity == vehicle)
                    continue;
                WorldMessageSuckUpQuery message;
                AskToSuckUp(self, entity, 0, &message);
            }
            Overlaps taken;
            HavokPhantom_GetPenetrations(self->takeInPhantom, &taken);
            for (Entity* const entity : taken.entities)
            {
                if (entity && entity != vehicle && !IsHeld(self, entity) && entity->ropeCount <= 0)
                    TakeIn(self, vehicle, entity);
            }
        }
    }
    if (!blocked)
        BlowOut(self, vehicle, velocity, dt);
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x82624820
void vehicleBlockVacomatic_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Vacomatic(block);
    if (self->pullPhantom && self->takeInPhantom)
    {
        const Vec4 rotation = Quat_FromMatrix(self->transform);
        MovePhantom(self->pullPhantom, rotation, self->pullOffset, self->suckPosition);
        MovePhantom(self->takeInPhantom, rotation, self->takeInOffset, self->suckPosition);
        MovePhantom(self->freePhantom, rotation, self->freeOffset, self->blowPosition);
        if (void* const physics = world->physics.havokWorld)
        {
            hkpWorld_AddPhantom(physics, self->pullPhantom);
            hkpWorld_AddPhantom(physics, self->takeInPhantom);
            hkpWorld_AddPhantom(physics, self->freePhantom);
        }
    }
    vehicleBlock_EnterWorld(self, vehicle, world);
}

// 0x82624D28
void vehicleBlockVacomatic_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Vacomatic(block);
    void* const physics = world->physics.havokWorld;
    if (self->pullPhantom && self->takeInPhantom && physics)
    {
        hkpWorld_RemovePhantom(physics, self->pullPhantom);
        hkpWorld_RemovePhantom(physics, self->takeInPhantom);
        hkpWorld_RemovePhantom(physics, self->freePhantom);
    }
    vehicleBlock_LeaveWorld(self, vehicle, world);
}

// 0x82624DA8
void vehicleBlockVacomatic_OnDriverEntered(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Vacomatic(block);
    Block_StopSound(vehicle, self, self->offSoundHandle);
    Block_StopSound(vehicle, self, self->blockedSoundHandle);
    Block_PlayAtVehicle(vehicle, self, self->onSoundHandle);
    Block_PlayAtVehicle(vehicle, self, self->secondOnSoundHandle);
    vehicleBlock_OnDriverEntered(self, vehicle);
    ++self->onRequests;
}

// 0x82624E60
void vehicleBlockVacomatic_OnDriverLeft(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Vacomatic(block);
    Block_StopSound(vehicle, self, self->onSoundHandle);
    Block_StopSound(vehicle, self, self->secondOnSoundHandle);
    Block_StopSound(vehicle, self, self->blockedSoundHandle);
    Block_PlayAtVehicle(vehicle, self, self->offSoundHandle);
    vehicleBlock_OnDriverLeft(self, vehicle);
    --self->onRequests;
}

// 0x82624F48
void vehicleBlockVacomatic_StopSounds(VehicleBlockVacomatic* vacomatic)
{
    Entity* const vehicle = vacomatic->vehicle;
    Block_StopSound(vehicle, vacomatic, vacomatic->onSoundHandle);
    Block_StopSound(vehicle, vacomatic, vacomatic->secondOnSoundHandle);
    Block_StopSound(vehicle, vacomatic, vacomatic->blockedSoundHandle);
    Block_StopSound(vehicle, vacomatic, vacomatic->offSoundHandle);
}
