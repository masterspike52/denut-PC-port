#include "game/vehicle_block_container.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/effect_manager.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"

using namespace BlockMath;

namespace
{
constexpr float kBoxTolerance = 0.001f; // flt_820FEFEC
constexpr uint16_t kFloorPoint = 19;
constexpr uint32_t kPropertyInContainer = 8228;
constexpr uint32_t kPropertyCounted = 8227;
constexpr uint32_t kPropertyNotTaken = 8203;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr uint32_t kVehicleFlag10 = 0x10; // of a vehicle's bodyFlags

VehicleBlockContainer* Container(VehicleBlock* block)
{
    return static_cast<VehicleBlockContainer*>(block);
}

VehicleBlockContainerEntry* Begin(const VehicleBlockContainer* self)
{
    return InlineArray_Begin<VehicleBlockContainerEntry>(self->entries);
}

VehicleBlockContainerEntry* End(const VehicleBlockContainer* self)
{
    return InlineArray_End<VehicleBlockContainerEntry>(self->entries);
}

void Clear(VehicleBlockContainer* self)
{
    self->entries.end = self->entries.data;
    self->entries.count = 0;
}

template <typename Test>
void RemoveIf(VehicleBlockContainer* self, Test test)
{
    for (auto* it = Begin(self); it < End(self);)
    {
        if (test(*it))
            InlineArray_Remove_822ED9F0(&self->entries, it);
        else
            ++it;
    }
}

Vec4 WorldRotation(const VehicleBlock* block)
{
    return Quat_Normalize(Quat_FromMatrix(block->transform));
}

bool Moves(const void* body)
{
    const uint8_t type = HavokEntity_MotionType(body);
    return type != kMotionFixed && type != kMotionKeyframed;
}

const HavokCdBody* Root(const HavokCdBody* body)
{
    while (const HavokCdBody* const parent = HavokCdBody_Parent(body))
        body = parent;
    return body;
}

void TellInContainer(VehicleBlockContainer* self, void* body, Entity* entity, bool inside)
{
    BlockMessageInContainer message{};
    message.type = kBlockMsgInContainer;
    message.isInside = inside;
    message.body = body;
    message.container = self;
    vehicle_core::Send(entity, &message);
}

void LetGo(VehicleBlockContainer* self, const VehicleBlockContainerEntry& entry)
{
    uint64_t value;
    hkpWorldObject_RemoveProperty(&value, entry.body, kPropertyInContainer);
    TellInContainer(self, entry.body, entry.entity, false);
}

// Moves the phantom's box to the container's inside.
void MoveBox(VehicleBlockContainer* self, const Vec4& position, const Vec4& rotation)
{
    Matrix44 transform;
    hkRotation_setFromQuaternion(&transform, &rotation);
    transform.r[3] = position;
    Vec4 aabb[2];
    VehicleBlockContainer_util(&transform, &self->innerHalfSize, kBoxTolerance, aabb);
    hkpAabbPhantom_SetAabb(self->phantom, aabb);
}

void SpawnEffect(VehicleBlockContainer* self, Entity* vehicle, GameWorld* world)
{
    const Vec4 down = Quat_Rotate(WorldRotation(self), Vec4{0.0f, -1.0f, 0.0f, 0.0f});
    EffectSpawnBlock params{};
    params.position = self->floorCentre;
    params.axis = Vec4{0.0f, -1.0f, 0.0f, 0.0f};
    params.placedPosition = self->floorCentre;
    params.placedAxis = down;
    params.placementFlags[0] = 1;
    params.boneIndex = 0xFFFFFFFFu;
    params.marker = kEffectSpawnMarker;
    const LevelScript* const script = world->level ? &world->level->script : Level_CurrentScript();
    self->emptyEffect = script && script->isReplay
                       ? nullptr
                       : Effect_Spawn(world->effectManager, &self->emptyEffectAsset, &params, false, 0, nullptr, world->clock.time,
                                      -1.0f, nullptr, nullptr);
    if ((world->level->gameRef & vehicle->gameRef) && self->emptyEffect)
        Common_util_821DDB40(self->emptyEffect);
}

// Awards achievement 29 once three things of tag 382 with different assets are inside.
void AwardForThree(const VehicleBlockContainer* self, const GameWorld* world)
{
    constexpr uint32_t kAchievement29 = 29;
    constexpr int32_t kCountedTag = 382;
    constexpr uint32_t kWanted = 3;
    constexpr int32_t kLevel6 = 6;
    if (g_isOnline || !g_session.hasFirstPlayer)
        return;
    Profile* const player = g_session.players[0];
    if ((player->globalFlags->data[kAchievement29 >> 3] & (1u << (kAchievement29 & 7))) || world->levelNumber != kLevel6)
        return;
    uint32_t assets[kWanted];
    uint32_t count = 0;
    for (const auto* it = Begin(self); it < End(self) && count < kWanted; ++it)
    {
        if (it->entity->tag != kCountedTag)
            continue;
        const uint32_t asset = reinterpret_cast<const Object*>(it->entity)->assetId;
        uint32_t i = 0;
        while (i < count && assets[i] != asset)
            ++i;
        if (i == count)
            assets[count++] = asset;
    }
    if (count == kWanted)
        Player_AwardAchievement(player, kAchievement29);
}
} // namespace

