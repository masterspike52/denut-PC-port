#include <algorithm>
#include <iterator>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/actor_drone.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/avatar_buggy.h"
#include "game/avatar_projectile.h"
#include "game/avatars_showdown_town.h"
#include "game/avatars_showdown_town_util.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/random_points.h"
#include "game/script_conditions.h"
#include "game/vehicle_block_math.h"
#include "game/world_effects.h"

using namespace showdown_town;

namespace
{
constexpr int32_t kMsgRegisterPoliceSpawnPoint = 291; // objMsgId_Banjo_ShowdownTown_RegisterPoliceSpawnPoint

struct MessageRegisterSpawnPoint : WorldMessage // 12 bytes on the Xbox
{
    Entity* spawner;    // 0x04, the police spawner
    int32_t isAnswered; // 0x08, set once answered
};

constexpr uint16_t kElementCheckpoint = 22;
constexpr int32_t kActionNone = 14; // the drone action whose later points aren't sent
constexpr float kRoom = 1.1f;       // how much bigger than an actor the sphere is made
constexpr float kTwoPi = 6.2831855f;

EntityAvatarActorGeneratorState& Generator(Entity* entity)
{
    return entity->actorGenerator;
}

// Every one but a phantom counts.
class SolidOverlap final : public HavokCdBodyPairCollector
{
public:
    void AddCdBodyPair(const HavokCdBody*, const HavokCdBody* other) override
    {
        while (const HavokCdBody* const parent = HavokCdBody_Parent(other))
            other = parent;
        if (!HavokCollidable_Phantom(other))
            found = true;
    }

    bool found = false;
};

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

// Widens the sphere to hold the entity.
void MakeRoom(EntityAvatarActorGeneratorState& own, const Entity* entity)
{
    const float radius = entity->modelScale * entity->capsuleRadius * entity->scaleZ;
    if (radius > own.blockerRadius)
        own.blockerRadius = radius * kRoom;
}

// The sphere goes in the world as full; the steps after the physics look at it from then on.
void InsertSphere(Entity* entity, void* world)
{
    constexpr int32_t kSphereSize = 0x20;
    constexpr int32_t kPhantomSize = 0x160;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kPhantomMemoryClass = 49;
    constexpr uint32_t kPhantomFilter = 10;
    EntityAvatarActorGeneratorState& own = Generator(entity);
    const Vec4& position = entity->position;
    const Matrix44 transform{{{1.0f, 0.0f, 0.0f, 0.0f},
                              {0.0f, 1.0f, 0.0f, 0.0f},
                              {0.0f, 0.0f, 1.0f, 0.0f},
                              {position.x, position.y + own.blockerHeight, position.z, 0.0f}}};
    HavokReferencedObject* const shape = AllocHavokObject(kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor(reinterpret_cast<HavokSphereShape*>(shape), own.blockerRadius);
    own.blockerPhantom = hkpSimpleShapePhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), shape, &transform,
                                            kPhantomFilter);
    hkpWorld_AddPhantom(world, own.blockerPhantom);
    HavokReferencedObject_RemoveReference(shape);
    own.isBlocked = 1;
}

// The path of the element's group that one of its bits is in, or null.
WorldPath* FindPath(const GameWorld* world, uint32_t mask, int32_t group)
{
    for (WorldPath* path = world->paths; path; path = path->next)
    {
        if (((!mask && !path->groupMask) || (path->groupMask & mask)) && path->group == group)
            return path;
    }
    return nullptr;
}

// The officer drives in, on its path, out of a grid of squares.
void OfficerInserted(Entity* entity, Entity* officer, GameWorld* world)
{
    constexpr uint8_t kBodyIsPolice = 0x8;
    constexpr uint8_t kBodyIsPoliceSergeant = 0x10;
    EntityAvatarPoliceSpawnerState& own = entity->policeSpawner;
    if (own.officerPath)
        actorMind_SetPath(officer->mind, own.officerPath);
    uint8_t& flags = officer->body->flags->flags64;
    flags |= kBodyIsPolice;
    flags = static_cast<uint8_t>(own.isOfficerSergeant ? flags | kBodyIsPoliceSergeant : flags & ~kBodyIsPoliceSergeant);
    Entity_RemoveFromPhysicalList(officer, true);
    Entity* const buggy = officer->buggy;
    MakeRoom(own, buggy);
    new EntityGenerateEffect(world, buggy, nullptr, 0.5f, 1.0f, 0.0f, 128, 2.1f, 0);
    Vec4 seat;
    entityAvatarBuggy_GetDriverSeat(buggy, &seat, nullptr);
    projectile::SetPosition(officer, Vec4_Add(seat, buggy->position));
    officer->bodyFlags |= 4;
}
} // namespace

