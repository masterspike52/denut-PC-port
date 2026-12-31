#include "game/script_conditions.h"

#include <bit>
#include <cfloat>
#include <cstring>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/thread_registry.h"
#include "core/vector_constants.h"
#include "game/entity.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/world_clock.h"
#include "game/worlds.h"
#include "platform/platform.h"

namespace
{
// 0x826B9BC8, shared by many tables.
int32_t NeverMet(void*, ScriptCondition*)
{
    return 0;
}

// 0x824E3AD0, shared by many tables.
void NoUpdate(void*, ScriptCondition*)
{
}

constexpr float kVehicleUprightDot = 0.75f; // 0x8210045C

GameWorld* World(void* world)
{
    return static_cast<GameWorld*>(world);
}

// The world lists hold the game's entities through other types.
const Entity* AsEntity(const void* object)
{
    return static_cast<const Entity*>(object);
}

ObjectGrid* GridOf(GameWorld* world)
{
    return &world->objectGrid;
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The inlined search for an event node of the type whose assetOrId matches.
ScriptEventNode* FindEvent(const ScriptEventList* list, int32_t type, uint32_t assetOrId)
{
    for (ScriptEventNode* node = ScriptEvents_Find(list, type); node; node = ScriptEvents_FindNext(node))
    {
        if (node->event.assetOrId == assetOrId)
            return node;
    }
    return nullptr;
}

// The first world 0x8B0 entity that passes Entity_IsLocalHumanPlayer, or null.
const Entity* FindLocalHumanActor(const GameWorld* world)
{
    for (const WorldPlayerActor* entry = world->playerActors; entry < world->playerActorsEnd; ++entry)
    {
        if (Entity_IsLocalHumanPlayer(entry->actor))
            return entry->actor;
    }
    return nullptr;
}

// For condition types 5 and 20: the shape's centre and the larger of its x and z half sizes.
void ShapeSearchArea(const LevelShape* shape, Vec4* centre, float* radius)
{
    if (shape->type <= kLevelShapePolygon)
        *centre = shape->center;
    Vec4 halfSizes{};
    LevelShape_GetHalfSizes(shape, &halfSizes);
    *radius = halfSizes.x - halfSizes.z >= 0.0f ? halfSizes.x : halfSizes.z;
}

// 2 when the condition's isRemovedOnceMet is zero, 1 otherwise.
int32_t MetResult(const ScriptCondition* condition)
{
    return condition->isRemovedOnceMet == 0 ? 2 : 1;
}
} // namespace

// 0x82D990C0
ScriptConditionType g_scriptConditionTypes[kScriptConditionTypeCount] = {
    {ScriptCondition_TestTimer, ScriptCondition_UpdateTimer},
    {ScriptCondition_TestLivingActorCount, ScriptCondition_UpdateLivingActorCount},
    {ScriptCondition_Test2, ScriptCondition_Update2},
    {NeverMet, NoUpdate},
    {NeverMet, NoUpdate},
    {ScriptCondition_TestEntityInElementShape, NoUpdate},
    {ScriptCondition_TestPlayerInShape, NoUpdate},
    {ScriptCondition_TestPlayerOutsideShape, NoUpdate},
    {NeverMet, NoUpdate},
    {ScriptCondition_TestLivingActorCountOfType, ScriptCondition_UpdateLivingActorCountOfType},
    {ScriptCondition_TestObjectGone, ScriptCondition_UpdateObjectGone},
    {NeverMet, NoUpdate},
    {NeverMet, NoUpdate},
    {ScriptCondition_TestGhoulyTriggered, NoUpdate},
    {ScriptCondition_TestDronesDone, ScriptCondition_UpdateDronesDone},
    {ScriptCondition_TestActorInShape, NoUpdate},
    {ScriptCondition_TestPlayerTalkedToNpc, ScriptCondition_UpdatePlayerTalkedToNpc},
    {nullptr, nullptr},
    {ScriptCondition_TestFlag, NoUpdate},
    {nullptr, nullptr},
    {ScriptCondition_TestObjectInShape, NoUpdate},
    {nullptr, nullptr},
};

size_t ScriptCondition_Size(uint32_t type)
{
    // The bytes after firstArg each type uses: its Xbox size at 0x82104C54 less 12.
    static constexpr uint8_t kArgBytes[kScriptConditionTypeCount] = {8, 8, 8, 16, 12, 8, 4,  4, 12, 12, 8,
                                                                     8, 8, 12, 8, 8, 12, 8, 8, 4,  8, 8};
    return offsetof(ScriptCondition, firstArg) + kArgBytes[type];
}

// 0x823A0BE0
void ScriptCondition_Init(ScriptCondition* condition, uint32_t type, ScriptCommandData* command)
{
    const size_t size = ScriptCondition_Size(type);
    if (size != offsetof(ScriptCondition, firstArg))
        std::memset(&condition->firstArg, 0, size - offsetof(ScriptCondition, firstArg));
    condition->type = type;
    condition->nextCommand = command;
    condition->isRemovedOnceMet = 1;
}

// 0x82399A78
void* ScriptConditions_Add(Array** array, const ScriptCondition* condition)
{
    void* const element = Array_Push(array);
    std::memcpy(element, condition, ScriptCondition_Size(condition->type));
    return element;
}

// 0x823A0C38
void Script_CountDown(GameWorld* world, float* timer, int32_t ignoresHolds)
{
    const WorldClock& clock = world->clock;
    if (ignoresHolds)
    {
        WorldClock_CountDown(&clock, timer);
        return;
    }
    if (clock.world->holds.holdCounts[1] != 0 || clock.world->holds.releaseTimers[1] > 0.0f)
        return;
    const float step = clock.stopTime <= 0.0f ? clock.timeScale * g_frameTime : 0.0f;
    if (std::bit_cast<uint32_t>(*timer) == 0)
        return;
    const float left = *timer - step;
    *timer = -left >= 0.0f ? 0.0f : left;
}

// 0x8239DB30
int32_t World_CountLivingActors(const GameWorld* world, int32_t id)
{
    int32_t count = 0;
    for (const WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
    {
        if (entry->kind != 1 || (id && entry->type != id))
            continue;
        const ActorBody* ac8 = AsEntity(entry->actor)->body;
        if (ac8->health != 0.0f || ac8->maxHealth == 0.0f)
            ++count;
    }
    return count;
}

// 0x82206CB0
int32_t Entity_IsLocalHumanPlayer(const Entity* entity)
{
    const Profile* player = entity->player;
    if (!player || !player->isLocal)
        return 0;
    return player->isAI == 0;
}

// 0x821E1C48. The Xbox reads address 0x1C when the queue is empty; this returns 0 there.
uint16_t Entity_GetDroneActionKind(const Entity* entity)
{
    const RingQueue* queue = entity->droneActions;
    if (!queue || queue->tail == queue->capacity)
        return 0;
    const uint8_t* front = queue->data + queue->head * queue->elementSize;
    uint16_t value;
    std::memcpy(&value, front + 0x1C, sizeof(value));
    return value;
}

int32_t (*g_isReachableHook)(Entity*, const Vec4*, int32_t, const LevelShape*); // 0x82E0B5C8

// 0x82217A50. With neither parent set, attachment is freed.
int32_t Entity_GetParentKind(Entity* entity)
{
    EntityAttachment* const block = entity->attachment;
    if (!block)
        return 0;
    if (block->parent)
        return 1;
    const EntityNode* const parent = entity->node.parent;
    if (parent && parent->parent)
        return 2;
    Mem_Free(block);
    entity->attachment = nullptr;
    return 0;
}

// 0x822179F0
Entity* Entity_GetParent(Entity* entity)
{
    EntityAttachment* const block = entity->attachment;
    switch (Entity_GetParentKind(entity))
    {
    case 1:
        return block->parent;
    case 2:
        return Entity_FromNode(entity->node.parent);
    default:
        return nullptr;
    }
}

// 0x82279688
int32_t ActorBody_CanAttack(const ActorBody* body)
{
    if (body->stunnedCount || body->attackingCount || body->noAttackTime > 0.0f || body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f)
        return 0;
    const ActorBodyFlags* const flags = body->flags;
    if ((flags->flags32 & 4) || (flags->flags72 & 2))
        return 0;
    return (flags->flags64 & 4) == 0;
}

// 0x82279770. Hands the body a place for the camera; without a position or rotation, a body holding one lets go.
void ActorBody_SetCameraPlacement(ActorBody* body, const Vec4* position, const Vec4* rotation)
{
    if (position && rotation)
    {
        body->placesCamera = 1;
        body->cameraPosition = *position;
        body->cameraRotation = *rotation;
    }
    else if (body->placesCamera)
    {
        body->cameraJumps = 1;
        body->releasesCamera = 1;
    }
}

// 0x8239DBB8
int32_t Entity_PassesQueryFlags(Entity* seeker, Entity* entity, uint32_t flags)
{
    if (entity == seeker)
        return 0;
    const ActorBody* const body = entity->body;
    if ((flags & 0x10000) && (body->flags->flags96 & 4))
        return 0;
    if ((flags & 0x40) && body->health == 0.0f && body->maxHealth != 0.0f)
        return 0;
    if ((flags & 2) && body->knockedDownCount)
        return 0;
    if ((flags & 8) && Entity_IsLocalHumanPlayer(entity))
        return 0;
    if ((flags & 0x100) && seeker)
    {
        for (Entity* node = entity; node; node = Entity_GetParent(node))
        {
            if (node == seeker)
                return 0;
        }
    }
    if ((flags & 0x200) && entity->entityKind != 1)
        return 0;
    if (flags & 0x400)
    {
        if (!seeker || !entity->mind)
            return 0;
        const TargetBox* const target = entity->mind->target;
        if (!target || target->entity != seeker)
            return 0;
    }
    if ((flags & 0x800) && !ActorBody_CanAttack(body) && !body->attackingCount)
        return 0;
    if ((flags & 0x1000) && entity->entityKind != 2 && !Entity_IsLocalHumanPlayer(entity))
        return 0;
    if ((flags & 0x2000) && !Entity_IsLocalHumanPlayer(entity))
        return 0;
    if ((flags & 0x20000) && seeker)
    {
        const Entity* const target = entity->mind ? entity->mind->focusEntity : nullptr;
        if (target != seeker)
            return 0;
    }
    if ((flags & 0x40000) && Entity_GetDroneActionKind(entity))
        return 0;
    if (flags & 0x8000)
        return entity->isShownInSlot[0] != 0;
    return 1;
}

// 0x8239DD90
int32_t Entity_CanReachEntity(Entity* seeker, const Entity* entity)
{
    if (!seeker)
        return 1;
    const Vec4 position = entity->position;
    if (!g_isReachableHook)
        return 1;
    return g_isReachableHook(seeker, &position, 0, nullptr) != 0;
}

// 0x8239DE08. Keeps the nearest entity that passes the query's tests.
int32_t WorldEntityQuery_KeepNearest(void* entry, void* context)
{
    auto* const query = static_cast<WorldEntityQuery*>(context);
    Entity* const entity = static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner);
    if (query->objectType && entity->tag != query->objectType)
        return 1;
    if (!Entity_PassesQueryFlags(query->seeker, entity, query->filterFlags))
        return 1;
    const Vec4 d = Sub(query->point, entity->position);
    const float distance = Dot3(d, d);
    if (!(distance < query->nearestDistanceSq))
        return 1;
    if ((query->filterFlags & 0x4000) && !Entity_CanReachEntity(query->seeker, entity))
        return 1;
    if (query->extraFilter && !query->extraFilter(query->seeker, entity))
        return 1;
    query->nearestDistanceSq = distance;
    query->nearest = entity;
    return 1;
}

// 0x82257258. Row 1 of the entity's transform over modelScale * scaleY.
void Entity_GetUpAxis(const Entity* entity, Vec4* out)
{
    const float scale = 1.0f / (entity->modelScale * entity->scaleY);
    const Vec4& row = entity->transform.r[1];
    *out = Vec4{row.x * scale, row.y * scale, row.z * scale, row.w * scale};
}

// 0x8239D8C8
Entity* World_FindNearestObject(const GameWorld* world, const Entity* seeker, const Vec4* point, int32_t type,
                             float radius)
{
    const Vec4 from = point ? *point : seeker->position;
    float nearest = radius <= 0.0f ? FLT_MAX : radius * radius;
    Entity* found = nullptr;
    for (const WorldObjectEntry* entry = InlineArray_Begin<const WorldObjectEntry>(world->objects);
         entry < InlineArray_End<const WorldObjectEntry>(world->objects); ++entry)
    {
        if (type && static_cast<int32_t>(entry->type) != type)
            continue;
        Entity* const entity = reinterpret_cast<Entity*>(entry->object);
        const Vec4 d = Sub(from, entity->position);
        const float distance = Dot3(d, d);
        if (!(distance >= nearest))
        {
            found = entity;
            nearest = distance;
        }
    }
    return found;
}

// 0x82230050. Claims a free query slot of the grid; 0 when all are taken.
int32_t ObjectGrid_ClaimQuerySlot(ObjectGrid* grid)
{
    ThreadRegistry_GetSlot(platform::CurrentThreadId());
    for (int32_t slot = 0; slot < kThreadSlotCount; ++slot)
    {
        if (!grid->slotsInUse[slot])
        {
            grid->slotsInUse[slot] = 1;
            return slot;
        }
    }
    return 0;
}

// 0x8239D980
Entity* World_FindNearestInGrid(GameWorld* world, Entity* seeker, const Vec4* point,
                                                           int32_t type, float radius)
{
    WorldEntityQuery query{};
    query.radiusSq = radius * radius;
    query.nearestDistanceSq = query.radiusSq;
    query.seeker = seeker;
    query.objectType = type;
    query.point = point ? *point : seeker->position;
    ObjectGrid* const grid = GridOf(world);
    const int32_t slot = ObjectGrid_ClaimQuerySlot(grid);
    ObjectGrid_QueryCube(grid, &query.point, radius, 1, WorldEntityQuery_KeepNearest, slot,
                         &query);
    grid->slotsInUse[slot] = 0;
    return query.nearest;
}

// 0x821B5AB0
int32_t ScriptCondition_TestTimer(void*, ScriptCondition* condition)
{
    return condition->firstArg.f == 0.0f;
}

// 0x821B27A8
void ScriptCondition_UpdateTimer(void* world, ScriptCondition* condition)
{
    Script_CountDown(World(world), &condition->firstArg.f, condition->secondArg.i);
}

// 0x823A0CB8, type 1.
int32_t ScriptCondition_TestLivingActorCount(void* world, ScriptCondition* condition)
{
    if (World_CountLivingActors(World(world), 0) > condition->firstArg.i)
        return 0;
    return condition->secondArg.f == 0.0f;
}

// 0x823A1400, type 1.
void ScriptCondition_UpdateLivingActorCount(void* world, ScriptCondition* condition)
{
    if (World_CountLivingActors(World(world), 0) <= condition->firstArg.i)
        Script_CountDown(World(world), &condition->secondArg.f, 0);
}

// 0x823A0D08. Consumes the matching event once the timer has run out.
int32_t ScriptCondition_Test2(void* world, ScriptCondition* condition)
{
    ScriptEventNode* const node = FindEvent(&World(world)->scriptEvents, kScriptEvent159, condition->firstArg.u);
    if (!node || condition->secondArg.f != 0.0f)
        return 0;
    ScriptEvents_Remove(node);
    return 1;
}

// 0x823A1448
void ScriptCondition_Update2(void* world, ScriptCondition* condition)
{
    if (FindEvent(&World(world)->scriptEvents, kScriptEvent159, condition->firstArg.u))
        Script_CountDown(World(world), &condition->secondArg.f, 0);
}

// 0x823A0DF8, type 5. An entity of type firstArg inside the shape whose elementId is secondArg, found by the object
// grid.
int32_t ScriptCondition_TestEntityInElementShape(void* world, ScriptCondition* condition)
{
    const LevelShapes& shapes = World(world)->levelShapes;
    const LevelShape* shape = nullptr;
    for (const LevelShape* candidate = shapes.begin; candidate < shapes.end; ++candidate)
    {
        if (candidate->elementId == static_cast<uint16_t>(condition->secondArg.u))
        {
            shape = candidate;
            break;
        }
    }
    if (!shape)
        return 0;
    Vec4 centre{};
    float radius;
    ShapeSearchArea(shape, &centre, &radius);
    const Entity* entity =
        World_FindNearestInGrid(World(world), nullptr, &centre, condition->firstArg.i, radius);
    if (!entity)
        return 0;
    const Vec4 position = entity->position;
    return LevelShape_ContainsPoint(&position, shape) != 0;
}

// 0x823A0EF8, type 20. An object of type firstArg from the world's 0x7FC list inside the shape whose id is secondArg.
int32_t ScriptCondition_TestObjectInShape(void* world, ScriptCondition* condition)
{
    const LevelShapes& shapes = World(world)->levelShapes;
    const LevelShape* shape = nullptr;
    for (const LevelShape* candidate = shapes.begin; candidate < shapes.end; ++candidate)
    {
        if (candidate->id == condition->secondArg.i)
        {
            shape = candidate;
            break;
        }
    }
    if (!shape)
        return 0;
    Vec4 centre{};
    float radius;
    ShapeSearchArea(shape, &centre, &radius);
    const Entity* entity = World_FindNearestObject(World(world), nullptr, &centre, condition->firstArg.i, radius);
    if (!entity)
        return 0;
    const Vec4 position = entity->position;
    return LevelShape_ContainsPoint(&position, shape) != 0;
}

// 0x823A0FF0, type 6.
int32_t ScriptCondition_TestPlayerInShape(void* world, ScriptCondition* condition)
{
    const Entity* entity = FindLocalHumanActor(World(world));
    if (!entity)
        return 0;
    const ActorBody* ac8 = entity->body;
    if (!(ac8->health != 0.0f) && ac8->maxHealth != 0.0f)
        return 0;
    return LevelShapes_FindByIdContainingPoint(&World(world)->levelShapes, &entity->position, condition->firstArg.i, false) !=
           nullptr;
}

// 0x823A1088, type 7.
int32_t ScriptCondition_TestPlayerOutsideShape(void* world, ScriptCondition* condition)
{
    const Entity* entity = FindLocalHumanActor(World(world));
    if (!entity)
        return 1;
    return LevelShapes_FindByIdContainingPoint(&World(world)->levelShapes, &entity->position, condition->firstArg.i, false) ==
           nullptr;
}

// 0x823A1100, type 9.
int32_t ScriptCondition_TestLivingActorCountOfType(void* world, ScriptCondition* condition)
{
    if (World_CountLivingActors(World(world), condition->secondArg.i) > condition->firstArg.i)
        return 0;
    return condition->thirdArg.f == 0.0f;
}

// 0x823A14D0, type 9.
void ScriptCondition_UpdateLivingActorCountOfType(void* world, ScriptCondition* condition)
{
    if (World_CountLivingActors(World(world), condition->secondArg.i) <= condition->firstArg.i)
        Script_CountDown(World(world), &condition->thirdArg.f, 0);
}

namespace
{
// For condition type 10: whether a world 0x7FC entity carries the id in elementId.
bool World_HasObjectWithElementId(const GameWorld* world, uint16_t id)
{
    for (const WorldObjectEntry* entry = InlineArray_Begin<const WorldObjectEntry>(world->objects);
         entry < InlineArray_End<const WorldObjectEntry>(world->objects); ++entry)
    {
        if (AsEntity(entry->object)->elementId == id)
            return true;
    }
    return false;
}
} // namespace

// 0x823A1150, type 10.
int32_t ScriptCondition_TestObjectGone(void* world, ScriptCondition* condition)
{
    const uint16_t id = static_cast<uint16_t>(condition->firstArg.u);
    if (id && World_HasObjectWithElementId(World(world), id))
        return 0;
    return condition->secondArg.f == 0.0f;
}

// 0x823A1518, type 10.
void ScriptCondition_UpdateObjectGone(void* world, ScriptCondition* condition)
{
    const uint16_t id = static_cast<uint16_t>(condition->firstArg.u);
    if (!id || !World_HasObjectWithElementId(World(world), id))
        Script_CountDown(World(world), &condition->secondArg.f, 0);
}

// 0x823A1268, type 13.
int32_t ScriptCondition_TestGhoulyTriggered(void* world, ScriptCondition* condition)
{
    const int32_t target = condition->firstArg.i > 1 ? condition->firstArg.i : 0;
    for (ScriptEventNode* node = ScriptEvents_Find(&World(world)->scriptEvents, kScriptEventGhoulyTriggered); node;
         node = ScriptEvents_FindNext(node))
    {
        if (target && static_cast<int32_t>(node->event.assetOrId) != target)
            continue;
        bool matched;
        switch (condition->secondArg.u)
        {
        case 0:
            matched = true;
            break;
        case 1:
            matched = node->event.secondWord != 0;
            break;
        case 2:
            matched = node->event.secondWord == 0;
            break;
        default:
            matched = true;
            break;
        }
        if (matched)
            return condition->thirdArg.f == 0.0f;
    }
    return 0;
}

// 0x823A11B8, type 14.
int32_t ScriptCondition_TestDronesDone(void* world, ScriptCondition* condition)
{
    const GameWorld* w = World(world);
    int32_t met = 0;
    for (const WorldActorEntry* entry = w->actors; entry < w->actorsEnd; ++entry)
    {
        if (entry->type != condition->firstArg.i)
            continue;
        const Entity* entity = AsEntity(entry->actor);
        if (Entity_GetDroneActionKind(entity) == 0 || entity->isDroneDone)
        {
            if (condition->secondArg.f == 0.0f)
                met = 1;
        }
        else if (entity->droneShape == 0)
        {
            return 0;
        }
    }
    return met;
}

// 0x823A1570, type 14.
void ScriptCondition_UpdateDronesDone(void* world, ScriptCondition* condition)
{
    GameWorld* const w = World(world);
    for (const WorldActorEntry* entry = w->actors; entry < w->actorsEnd; ++entry)
    {
        if (entry->type != condition->firstArg.i)
            continue;
        const Entity* entity = AsEntity(entry->actor);
        if (Entity_GetDroneActionKind(entity) == 0 || entity->isDroneDone)
            Script_CountDown(w, &condition->secondArg.f, 0);
        else if (entity->droneShape == 0)
            return;
    }
}

// 0x823A1368, type 15.
int32_t ScriptCondition_TestActorInShape(void* world, ScriptCondition* condition)
{
    const GameWorld* w = World(world);
    for (const WorldActorEntry* entry = w->actors; entry < w->actorsEnd; ++entry)
    {
        if (entry->kind != 1)
            continue;
        if (condition->firstArg.i > 1 && condition->firstArg.i != entry->type)
            continue;
        const Vec4 position = AsEntity(entry->actor)->position;
        if (LevelShapes_FindByIdContainingPoint(&w->levelShapes, &position, condition->secondArg.i, false))
            return 1;
    }
    return 0;
}

// 0x8225F588, type 16. Consumes the matching event once the timer has run out.
int32_t ScriptCondition_TestPlayerTalkedToNpc(void* world, ScriptCondition* condition)
{
    ScriptEventNode* const node = FindEvent(&World(world)->scriptEvents, kScriptEventPlayerTalkedToNpc, condition->firstArg.u);
    if (!node || condition->thirdArg.f != 0.0f)
        return 0;
    ScriptEvents_Remove(node);
    return MetResult(condition);
}

// 0x821E1618, type 16.
void ScriptCondition_UpdatePlayerTalkedToNpc(void* world, ScriptCondition* condition)
{
    if (FindEvent(&World(world)->scriptEvents, kScriptEventPlayerTalkedToNpc, condition->firstArg.u))
        Script_CountDown(World(world), &condition->thirdArg.f, 0);
}

// 0x82537BB0, type 17. Latches secondArg once a player entity has ride set, then waits on the timer.
int32_t ScriptCondition_TestPlayerEnteredRide(void* world, ScriptCondition* condition)
{
    if (condition->secondArg.i == 0)
    {
        const GameWorld* w = World(world);
        for (const WorldPlayerActor* entry = w->playerActors; entry < w->playerActorsEnd; ++entry)
        {
            if (Entity_IsLocalHumanPlayer(entry->actor) && entry->actor->ride != 0)
            {
                condition->secondArg.i = 1;
                break;
            }
        }
    }
    if (condition->secondArg.i == 0)
        return 0;
    return condition->firstArg.f == 0.0f;
}

// 0x82537CD8, type 17.
void ScriptCondition_UpdatePlayerEnteredRide(void* world, ScriptCondition* condition)
{
    if (condition->secondArg.i != 0)
        Script_CountDown(World(world), &condition->firstArg.f, 0);
}

// 0x82263EC0, type 18. Whether flag firstArg of the first player's set 0 equals secondArg.
int32_t ScriptCondition_TestFlag(void*, ScriptCondition* condition)
{
    if (!g_session.hasFirstPlayer)
        return 0;
    const uint32_t flag = condition->firstArg.u;
    const uint8_t* bits = g_session.players[0]->flags->data;
    const int32_t set = (bits[flag >> 3] & (1u << (flag & 7))) != 0;
    if (condition->secondArg.i != set)
        return 0;
    return MetResult(condition);
}

// 0x82537C48, type 19. Whether vehicle firstArg, or any vehicle when it's 0, stands upright: its up axis is near the
// world's.
int32_t ScriptCondition_TestVehicleUpright(void* world, ScriptCondition* condition)
{
    constexpr Vec4 kUp{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    const WorldLevel* level = World(world)->level;
    const int32_t id = condition->firstArg.i;
    for (Entity* const* it = InlineArray_Begin<Entity*>(level->vehicles); it < InlineArray_End<Entity*>(level->vehicles);
         ++it)
    {
        const Entity* entity = *it;
        if (id && entity->elementId != id)
            continue;
        Vec4 v;
        Entity_GetUpAxis(entity, &v);
        if (Dot3(v, kUp) >= kVehicleUprightDot)
            return 1;
    }
    return 0;
}

// 0x821C2168, type 21. Whether counter firstArg of the first player is at least secondArg.
int32_t ScriptCondition_TestCounter(void*, ScriptCondition* condition)
{
    if (!g_session.hasFirstPlayer)
        return 0;
    const auto* counters = reinterpret_cast<const uint32_t*>(g_session.players[0]->counters);
    return counters[condition->firstArg.u] >= condition->secondArg.u;
}