// The deleting destructor 0x8234AA60 frees the chunk by its memSizeAndFlags.
void VehicleContainerPhantom::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kPhantomMemoryClass);
}

// 0x8234AAD0
void VehicleContainerPhantom::vf7(const HavokCdBody* collidable)
{
    const auto skips = [this](void* object) {
        if (!object)
            return false;
        const void* const owner = HavokEntity_UserData(object);
        return owner == vehicle || owner == driver;
    };
    if (!skips(HavokCollidable_Entity(collidable)) && !skips(HavokCollidable_Phantom(collidable)))
        HavokAabbPhantom::vf7(collidable);
}

// 0x82607DD0. The Xbox gives its own 1296 bytes.
void VehicleBlockContainer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockContainer);
    sizes->paramsSize = sizeof(VehicleBlockContainerParams);
}

// 0x82607DE8
const ObjectClass* VehicleBlockContainer_GetClass()
{
    return VehicleBlockTable_Get<[](VehicleBlockTable* table) {
        vehicleBlock_InitClass(table);
        table->getSize = VehicleBlockContainer_GetSize;
        table->init = VehicleBlockContainer_Init;
        table->destroy = VehicleBlockContainer_Destroy;
        table->handleMessage = VehicleBlockContainer_HandleMessage;
        table->attachToVehicle = VehicleBlockContainer_AttachToVehicle;
        table->detachFromVehicle = vehicleBlock_Slot6_wrapper;
        table->update = VehicleBlockContainer_Update;
        table->secondUpdate = VehicleBlockContainer_GetClass_callback;
        table->enterWorld = VehicleBlockContainer_GetClass_callback_82608148;
        table->leaveWorld = VehicleBlockContainer_GetClass_callback_82259C48;
    }>();
}

// 0x82607E98
int32_t VehicleBlockContainer_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const self = static_cast<VehicleBlockContainer*>(object);
    const auto* const params = static_cast<const VehicleBlockContainerParams*>(createParams);
    self->innerHalfSize = Vec4{params->innerWidth * 0.5f, params->innerHeight * 0.5f, params->innerDepth * 0.5f, 0.0f};
    self->keepsOneObject = params->keepsOneObject;
    self->keptObject = nullptr;
    self->leastKeptMass = params->leastKeptMass;
    self->emptyEffectAsset = params->emptyEffectAsset;
    Vec4 aabb[2];
    VehicleBlockContainer_util(Matrix4_GetIdentity(), &self->innerHalfSize, kBoxTolerance, aabb);
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(VehicleContainerPhantom), kPhantomMemoryClass);
    self->phantom = new (memory) VehicleContainerPhantom(aabb);
    self->phantom->memSizeAndFlags = sizeof(VehicleContainerPhantom);
    InlineArray_Init(&self->entries, sizeof(VehicleBlockContainerEntry), 0, 0);
    const Vec4 size = Scale(self->innerHalfSize, 2.0f);
    self->sizeSquared = Dot3(size, size) * 1.5f;
    self->centrePush = params->centrePush;
    self->floorPush = params->floorPush;
    self->unk4FC = params->unk3EC;
    self->unk500 = params->unk3F0;
    self->unk504 = params->unk3F4;
    return 1;
}