// 0x82226478
const ObjectClass* EntityAvatarShowDownTownPoliceSpawner_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarShowDownTownPoliceSpawner_GetSize;
        table.init = EntityAvatarShowDownTownPoliceSpawner_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarShowDownTownPoliceSpawner_HandleMessage;
        table.step = EntityAvatarShowDownTownPoliceSpawner_Step;
        table.stepAfterPhysics = EntityAvatarShowDownTownPoliceSpawner_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82424488
void EntityAvatarShowDownTownPoliceSpawner_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarShowDownTownPoliceSpawnerParams);
}

// 0x824244A0
int32_t EntityAvatarShowDownTownPoliceSpawner_Init(Object* object, const ObjCreateParams* createParams)
{
    const auto* const params = static_cast<const EntityAvatarShowDownTownPoliceSpawnerParams*>(createParams);
    EntityAvatarPoliceSpawnerState& own = AsEntity(object)->policeSpawner;
    own.isOfficerSergeant = params->spawnsSergeant;
    own.timesOfDay = params->timesOfDay;
    own.officerPath = nullptr;
    own.isWorking = 1;
    return 1;
}

// 0x824244D0
void EntityAvatarShowDownTownPoliceSpawner_Step(Entity* entity, GameWorld* world)
{
    if (entity->policeSpawner.isWorking)
        EntityAvatarActorGenerator_Step(entity, world);
}

// 0x824244E8
void EntityAvatarShowDownTownPoliceSpawner_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarActorGenerator_StepAfterPhysics(entity, world);
}

// 0x824244F0
void EntityAvatarShowDownTownPoliceSpawner_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarPoliceSpawnerState& own = entity->policeSpawner;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        if (!entity->elementId)
            break;
        const GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        const LevelElement* const element = LevelElements_FindById(world->elementLists, entity->linkedElementId);
        if (!element || element->type != kElementCheckpoint)
            break;
        if (const int32_t group = static_cast<const LevelElementCheckpoint*>(element)->group)
            own.officerPath = FindPath(world, element->gameRef, group);
        break;
    }
    case kObjMsgSceneAvatarInserted:
    {
        const auto* const inserted = static_cast<const WorldMessageAvatarInserted*>(message);
        Entity* const officer = own.actorsOut.end == own.actorsOut.data ? nullptr : *InlineArray_Begin<Entity*>(own.actorsOut);
        if (officer && officer == inserted->object)
            OfficerInserted(entity, officer, inserted->world);
        break;
    }
    case kObjMsgSceneBegin:
    {
        constexpr int32_t kTimesOfDay = 4;
        MessageRegisterSpawnPoint registered{};
        WorldMessage_Init(&registered, kMsgRegisterPoliceSpawnPoint);
        registered.spawner = entity;
        registered.isAnswered = 0;
        WorldMessages_Post(entity->world, &registered);
        const int32_t time = entity->world->level->timeOfDayIndex;
        if (time >= 0 && time < kTimesOfDay)
            own.isWorking = own.timesOfDay & (1 << time);
        break;
    }
    default:
        break;
    }
    EntityAvatarActorGenerator_HandleMessage(object, message);
}

