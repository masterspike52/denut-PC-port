#include "game/avatar_breakable_monitor.h"

#include "core/inline_array.h"
#include "core/math.h"
#include "core/memory.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_showdown_town.h"
#include "game/level_shapes.h"
#include "game/world_effects.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
constexpr uint32_t kPropertyAsset = 0x2012;     // of a body: the asset it came from
constexpr uint32_t kPropertyBodyEntry = 0x201E; // of a body: its MovingPart

EntityAvatarBreakableMonitorState& Fields(Entity* entity)
{
    return entity->breakableMonitor;
}

// Finds the body it watches, and reports that one's parts in the region.
void FindParts(const EntityAvatarBreakableMonitorState& own, void* body, void*& watched)
{
    if (HavokEntity_PropertyValue(body, kPropertyAsset) == own.bodyAsset)
    {
        if (!watched)
            watched = body;
        return;
    }
    if (!watched)
        return;
    const auto* const entry = static_cast<const MovingPart*>(HavokEntity_PropertyPointer(body, kPropertyBodyEntry));
    if (!entry || entry->spareBody != watched)
        return;
    const Vec4 position = HavokEntity_CenterOfMass(body);
    if (LevelShape_ContainsPoint(&position, own.region))
    {
        auto* const part = static_cast<Entity*>(body);
        EntityPresenceTracker_ReportEntity(own.partTracker, &part);
    }
}

// Tells the owner of what has come and gone since the last step.
void StepTracker(EntityPresenceTracker* tracker)
{
    auto* end = InlineArray_End<TrackedPresence>(tracker->entries);
    for (auto* entry = InlineArray_Begin<TrackedPresence>(tracker->entries); entry < end; ++entry)
    {
        switch (entry->state)
        {
        case 0:
            if (tracker->onLeave)
                tracker->onLeave(tracker->owner, entry->entity);
            InlineArray_Remove(&tracker->entries, entry);
            --entry;
            --end;
            break;
        case 1:
            if (tracker->onStay)
                tracker->onStay(tracker->owner, entry->entity);
            entry->state = 0;
            break;
        case 2:
            if (!tracker->reportsAtOnce && tracker->onEnter)
                tracker->onEnter(tracker->owner, entry->entity);
            entry->state = 0;
            break;
        default:
            break;
        }
    }
}

void SceneBegun(Entity* entity)
{
    EntityAvatarBreakableMonitorState& own = Fields(entity);
    if (!own.regionId)
        return;
    GameWorld* const world = entity->world;
    own.region = ShapeById(world->levelShapes, static_cast<uint16_t>(own.regionId));
    if (!own.region)
        return;
    Vec4 min{};
    Vec4 max{};
    LevelShape_GetAabb(own.region, &min, &max);
    own.regionPhantom = NewPhantom(min, max);
    HavokWorldObject_SetUserData(own.regionPhantom, entity);
    WorldPhysics_AddPhantom(&world->physics, own.regionPhantom, 0);
    own.regionWalls = RegionWalls_CreateForShape(world, own.region);
}
} // namespace

// 0x823FA310. The Xbox's own entity is 2816 bytes.
void EntityAvatarBreakableMonitor_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarBreakableMonitorParams);
}

// 0x823FA328
const ObjectClass* EntityAvatarBreakableMonitor_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarBreakableMonitor_GetSize;
        table.init = EntityAvatarBreakableMonitor_Init;
        table.destroy = EntityAvatarBreakableMonitor_Destroy;
        table.handleMessage = EntityAvatarBreakableMonitor_HandleMessage;
        table.step = ObjectClass_DoNothing;
        table.stepAfterPhysics = EntityAvatarBreakableMonitor_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x823FA3B8
int32_t EntityAvatarBreakableMonitor_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBreakableMonitorState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarBreakableMonitorParams*>(params);
    own.bodyAsset = ownParams.bodyAsset;
    own.partTracker = static_cast<EntityPresenceTracker*>(Mem_Alloc(sizeof(EntityPresenceTracker)));
    if (EntityPresenceTracker* const tracker = own.partTracker)
    {
        tracker->reportsAtOnce = 0;
        tracker->onEnter = EntityAvatarBreakableMonitor_RemoveFromList;
        tracker->onStay = nullptr;
        tracker->onLeave = EntityAvatarBreakableMonitor_AddToList;
        tracker->owner = entity;
        InlineArray_Init(&tracker->entries, sizeof(TrackedPresence), 0, 0);
    }
    InlineArray_Init(&own.leftBodies, sizeof(void*), 0, 0);
    own.watchedBody = nullptr;
    own.requiredPartCount = ownParams.requiredPartCount;
    own.regionId = ownParams.regionId;
    return 1;
}

// 0x823FA468
void EntityAvatarBreakableMonitor_Destroy(Object* object)
{
    EntityAvatarBreakableMonitorState& own = Fields(AsEntity(object));
    if (own.partTracker)
    {
        InlineArray_Free(&own.partTracker->entries);
        Mem_Free(own.partTracker);
    }
    if (own.regionWalls)
    {
        own.regionWalls->isStopped = 1;
        own.regionWalls = nullptr;
    }
    InlineArray_Free(&own.leftBodies);
}

// 0x823FA4D8
void EntityAvatarBreakableMonitor_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarBreakableMonitorState& own = Fields(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
    {
        const auto& removed = *static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed.object == entity && own.regionPhantom)
        {
            FreePhantom(removed.world, own.regionPhantom);
            own.regionPhantom = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
        SceneBegun(entity);
        break;
    case kObjMsgObjectGetInteractState:
    {
        auto* const state = static_cast<WorldMessageInteractState*>(message);
        state->state = own.leftBodies.count < own.requiredPartCount;
        state->points = own.leftBodies.count;
        return;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x823FA650. It skips the avatars' own step.
void EntityAvatarBreakableMonitor_StepAfterPhysics(Entity* entity, GameWorld*)
{
    EntityAvatarBreakableMonitorState& own = Fields(entity);
    if (own.regionPhantom)
    {
        for (int32_t i = 0; i < HavokPhantom_OverlapCount(own.regionPhantom); ++i)
        {
            if (void* const body = HavokCollidable_Entity(HavokPhantom_OverlapCollidable(own.regionPhantom, i)))
                FindParts(own, body, own.watchedBody);
        }
    }
    StepTracker(own.partTracker);
}

// 0x823FA8B8
void EntityAvatarBreakableMonitor_RemoveFromList(Entity* entity, Entity* part)
{
    InlineArray& list = Fields(entity).leftBodies;
    void** const end = InlineArray_End<void*>(list);
    for (void** body = InlineArray_Begin<void*>(list); body < end; ++body)
    {
        if (*body == part)
        {
            InlineArray_RemoveUnordered(&list, body);
            return;
        }
    }
}

// 0x823FA8F0
void EntityAvatarBreakableMonitor_AddToList(Entity* entity, Entity* part)
{
    *static_cast<void**>(InlineArray_Push(&Fields(entity).leftBodies)) = part;
}