// 0x82608018
void VehicleBlockContainer_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockContainer*>(object);
    if (self->phantom)
        hkReferencedObject_removeReference(self->phantom);
    InlineArray_Free(&self->entries);
}

// 0x82265E38
void VehicleBlockContainer_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockContainer*>(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kVehicleMsgInteractiveObjectQuery:
        if (VehicleBlockContainer_GetClass_callback_helper(self) && !self->keptObject)
            ++static_cast<VehicleMessageInteractive*>(message)->freeContainerCount;
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        RemoveIf(self, [removed](const VehicleBlockContainerEntry& entry) { return entry.entity == removed; });
        if (removed == self->keptObject)
        {
            self->keptObject = nullptr;
            if (self->emptyEffect)
                Common_util_821DDB40(self->emptyEffect);
        }
        break;
    }
    case kObjMsgSceneRigidBodyRemoved:
        if (const void* const body = static_cast<const WorldMessageRigidBody*>(message)->body)
            RemoveIf(self, [body](const VehicleBlockContainerEntry& entry) { return entry.body == body; });
        else
            Clear(self);
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = !self->keptObject;
        return;
    case kVehicleMsgActivateContainerContents:
        for (const auto* it = Begin(self); it < End(self); ++it)
            hkpEntity_Activate(it->body);
        break;
    case kBlockMsgCheckForContainers:
    {
        if (!VehicleBlockContainer_GetClass_callback_helper(self))
            break;
        auto* const check = static_cast<BlockMessageCheckForContainers*>(message);
        const auto distance = [check](const VehicleBlock* block) {
            const Vec4 off = Sub(block->transform.r[3], check->point);
            return Dot3(off, off);
        };
        if (!check->container || distance(self) < distance(check->container))
            check->container = self;
        break;
    }
    case kObjMsgBanjoVehicleCheckInContainer:
    {
        auto* const check = static_cast<BlockMessageCheckInContainer*>(message);
        for (const auto* it = Begin(self); it < End(self); ++it)
        {
            if (it->entity == check->object || it->body == check->body || it->entity->tag == check->objectTag)
            {
                check->isInside = 1;
                break;
            }
        }
        break;
    }
    case kVehicleMsgGetNumberOfContainerObjects:
    {
        auto* const count = static_cast<BlockMessageContainerCount*>(message);
        count->entryCount += self->entries.count;
        count->countedCount += self->countedCount;
        break;
    }
    case kObjMsgBanjoVehicleBlockBeingEditedChange:
    {
        const int32_t edited = static_cast<const VehicleMessageInt*>(message)->unk04;
        if (!edited || !self->entries.count)
            Common_util_8260FDC8(self, 1, edited != 0);
        break;
    }
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82608058
int32_t VehicleBlockContainer_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                              int32_t rotation, uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x1220283;
    auto* const self = Container(block);
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->containerCount;
    self->phantom->vehicle = vehicle;
    self->phantom->driver = Common_util_82200AA0(vehicle);
    return 1;
}

// 0x826080C8
void vehicleBlock_Slot6_wrapper(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    --vehicle->containerCount;
    vehicleBlock_Slot6(block, vehicle, world);
}

// 0x826080D8
void VehicleBlockContainer_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    Common_util_8225BCE8(vehicle, block, kFloorPoint, &Container(block)->floorCentre, nullptr, nullptr, nullptr);
    vehicleBlock_Slot7(block, vehicle, dt);
}