// 0x82204548
void EntityAvatarActorGenerator_HandleMessage(Object* object, void* message)
{
    constexpr uint32_t kShapeFlag = 32;
    Entity* const entity = AsEntity(object);
    EntityAvatarActorGeneratorState& own = Generator(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        avatar_HandleMessage(object, message);
        const GameWorld* const world = entity->world;
        if (own.droneAction && entity->elementId)
            EntityAvatarActorGenerator_CollectPoints(entity, world->elementLists,
                                                                                    entity->linkedElementId);
        if (own.blockerRadius > 0.0f && world->physics.havokWorld)
            InsertSphere(entity, world->physics.havokWorld);
        return;
    }
    case kObjMsgSceneAvatarInserted:
    {
        const void* const inserted = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        Entity** const end = InlineArray_End<Entity*>(own.actorsOut);
        Entity** const actor = std::find(InlineArray_Begin<Entity*>(own.actorsOut), end, inserted);
        if (actor < end)
            EntityAvatarActorGenerator_PushActor(entity, *actor);
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == entity)
        {
            if (own.blockerPhantom)
            {
                hkpWorld_RemovePhantom(entity->world->physics.havokWorld, own.blockerPhantom);
                hkReferencedObject_removeReference(own.blockerPhantom);
                own.blockerPhantom = nullptr;
            }
            break;
        }
        Entity** const end = InlineArray_End<Entity*>(own.actorsOut);
        Entity** const actor = std::find(InlineArray_Begin<Entity*>(own.actorsOut), end, removed);
        if (actor < end)
        {
            InlineArray_RemoveUnordered(&own.actorsOut, actor);
            if (own.replacesGone)
                --own.madeCount;
        }
        break;
    }
    case kObjMsgSceneBegin:
    {
        const LevelShapes& shapes = entity->world->levelShapes;
        if (entity->linkedElementId)
        {
            const LevelShape* const found = std::find_if(
                shapes.begin, shapes.end, [entity](const LevelShape& shape) { return shape.elementId == entity->linkedElementId; });
            own.awaitedShape = found == shapes.end ? nullptr : found;
        }
        if (!own.awaitedShape)
        {
            const LevelShape* const found = LevelShapes_FindContainingOrNearest(&shapes, &entity->position, kShapeFlag);
            if (found && LevelShape_ContainsPoint(&entity->position, found))
                own.awaitedShape = found;
        }
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8223B590. Once all are made and one isn't replaced, the generator goes.
void EntityAvatarActorGenerator_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarActorGeneratorState& own = Generator(entity);
    avatar_Step(entity, world);
    const auto most = static_cast<int32_t>(own.maxActors);
    if (most)
    {
        if (own.madeCount == most && !own.replacesGone)
        {
            Entity_RemoveWithChildren(entity, 0);
            return;
        }
        if (most - own.madeCount <= 0)
            return;
    }
    if (world->holds.holdCounts[0] || world->holds.releaseTimers[0] > 0.0f)
        return;
    if (own.timeToNext != 0.0f)
        own.timeToNext = std::max(own.timeToNext - entity->frameTime, 0.0f);
    if (own.isBlocked || own.timeToNext != 0.0f)
        return;
    if (own.waitsForCounter &&
        static_cast<float>(static_cast<uint32_t>(g_session.players[0]->counters[own.counter])) < own.counterTarget)
        return;
    Entity* awaited = nullptr;
    if (own.waitsForObject && !EntityAvatarActorGenerator_IsAwaitedNear(entity, &awaited))
        return;
    EntityAvatarActorGenerator_SpawnActor(entity, awaited);
}

// 0x821B8390
void EntityAvatarActorGenerator_StepAfterPhysics(Entity* entity, GameWorld*)
{
    EntityAvatarActorGeneratorState& own = Generator(entity);
    own.blockerCheckDelay -= entity->frameTime;
    if (own.blockerCheckDelay >= 0.0f)
        return;
    own.isBlocked = 0;
    own.blockerCheckDelay = BlockMath::RandomRange(own.minBlockerInterval, own.maxBlockerInterval);
    if (!own.blockerPhantom)
        return;
    SolidOverlap overlap;
    HavokPhantom_GetPenetrationsWithInput(own.blockerPhantom, &overlap, nullptr);
    if (overlap.found)
        own.isBlocked = 1;
}

// 0x822EE3A8. The Xbox doesn't stop at the eight there's room for.
void EntityAvatarActorGenerator_CollectPoints(Entity* entity,
                                                                             const LevelElementLists* lists,
                                                                             uint16_t id)
{
    EntityAvatarActorGeneratorState& own = Generator(entity);
    while (id && own.pointCount < static_cast<int32_t>(std::size(own.points)))
    {
        const LevelElement* const element = LevelElements_FindById(lists, id);
        if (!element)
            return;
        const LevelElement* const next = LevelElements_FindById(lists, element->linkedElementId);
        if (next && next->type == kElementCheckpoint)
            return;
        auto& point = own.points[own.pointCount];
        point.position = Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
        point.angles[0] = element->anglesAndScale[0];
        point.angles[1] = element->anglesAndScale[1];
        point.angles[2] = element->anglesAndScale[2];
        ++own.pointCount;
        id = element->linkedElementId;
    }
}