// 0x82243B78
void VehicleBlockContainer_GetClass_callback(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Container(block);
    if (self->phantom && HavokPhantom_World(self->phantom))
    {
        self->phantom->vehicle = vehicle;
        self->phantom->driver = Common_util_82200AA0(vehicle);
        if (self->keepsOneObject)
            VehicleBlockContainer_GetClass_callback_helper_82608DC0(vehicle, self, dt);
        else
            VehicleBlockContainer_GetClass_callback_helper_826091E8(vehicle, self);
    }
    Common_util_8260F5C8(self, vehicle, dt);
}

// 0x82608148
void VehicleBlockContainer_GetClass_callback_82608148(VehicleBlock* block, Entity* vehicle,
                                                      GameWorld* world)
{
    auto* const self = Container(block);
    Vehicle_util_8260E3C0(vehicle, self);
    Common_util_8225BCE8(vehicle, self, kFloorPoint, &self->floorCentre, nullptr, nullptr, nullptr);
    if (self->phantom)
    {
        const Vec4 middle = Quat_Rotate(WorldRotation(self), Vec4{0.0f, self->innerHalfSize.y, 0.0f, 0.0f});
        Matrix44 transform;
        Transform_CopyInSetHomogeneousW(&transform, &self->transform);
        Vec4 aabb[2];
        VehicleBlockContainer_util(&transform, &self->innerHalfSize, kBoxTolerance, aabb);
        aabb[0] = Add(aabb[0], middle);
        aabb[1] = Add(aabb[1], middle);
        hkpAabbPhantom_SetAabb(self->phantom, aabb);
        if (world->physics.havokWorld)
            hkpWorld_AddPhantom(world->physics.havokWorld, self->phantom);
        vehicle->bodyFlags |= kVehicleFlag10;
    }
    if (self->emptyEffectAsset)
        SpawnEffect(self, vehicle, world);
    vehicleBlock_Slot9(self, vehicle, world);
}

// 0x82259C48. It doesn't call the base's.
void VehicleBlockContainer_GetClass_callback_82259C48(VehicleBlock* block, Entity* vehicle,
                                                      GameWorld* world)
{
    auto* const self = Container(block);
    if (self->phantom && HavokPhantom_World(self->phantom) && world->physics.havokWorld)
        hkpWorld_RemovePhantom(world->physics.havokWorld, self->phantom);
    if (self->emptyEffect)
    {
        Common_util_821ED860(world->effectManager, self->emptyEffect);
        self->emptyEffect = nullptr;
    }
    for (const auto* it = Begin(self); it < End(self); ++it)
        LetGo(self, *it);
    Clear(self);
    vehicle->blockWeight = std::fmax(vehicle->blockWeight - self->weight, 0.0f);
}

// 0x82609A90. A quarter of its height above the floor, and one cell high also by a fixed height for its width.
void VehicleBlockContainer_shared(const VehicleBlockContainer* block, Vec4* position, Vec4* rotation)
{
    constexpr float kLowHeight = 0.53f;
    constexpr float kWideLowHeight = 0.69f;
    constexpr int32_t kWide = 4;
    *rotation = WorldRotation(block);
    *position = Add(block->floorCentre, Quat_Rotate(*rotation, Vec4{0.0f, block->innerHalfSize.y * 0.5f, 0.0f, 0.0f}));
    if (PackedGridPos_Y(block->boxMax) - PackedGridPos_Y(block->boxMin) != 0)
        return;
    const int32_t width = PackedGridPos_X(block->boxMax) - PackedGridPos_X(block->boxMin) + 1;
    *position = Add(*position, Quat_Rotate(*rotation, Scale(kAxisY, width > kWide ? kWideLowHeight : kLowHeight)));
}

// 0x82608AD0
bool VehicleBlockContainer_GetClass_callback_helper(const VehicleBlockContainer* block)
{
    constexpr float kLeastUp = 0.40000001f;
    return Vec3_Normalize(Quat_Rotate(WorldRotation(block), kAxisY)).y > kLeastUp;
}

// 0x826088B0
void VehicleBlockContainer_GetClass_callback_helper_826088B0(Entity* entity, void* body, const void* vehicleBody,
                                                             const Vec4& position, const Vec4& up, float side,
                                                             float along, float follow, float size)
{
    constexpr uint32_t kNotMoved = 0x40;
    if ((entity->collisionInfo.flags & kNotMoved) || entity->isHeld)
        return;
    VehicleMessageContainerEffect message{};
    message.type = kVehicleMsgShouldApplyContainerEffect;
    message.body = body;
    message.maxSizeSq = size;
    message.shouldApply = 1;
    vehicle_core::Send(entity, &message);
    if (!message.shouldApply)
        return;
    const Vec4 centre = HavokEntity_CenterOfMass(body);
    const Vec4 arm = Sub(centre, HavokEntity_CenterOfMass(vehicleBody));
    const Vec4 turn = HavokRigidBody_AngularVelocity(vehicleBody);
    const Vec4 around{turn.y * arm.z - turn.z * arm.y, turn.z * arm.x - turn.x * arm.z, turn.x * arm.y - turn.y * arm.x,
                      0.0f};
    const Vec4 wanted = Add(around, HavokRigidBody_LinearVelocity(vehicleBody));
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    const float upSquared = Dot3(up, up);
    const Vec4 off = Sub(position, centre);
    const Vec4 push = Scale(Sub(wanted, HavokRigidBody_LinearVelocity(body)), mass * follow);
    const Vec4 sideways = Scale(Sub(off, Scale(up, Dot3(up, off) / upSquared)), mass);
    const Vec4 lift = Scale(up, Dot3(up, push) / upSquared);
    const Vec4 level = Add(Sub(push, lift), Scale(sideways, side));
    hkpRigidBody_applyLinearImpulse(body, &level);
    const Vec4 upward = Scale(lift, along < 1.0f ? Frame_ShareOver(along, entity->frameTime) : along);
    hkpRigidBody_applyLinearImpulse(body, &upward);
}

// 0x82608DC0. The Xbox puts the sphere's shape on the heap. What it can't keep it shakes about.
void VehicleBlockContainer_GetClass_callback_helper_82608DC0(Entity* vehicle, VehicleBlockContainer* block, float dt)
{
    constexpr float kSphereRadius = 0.25f;
    constexpr float kCastFrom = -0.25f;
    constexpr float kCastTolerance = 1.1920929e-7f;
    constexpr float kShake = 75.0f;
    Vec4 position;
    Vec4 rotation;
    VehicleBlockContainer_shared(block, &position, &rotation);
    MoveBox(block, position, rotation);
    if (block->keptObject || !HavokPhantom_OverlapCount(block->phantom))
        return;

    Matrix44 from;
    hkRotation_setFromQuaternion(&from, &rotation);
    from.r[3] = MulAdd(kAxisY, kCastFrom, block->floorCentre);
    HavokSphereShape sphere;
    hkpSphereShape_ctor_8292ACF0(&sphere, kSphereRadius);
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, &sphere, &from, 0);
    HavokLinearCastInput input{};
    input.endPosition = block->floorCentre;
    input.maxExtraPenetration = kCastTolerance;
    input.startTolerance = kCastTolerance;
    HavokClosestCdPointCollector collector;
    hkpAabbPhantom__linearCast(block->phantom, &collidable, &input, &collector, &collector);
    void* const body = collector.castRoot ? HavokCollidable_Entity(collector.hitRoot) : nullptr;
    auto* const entity = body ? static_cast<Entity*>(HavokEntity_UserData(body)) : nullptr;
    if (!entity || HavokEntity_HasProperty(body, kPropertyNotTaken))
        return;

    VehicleMessageBung message{};
    message.type = kVehicleMsgCanBeBung;
    message.massLimit = block->leastKeptMass;
    vehicle_core::Send(entity, &message);
    if (!message.canBeBung)
    {
        if (!Moves(body))
            return;
        const float most = dt * kShake * message.mass * 0.25f;
        const float z = RandomUnit() * most;
        const float x = RandomUnit() * most;
        const Vec4 impulse{x, 0.0f, z, 0.0f};
        hkpRigidBody_applyLinearImpulse(body, &impulse);
        return;
    }
    if (!(entity->world->level->gameRef & vehicle->gameRef))
        return;
    block->keptObject = entity;
    if (++entity->fixedCount == 1)
    {
        entity->laterMotionType = HavokEntity_MotionType(entity->rigidBody);
        entity->newMotionType = kMotionFixed;
        entity->setsMotionType = 1;
    }
    vehicle->bodyFlags &= ~kVehicleFlag10;
    if (block->emptyEffect)
        Common_util_821DA768(block->emptyEffect);
}