// 0x822EE488
void EntityAvatarActorGenerator_SpawnActor(Entity* entity, const Entity* facing)
{
    EntityAvatarActorGeneratorState& own = Generator(entity);
    const Vec4 position = entity->position;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    if (facing)
        Vector3_ToYaw(&angles[1], Vec4_Sub(facing->position, position));
    AssetId asset = 0;
    AssetId extraAsset = 0;
    EntityAvatarActorGenerator_PickActorAssets(entity, &asset, &extraAsset);
    const uint32_t staysAfterGame = !entity->leavingGameRef && entity->gameRef ? 1 : 0;
    Entity* const actor = AsEntity(World_SpawnActorWithDroneAction(
        entity->world, &position, angles, 0.0f, &asset, extraAsset ? &extraAsset : nullptr, 0, own.droneAction, 0, &position, angles,
        reinterpret_cast<const uint8_t*>(&own.appearance), own.pointCount > 0, 0, entity->gameRef, staysAfterGame, own.actorTypeBits));
    if (!actor)
        return;
    actor->onlineOwner = entity->onlineOwner;
    if (own.blockerPhantom)
        MakeRoom(own, actor->buggy ? actor->buggy : actor);

    const Vec4 offset = Vec4_Scaled(actor->capsuleBase, actor->modelScale * actor->scaleZ);
    if (offset.x != 0.0f || offset.y != 0.0f || offset.z != 0.0f)
        projectile::SetPosition(actor, Vec4_Sub(position, offset));

    if (own.pointCount > 0)
    {
        WorldMessageDroneAction message{};
        WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
        for (int32_t i = 0; i < own.pointCount; ++i)
        {
            if (own.droneAction == kActionNone)
                continue;
            message.action = own.droneAction;
            message.position = own.points[i].position;
            std::copy(std::begin(own.points[i].angles), std::end(own.points[i].angles), message.angles);
            message.hasMorePoints = i < own.pointCount - 1;
            actor->objectClass->handleMessage(reinterpret_cast<Object*>(actor), &message);
        }
    }

    *static_cast<Entity**>(InlineArray_Push(&own.actorsOut)) = actor;
    own.timeToNext = own.spawnInterval;
    ++own.madeCount;
    if (own.spawnIntervalVariation != 0.0f)
        own.timeToNext += BlockMath::RandomUnit() * own.spawnIntervalVariation;
    own.hasMadeActor = 1;
}

// 0x822EE810
int32_t EntityAvatarActorGenerator_IsAwaitedNear(Entity* entity, Entity** out)
{
    constexpr int32_t kStepsBetween = 20;
    EntityAvatarActorGeneratorState& own = Generator(entity);
    if (own.hasMadeActor && own.awaitsOnlyFirst)
        return 1;
    if (own.stepsSinceLook++ <= kStepsBetween)
        return 0;
    own.stepsSinceLook = 0;
    Entity* const found =
        World_FindNearestInGrid(entity->world, entity, nullptr, own.awaitedType, own.awaitedDistance);
    if (!found || (own.awaitedShape && !LevelShape_ContainsPoint(&found->position, own.awaitedShape)))
        return 0;
    *out = found;
    return 1;
}

// 0x822EE8D0
void EntityAvatarActorGenerator_PickActorAssets(Entity* entity, AssetId* asset,
                                                                             AssetId* extraAsset)
{
    const EntityAvatarActorGeneratorState& own = Generator(entity);
    if (!own.picksFromList)
    {
        *asset = own.actorAsset;
        if (own.actorExtraAsset)
            *extraAsset = own.actorExtraAsset;
        return;
    }
    auto* const list = static_cast<AssetId*>(Asset_Get(&own.actorListAsset, 0));
    if (!list)
        return;
    int32_t count = 0;
    while (list[count])
        ++count;
    if (count)
    {
        *asset = list[static_cast<int32_t>(BlockMath::RandomUnit() * static_cast<float>(count))];
        if (own.actorExtraAsset)
            *extraAsset = own.actorExtraAsset;
    }
    Asset_Release(list);
}

// 0x822EEA08
void EntityAvatarActorGenerator_PushActor(Entity* entity, Entity* actor)
{
    const EntityAvatarActorGeneratorState& own = Generator(entity);
    if (own.push.x == 0.0f && own.push.y == 0.0f && own.push.z == 0.0f)
        return;
    void* const body = actor->rigidBody;
    if (!body)
        return;
    const float time = entity->frameTime;
    const float share = BlockMath::RandomRange(1.0f - own.pushVariation, 1.0f + own.pushVariation);
    const float strength = share * hkpRigidBody_getMass(HavokEntity_Motion(body)) / time;
    const float yaw = Random_AngleInRange(0.0f, kTwoPi);
    const float angles[3] = {Random_AngleInRange(0.0f, own.maxPushTurn), yaw, 0.0f};
    const Vec4 force = Vector3_RotateByEuler(angles, Vec4_Scaled(own.push, strength));
    HavokRigidBody_ApplyForce(body, time, &force);
}