// 0x826091E8
void VehicleBlockContainer_GetClass_callback_helper_826091E8(Entity* vehicle, VehicleBlockContainer* block)
{
    constexpr float kLeastSpeed = 0.60000002f;
    constexpr float kLeastUp = 0.1f;
    constexpr float kFramesKept = 10.0f; // the Xbox's
    const float frames = std::max(vehicle->frameTime * kXboxFrameRate, 0.01f);
    const int32_t framesKept = static_cast<int32_t>(std::max(kFramesKept / frames, kFramesKept));
    Vec4 position;
    Vec4 rotation;
    VehicleBlockContainer_shared(block, &position, &rotation);
    MoveBox(block, position, rotation);
    const Vec4 up = Quat_Rotate(rotation, kAxisY);
    const bool carries = vehicle->editorCount <= 0 && !vehicle->isPickedUp &&
                         Length3(HavokRigidBody_LinearVelocity(vehicle->rigidBody)) > kLeastSpeed && up.y > kLeastUp;
    const auto inside = [&](const Vec4& point) {
        const Vec4 local = InverseRotate(rotation, Sub(point, position));
        return std::fabs(local.x) <= block->innerHalfSize.x && std::fabs(local.y) <= block->innerHalfSize.y &&
               std::fabs(local.z) <= block->innerHalfSize.z;
    };
    const GameWorld* const world = vehicle->world;
    const int32_t frame = world->clock.frameCount;
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(block->phantom); ++i)
    {
        void* const body = HavokCollidable_Entity(Root(HavokPhantom_OverlapCollidable(block->phantom, i)));
        if (!body || (!inside(HavokEntity_Position(body)) && !inside(HavokEntity_CenterOfMass(body))))
            continue;
        auto* const entity = static_cast<Entity*>(HavokEntity_UserData(body));
        if (entity && carries)
            VehicleBlockContainer_GetClass_callback_helper_826088B0(entity, body, vehicle->rigidBody, position, up,
                                                                    block->centrePush, block->floorPush, 1.0f, block->sizeSquared);
        if (!Moves(body))
            continue;
        const bool held = HavokEntity_HasProperty(body, kPropertyInContainer);
        if (held && HavokEntity_PropertyPointer(body, kPropertyInContainer) != block)
            break;
        if (!entity || entity == vehicle)
            continue;
        VehicleBlockContainerEntry* entry = Begin(block);
        while (entry < End(block) && entry->body != body)
            ++entry;
        if (entry < End(block))
        {
            entry->lastSeenFrame = frame;
            continue;
        }
        *static_cast<VehicleBlockContainerEntry*>(InlineArray_Push(&block->entries)) = VehicleBlockContainerEntry{
            frame, body, entity, HavokEntity_HasProperty(body, kPropertyCounted)};
        if (!held)
            hkpWorldObject_AddProperty(body, kPropertyInContainer, reinterpret_cast<uintptr_t>(block));
        TellInContainer(block, body, entity, true);
    }

    AwardForThree(block, world);

    int32_t counted = 0;
    for (auto* it = Begin(block); it < End(block);)
    {
        if (it->lastSeenFrame >= frame - framesKept && it->lastSeenFrame <= frame)
        {
            counted += it->isCounted != 0;
            ++it;
            continue;
        }
        const VehicleBlockContainerEntry gone = *it;
        LetGo(block, gone);
        InlineArray_Remove_822ED9F0(&block->entries, it);
    }
    block->countedCount = counted;
}
