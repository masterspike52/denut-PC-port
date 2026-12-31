#include "game/entity_mind_navigation.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "core/array.h"
#include "core/memory.h"
#include "game/actor_mind.h"
#include "game/avatar_navigation.h"
#include "game/camera_modes.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/level_shapes.h"
#include "game/path_mesh.h"
#include "game/state_common.h"
#include "game/world_path.h"
#include "platform/platform.h"

using camera_modes::Add;
using camera_modes::Dot3;
using camera_modes::Length3;
using camera_modes::Scale;
using camera_modes::Sub;

namespace
{
constexpr float kUnits = 100.0f;
constexpr float kMetres = 0.01f;
constexpr int32_t kRoom = 300;              // how far from a random position it looks for room
constexpr float kHoldSeconds = 60.0f;       // how long a place is held for
constexpr float kPathSeconds = 0.005f;      // the time a walker's path query may take
constexpr float kPathSecondsOther = 0.01f;  // and anything else's
constexpr float kPathHalfWidth = 5.0f;

// Like fctiwz: out of range values stop at the ends.
int32_t ToInt(float value)
{
    if (value != value || value <= -2147483648.0f)
        return INT32_MIN;
    if (value >= 2147483648.0f)
        return INT32_MAX;
    return static_cast<int32_t>(value);
}

// Its low 32 bits, as the Xbox compares them.
int32_t Square(int32_t value)
{
    return static_cast<int32_t>(static_cast<uint32_t>(value) * static_cast<uint32_t>(value));
}

int32_t DistanceSq(const PathEnginePosition& a, const PathEnginePosition& b)
{
    return static_cast<int32_t>(static_cast<uint32_t>(Square(a.x - b.x)) +
                                static_cast<uint32_t>(Square(a.y - b.y)));
}

Vec4 MeshPoint(const Vec4& p)
{
    return Vec4{p.z * kUnits, p.x * kUnits, p.y * kUnits, p.x * kUnits};
}

Vec4 Flat(const Vec4& v)
{
    return Vec4{v.x, 0.0f, v.z, v.w};
}

PathEngineShape* AgentShape(const NavigationHolder* holder)
{
    return static_cast<PathEngineShape*>(PathEngineAgent_GetShape(holder->agent));
}

const PadSample& Sample(const Entity* entity)
{
    return actor_state::Sample(entity->pad);
}

// The way an entity faces, as a path query takes it.
void FacingToMesh(Entity* entity, int32_t* z, int32_t* x)
{
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    const Vec4 facing = MeshPoint(Vector3_MoveAlongYaw(Vec4{}, angles[1], 1.0f));
    *z = ToInt(facing.x);
    *x = ToInt(facing.y);
}

// The part every path query shares; the item is zeroed.
void FillItem(PathQueryBase* item, int32_t kind, int32_t* index, NavigationSetup* setup,
              const NavigationHolder* holder, PathEngineContext* context, Entity* const* entities, int32_t count,
              uint32_t mask)
{
    item->kind = kind;
    item->ownerIndex = index;
    item->context = context;
    item->obstacleSets = setup->obstacleSets;
    item->ignoredSets = mask;
    item->ignoredNavigations = MindNavigation_ListEntityNavigations(entities, count);
    item->ignoredCount = count;
    item->agent = holder->agent;
}

void SetTarget(PathFindQuery* item, const PathEnginePosition& position)
{
    item->target[0] = position.x;
    item->target[1] = position.y;
    item->target[2] = position.cell;
}

// Whether the goal is free, with the entities' agents out of the way.
bool CanGoTo(const NavigationHolder* holder, NavigationSetup* setup, const PathEnginePosition* goal,
             PathEngineContext* context, uint32_t mask, Entity* const* entities, int32_t count, int32_t listCount)
{
    Navigation** const list = MindNavigation_ListEntityNavigations(entities, count);
    const bool free = NavigationHolder_CanGoToPosition(holder, setup, goal, context, mask, list, list ? count : listCount);
    if (list)
        Mem_Free(list);
    return free;
}

// Moves a random position to one with room for the entity, holds that, and gives its point.
int32_t TakePosition(Entity* entity, PathEnginePosition position, PathEngineContext* context, uint32_t mask, Vec4* out)
{
    NavigationHolder* const holder = entity->navigation->holder;
    NavigationSetup* const setup = holder->setup;
    if (position.cell <= -1)
        return 0;
    if (holder->walk->reservedAgent)
        NavigationHolder_ReleaseReservation(holder);
    position = NavigationSetup_FindRoomNear(setup, context, &position, AgentShape(holder), kRoom, &entity, 1, mask);
    if (position.cell <= -1)
        return 0;
    NavigationHolder_ReservePlace(holder, &position);
    *out = NavigationSetup_ToWorldPosition(setup, &position);
    return 1;
}
} // namespace

PathEngineContext* MindNavigation_Context(const NavigationSetup* setup, const Entity* entity)
{
    switch (entity->navigationPlace)
    {
    case 3:
        return setup->contexts[2];
    case 2:
        return setup->contexts[1];
    default:
        return setup->contexts[0];
    }
}

// 0x8224A3D0
int32_t entityMindHuman_WalkToPoint(ActorMind* mind, WorldPad* pad, const Vec4* point, float arrive, float slow,
                                      float speed, Entity* const* entities, int32_t count, uint32_t mask,
                                      int32_t boundNear, float step, float stepOffMesh, float stepReach, float near,
                                      float far, int32_t curve, int32_t noDirection, float curveLength, float curve1,
                                      float curve2)
{
    Entity* const entity = mind->entity;
    const ActorBody* const body = entity->body;
    if (body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f ||
        actor_state::Flag(body, kActorBodyFlagIgnorePathFinding))
        return kActorGoalRunning;
    const Navigation* const navigation = entity->navigation;
    if (!navigation || !navigation->holder || !navigation->holder->agent)
        return kActorGoalFailed;
    PathEngineContext* const context = MindNavigation_Context(entity->world->navigation.setup, entity);
    const int32_t result = MindNavigation_StepWalk(
        entity, context, entity->targetShape, entities, count, pad, point, arrive, slow, speed, mask, boundNear, step,
        stepOffMesh, stepReach, near, far, curve, noDirection, curveLength, curve1, curve2);
    if (result != kActorGoalRunning)
    {
        NavigationHolder* const holder = entity->navigation->holder;
        NavigationHolder_ReleaseReservation(holder);
        if (holder->walk->secondAgent)
        {
            PathEngineAgent_Destroy(holder->walk->secondAgent);
            holder->walk->secondAgent = nullptr;
        }
    }
    return result;
}

// 0x82232A08
int32_t MindNavigation_StepWalk(Entity* entity, PathEngineContext* context, const LevelShape* shape,
                                             Entity* const* entities, int32_t count, WorldPad* pad, const Vec4* point,
                                             float arrive, float slow, float speed, uint32_t mask, int32_t boundNear,
                                             float step, float stepOffMesh, float stepReach, float near, float far,
                                             int32_t curve, int32_t noDirection, float curveLength, float curve1,
                                             float curve2)
{
    Navigation* const navigation = entity->navigation;
    NavigationHolder* const holder = navigation->holder;
    NavigationSetup* const setup = holder->setup;
    WorldNavigation* const job = &entity->world->navigation;

    bool stepFailed = false;
    if (navigation->stepQueryIndex > -1)
    {
        PathStepQuery* const item = InlineArray_Begin<PathStepQuery>(job->stepQueries) + navigation->stepQueryIndex;
        if (item->isDone)
        {
            stepFailed = NavigationHolder_TakeQueryResult(holder, item) == 0;
            WorldNavigation_RemoveQuery(job, item, 1);
        }
    }
    int32_t ready = 1;
    if (navigation->findQueryIndex > -1)
    {
        PathFindQuery* const item = InlineArray_Begin<PathFindQuery>(job->findQueries) + navigation->findQueryIndex;
        ready = item->isDone;
        if (ready)
        {
            ready = NavigationHolder_TakeQueryResult(holder, item);
            WorldNavigation_RemoveQuery(job, item, 1);
            if (!ready)
            {
                MindNavigation_DropPath(entity);
                return kActorGoalFailed;
            }
        }
    }

    const PathEnginePosition at = PathEngineAgent_GetPosition(holder->agent);
    const PathEnginePosition goal = NavigationSetup_FindPositionBelow(setup, MeshPoint(*point));
    const Vec4 herePoint = MeshPoint(entity->position);
    PathEnginePosition here = NavigationSetup_FindPositionBelow(setup, herePoint);
    holder->walk->stepReachSquared = Square(ToInt(stepReach * kUnits));
    if (here.cell <= -1)
    {
        here.x = ToInt(herePoint.x);
        here.y = ToInt(herePoint.y);
        if (NavigationHolder_IsAgentBeyondReach(holder, &here))
        {
            MindNavigation_DropPath(entity);
            return kActorGoalFailed;
        }
        holder->walk->followsPath = 1;
    }
    if (!NavigationHolder_IsPositionUsable(holder, setup, &at, 1.5f, context))
    {
        MindNavigation_DropPath(entity);
        return kActorGoalFailed;
    }
    const float distance = actor_state::LengthXZ(Sub(entity->position, *point));
    if (distance <= arrive)
    {
        MindNavigation_DropPath(entity);
        return kActorGoalDone;
    }

    if (ready)
    {
        if (!stepFailed &&
            NavigationHolder_IsPathStillGood(holder, &at, &goal, distance * kUnits, near, far))
        {
            float move;
            if (NavigationHolder_GetStepDistance(holder, &at, &here, step, stepOffMesh, stepReach, &move))
            {
                WorldNavigation_RequestStep(job, navigation, holder, context, entities, count, mask, move);
                holder->walk->timeSinceStep = 0.0f;
            }
            else if (!holder->walk->followsPath && here.cell > -1)
            {
                MindNavigation_DropPath(entity);
                NavigationHolder_MoveAgent(holder, &here);
            }
        }
        else
        {
            if (!CanGoTo(holder, setup, &goal, context, mask, entities, count, count) ||
                (holder->walk->path && !holder->walk->followsPath))
            {
                MindNavigation_DropPath(entity);
                return kActorGoalFailed;
            }
            if (holder->walk->path)
                MindNavigation_DropPath(entity);
            WorldNavigation_RequestPath(job, entity, context, entities, count, &goal, shape, kPathSeconds,
                                                 mask, boundNear, 0, curve, noDirection, curveLength, curve1, curve2);
        }
    }
    if (holder->walk->timeSinceStep > 0.0f || holder->walk->followsPath)
        MindNavigation_PushStickTowards(here.x, here.y, at.x, at.y, distance, slow, speed, pad);
    return kActorGoalRunning;
}

// 0x8224B558
int32_t entityMindHuman_IsStuckByPoint(ActorMind* mind, const Vec4* point)
{
    const Entity* const entity = mind->entity;
    const ActorBody* const body = entity->body;
    float along;
    if (!actor_state::Flag(body, kActorBodyFlagIsContactingWall) ||
        !actorBody_IsMovingIntoWall(body, &along) || !actorBody_IsMovingAlongStick(body, &along))
    {
        if (body->unk3C0.x == 0.0f && body->unk3C0.y == 0.0f && body->unk3C0.z == 0.0f)
            return 0;
    }
    const float radius = body->entity->modelScale * body->entity->scaleZ * body->radius;
    return -(radius - Length3(Sub(entity->position, *point))) >= 0.0f ? 0 : 1;
}

// 0x823A4728
bool actorBody_IsMovingIntoWall(const ActorBody* body, float* out)
{
    constexpr float kInto = -0.7f;
    const Vec4 velocity = Flat(body->entity->velocity);
    if (velocity.x == 0.0f && velocity.z == 0.0f)
        return false;
    *out = Dot3(body->contacts[1].normal, Vec3_Normalize(velocity));
    return *out < kInto;
}

// 0x823A47D0
bool actorBody_IsMovingAlongStick(const ActorBody* body, float* out)
{
    const Vec4& velocity = body->entity->velocity;
    if (velocity.x == 0.0f && velocity.y == 0.0f && velocity.z == 0.0f)
        return false;
    const PadSample& sample = Sample(body->entity);
    if (sample.leftX == 0.0f && sample.leftY == 0.0f)
        return false;
    const Vec4 stick{sample.leftY, 0.0f, sample.leftX, 0.0f};
    *out = Dot3(Vec3_Normalize(stick), Vec3_Normalize(Flat(velocity)));
    return !(*out < 0.5f);
}

// 0x823A6678
int32_t MindNavigation_FindFreePlace(Entity* entity, Navigation* navigation, const Vec4* point,
                                      PathEngineContext* context, float horizontal, float distance, float vertical,
                                      Entity* const* entities, int32_t count, uint32_t mask, int32_t keep, Vec4* out)
{
    constexpr float kLeast = 3.0f;
    if (!navigation)
        navigation = entity->navigation;
    NavigationHolder* const holder = navigation->holder;
    NavigationSetup* const setup = holder->setup;
    if (!(horizontal > 0.0f))
        horizontal = kLeast;
    if (!(vertical > 0.0f))
        vertical = horizontal;
    const float room = distance > 0.0f ? distance : kLeast;

    const Vec4 around = MeshPoint(point ? *point : entity->position);
    PathEnginePosition position = NavigationSetup_FindPositionBelow(setup, around);
    if (position.cell == -1)
        position =
            NavigationSetup_FindPositionNear(setup, ToInt(horizontal * kUnits), ToInt(vertical * kUnits), around);
    if (position.cell <= -1)
        return 0;
    if (holder->walk->reservedAgent)
        NavigationHolder_ReleaseReservation(holder);
    if (!entities)
    {
        count = 1;
        entities = &entity;
    }
    position = NavigationSetup_FindRoomNear(setup, context, &position, AgentShape(holder), ToInt(room * kUnits),
                                               entities, count, mask);
    if (position.cell <= -1)
        return 0;
    if (keep)
        NavigationHolder_ReservePlace(holder, &position);
    *out = NavigationSetup_ToWorldPosition(setup, &position);
    return 1;
}

// 0x823A6080
int32_t MindNavigation_PickRandomPlaceNear(Entity* entity, const Vec4* point, PathEngineContext* context, Vec4* out,
                                      float distance, uint32_t mask)
{
    NavigationSetup* const setup = entity->navigation->holder->setup;
    const PathEnginePosition position = NavigationSetup_FindPositionBelow(setup, MeshPoint(point ? *point : entity->position));
    if (position.cell <= -1)
        return 0;
    return TakePosition(
        entity, PathEngineMesh_GetRandomPositionInSquare(setup->mesh, context, &position, ToInt(distance * kUnits), 0), context, mask,
        out);
}

// 0x823A6218
int32_t MindNavigation_PickRandomPlaceInBox(Entity* entity, const Vec4* point, const Vec4* a, const Vec4* b,
                                      PathEngineContext* context, Vec4* out, uint32_t mask)
{
    NavigationSetup* const setup = entity->navigation->holder->setup;
    const PathEnginePosition position = NavigationSetup_FindPositionBelow(setup, MeshPoint(point ? *point : entity->position));
    if (position.cell <= -1)
        return 0;
    int32_t corners[8];
    Navigation_GetBoxCorners(a, b, corners);
    return TakePosition(entity, PathEngineMesh_GetRandomPositionInQuad(setup->mesh, context, &position, corners, 0), context, mask,
                        out);
}

// 0x823A63A8. The Xbox leaves the centre unset for a shape past the polygon.
int32_t MindNavigation_PickRandomPlaceInShape(Entity* entity, const LevelShape* shape, PathEngineContext* context,
                                              Vec4* out, uint32_t mask)
{
    Vec4 centre{};
    if (shape->type <= kLevelShapePolygon)
        centre = shape->center;
    Vec4 min;
    Vec4 max;
    LevelShape_GetFlatBounds(shape, &min, &max);
    const Vec4 a{0.0f, 0.0f, (max.z - min.z) * 0.5f, 0.0f};
    const Vec4 b{(max.x - min.x) * 0.5f, 0.0f, 0.0f, 0.0f};
    centre.x = b.x + min.x;
    centre.z = a.z + min.z;
    return MindNavigation_PickRandomPlaceInBox(entity, &centre, &a, &b, context, out, mask);
}

// 0x823A64C0
int32_t MindNavigation_PickRandomPlaceInShapeNear(Entity* entity, const Vec4* point, const LevelShape* shape,
                                              PathEngineContext* context, Vec4* out, float radius, uint32_t mask)
{
    Vec4 centre = point ? *point : entity->position;
    Vec4 min;
    Vec4 max;
    LevelShape_GetFlatBounds(shape, &min, &max);
    const float lowX = std::max(min.x, centre.x - radius);
    const float lowZ = std::max(min.z, centre.z - radius);
    const float highX = std::min(max.x, centre.x + radius);
    const float highZ = std::min(max.z, centre.z + radius);
    if (lowX >= highX || !(lowZ < highZ))
        return 0;
    const Vec4 a{0.0f, 0.0f, (highZ - lowZ) * 0.5f, 0.0f};
    const Vec4 b{(highX - lowX) * 0.5f, 0.0f, 0.0f, 0.0f};
    centre.x = b.x + lowX;
    centre.z = a.z + lowZ;
    return MindNavigation_PickRandomPlaceInBox(entity, &centre, &a, &b, context, out, mask);
}

// 0x82398DF8
int32_t LevelShape_GetFlatBounds(const LevelShape* shape, Vec4* min, Vec4* max)
{
    *min = Vec4{};
    *max = Vec4{};
    float x;
    float z;
    switch (shape->type)
    {
    case kLevelShapeCylinder:
        x = z = shape->extents[2];
        break;
    case kLevelShapeBox:
        x = shape->extents[0];
        z = shape->extents[2];
        break;
    case kLevelShapePolygon:
        x = z = shape->boundingRadius;
        break;
    default:
        return 0;
    }
    const Vec4& centre = shape->center;
    *min = Vec4{centre.x - x, centre.y, centre.z - z, 0.0f};
    *max = Vec4{centre.x + x, centre.y, centre.z + z, 0.0f};
    return 1;
}

// 0x823A6890
int32_t MindNavigation_FindPathBetween(Entity* entity, Navigation* navigation, const Vec4* from, const Vec4* to,
                                              PathEngineContext* context, Entity* const* entities, int32_t count,
                                              uint32_t mask)
{
    NavigationHolder* const holder = navigation->holder;
    NavigationSetup* const setup = holder->setup;
    WorldNavigation* const job = &entity->world->navigation;
    if (navigation->findQueryIndex > -1)
    {
        PathFindQuery* const item = InlineArray_Begin<PathFindQuery>(job->findQueries) + navigation->findQueryIndex;
        if (!item->isDone)
            return kActorGoalRunning;
        const int32_t found = NavigationHolder_TakeQueryResult(holder, item);
        WorldNavigation_RemoveQuery(job, item, 1);
        return found ? kActorGoalDone : kActorGoalFailed;
    }

    const PathEnginePosition start = NavigationSetup_FindPositionBelow(setup, MeshPoint(*from));
    const PathEnginePosition goal = NavigationSetup_FindPositionBelow(setup, MeshPoint(*to));
    if (!NavigationHolder_IsPositionUsable(holder, setup, &start, -1.0f, context) ||
        !CanGoTo(holder, setup, &goal, context, mask, entities, count, 0))
        return kActorGoalFailed;
    NavigationHolder_MoveAgent(holder, &start);

    PathFindQuery item{};
    FillItem(&item, 0, &navigation->findQueryIndex, setup, holder, context, entities, count, mask);
    item.enabledLinkKinds = 2;
    item.timeLimit = kPathSecondsOther;
    SetTarget(&item, goal);
    FacingToMesh(entity, &item.facingZ, &item.facingX);
    item.curveLength = 300;
    item.firstTurnRatio = 0.4f;
    item.secondTurnRatio = 0.2f;
    holder->walk->boundsKind = 0;
    holder->walk->boundsMargin = 0;
    NavigationHolder_GetQueryBounds(holder, &goal, nullptr, item.bounds);
    WorldNavigation_QueueQuery(job, &item);
    return kActorGoalRunning;
}

// 0x823A3638
int32_t MindNavigation_RequestFleePath(Entity* entity, const Entity* other, float distance, float ahead, uint32_t mask,
                                        Vec4* out)
{
    Navigation* const navigation = entity->navigation;
    if (!navigation || !navigation->holder || !navigation->holder->agent)
        return kActorGoalFailed;
    NavigationHolder* const holder = navigation->holder;
    NavigationSetup* const setup = holder->setup;
    WorldNavigation* const job = &entity->world->navigation;
    PathEnginePosition position = NavigationSetup_FindWorldPosition(setup, Add(Scale(other->velocity, ahead), other->position));
    if (position.cell <= -1)
    {
        position = NavigationSetup_FindWorldPosition(setup, other->position);
        if (position.cell <= -1)
            return kActorGoalFailed;
    }
    if (navigation->findQueryIndex > -1)
    {
        PathFindQuery* const item = InlineArray_Begin<PathFindQuery>(job->findQueries) + navigation->findQueryIndex;
        if (item->kind == 1)
        {
            if (!item->isDone)
                return kActorGoalRunning;
            const int32_t found = NavigationHolder_TakeQueryResult(holder, item);
            WorldNavigation_RemoveQuery(job, item, 1);
            if (!found)
                return kActorGoalFailed;
            const PathEnginePosition end = PathEnginePath_GetLastPoint(holder->walk->path);
            *out = NavigationSetup_ToWorldPosition(setup, &end);
            return kActorGoalDone;
        }
        WorldNavigation_RemoveQuery(job, item, 1);
    }
    PathFindQuery item{};
    FillItem(&item, 1, &navigation->findQueryIndex, setup, holder, MindNavigation_Context(setup, entity), nullptr, 0, mask);
    SetTarget(&item, position);
    item.fleeDistance = distance * kUnits;
    item.timeLimit = kPathSeconds;
    NavigationHolder_GetQueryBounds(holder, &position, nullptr, item.bounds);
    WorldNavigation_QueueQuery(job, &item);
    return kActorGoalRunning;
}

// 0x823A3890
int32_t MindNavigation_FindFleePathNow(Entity* entity, const Entity* other, float distance, float ahead, Vec4* out)
{
    const Navigation* const navigation = entity->navigation;
    if (!navigation || !navigation->holder || !navigation->holder->agent)
        return 0;
    NavigationHolder* const holder = navigation->holder;
    NavigationSetup* const setup = holder->setup;
    PathTimeLimitCallback limit;
    limit.timeLimit = kPathSeconds;
    limit.startCounter = platform::QueryCounter();
    const float between = Length3(Sub(entity->position, other->position));
    if (between > distance)
        distance = between * 1.2f;
    const PathEnginePosition position =
        NavigationSetup_FindWorldPosition(setup, Add(Scale(other->velocity, ahead), other->position));
    if (position.cell <= -1)
        return 0;
    PathEngineContext* const context = MindNavigation_Context(setup, entity);
    if (context)
    {
        int32_t bounds[4]{};
        NavigationHolder_GetQueryBounds(holder, &position, nullptr, bounds);
        if (bounds[0] == bounds[2] || bounds[1] == bounds[3])
            PathEngineContext_ClearBounds(context);
        else
            PathEngineContext_SetBounds(context, bounds);
    }
    holder->walk->followsPath = 0;
    if (holder->walk->path)
        NavigationHolder_DestroyPath(holder);
    const int32_t awayFrom[3] = {position.x, position.y, position.cell};
    holder->walk->path =
        PathEngineAgent_FindPathAwayWithAbort(holder->agent, context, awayFrom, ToInt(distance * kUnits), &limit);
    if (!holder->walk->path)
        return 0;
    const PathEnginePosition end = PathEnginePath_GetLastPoint(holder->walk->path);
    *out = NavigationSetup_ToWorldPosition(setup, &end);
    return 1;
}

// 0x823A6B70
int32_t MindNavigation_CopyPathPoints(const Entity* entity, const Navigation* navigation, InlineArray* list)
{
    if (!navigation)
        navigation = entity->navigation;
    if (!navigation || !navigation->holder->walk->path)
        return 0;
    const NavigationSetup* const setup = navigation->holder->setup;
    void* const path = navigation->holder->walk->path;
    const int32_t count = PathEnginePath_GetPointCount(path);
    for (int32_t i = 0; i < count; ++i)
    {
        const PathEnginePosition position = PathEnginePath_GetPoint(path, i);
        MindPathPoint point{};
        point.position = NavigationSetup_ToWorldPosition(setup, &position);
        point.link = i < count - 1 ? PathEnginePath_GetConnectionFrom(path, i) : -1;
        std::memcpy(InlineArray_Push(list), &point, list->elementSize);
    }
    return 1;
}

// 0x825460D8. The points lie flat, 10 wide; one reached by a link is of type 2. The Xbox also takes a missing link,
// and writes before the points when the first leaves by one.
void WorldPath_AddFoundPathPoints(WorldPath* path, const GameWorld* world,
                                           const InlineArray* list)
{
    constexpr Vec4 kSide{-1.0f, 0.0f, 0.0f, 0.0f};
    MindPathPoint* const points = InlineArray_Begin<MindPathPoint>(*list);
    for (int32_t i = 0; i < list->count; ++i)
    {
        MindPathPoint* const current = points + i;
        MindPathPoint* const next = i && i == list->count - 1 ? current : current + 1;
        MindPathPoint* const last = i ? current - 1 : current;
        current->position.y = 0.0f;
        next->position.y = 0.0f;
        last->position.y = 0.0f;
        const Vec4 way = next == current ? Vec3_Normalize(Sub(current->position, last->position))
                                         : Vec3_Normalize(Sub(next->position, current->position));
        if (!i)
            current->position = Sub(current->position, way);

        auto** const slot = static_cast<WorldPathPoint**>(InlineArray_Push(&path->points));
        void* const block = Mem_Alloc(sizeof(WorldPathPoint));
        WorldPathPoint* const point = block ? new (block) WorldPathPoint() : nullptr;
        *slot = point;
        point->speedLimit = 0.0f;
        point->type = 0;
        if (last->link != -1)
        {
            point->type = 2;
            const InlineArray& links = world->navigation.links;
            for (const auto* link = InlineArray_Begin<NavigationLink>(links); link < InlineArray_End<NavigationLink>(links);
                 ++link)
            {
                if (link->connectionIndex != last->link)
                    continue;
                last->position = link->start;
                current->position = link->end;
                break;
            }
            if (i)
                slot[-1]->position = last->position;
        }

        point->position = current->position;
        float angles[3]{};
        Vector3_ToPitchYaw(&angles[0], &angles[1], Vec3_Normalize(Sub(next->position, last->position)));
        const Vec4 side = Scale(Vector3_RotateByEulerXYZ(angles, kSide), kPathHalfWidth);
        point->backEdge = Sub(current->position, side);
        point->frontEdge = Add(current->position, side);
        point->innerPoint = current->position;
        point->outerPoint = current->position;
        point->sideDirection = Vec3_Normalize(Sub(point->frontEdge, point->position));
        point->direction = way;
        point->reverseDirection = Vec4{-way.x, -way.y, -way.z, -way.w};
        point->planeDistance = Dot3(point->position, way);
        point->halfWidth = 10.0f;
        point->halfHeight = 1.0f;
    }
}

// 0x82271590
Navigation** MindNavigation_ListEntityNavigations(Entity* const* entities, int32_t count)
{
    if (!entities || !count)
        return nullptr;
    auto** const list = static_cast<Navigation**>(Mem_Alloc(static_cast<uint32_t>(count * sizeof(Navigation*))));
    for (int32_t i = 0; i < count; ++i)
        list[i] = entities[i]->navigation;
    return list;
}

// 0x821E7BC8
PathEnginePosition PathEnginePath_GetLastPoint(void* path)
{
    return PathEnginePath_GetPoint(path, PathEnginePath_GetPointCount(path) - 1);
}

// 0x821E7E60
bool NavigationHolder_IsPositionUsable(const NavigationHolder* holder, const NavigationSetup* setup,
                                   const PathEnginePosition* position, float most, PathEngineContext* context)
{
    return position && position->cell >= 0 && (most <= 0.0f || holder->walk->timeSinceStep < most) &&
           !PathEngineMesh_IsImpassableAt(setup->mesh, context, position);
}

// 0x823AC480
bool NavigationHolder_CanGoToPosition(const NavigationHolder* holder, NavigationSetup* setup,
                                   const PathEnginePosition* position, PathEngineContext* context, uint32_t mask,
                                   Navigation* const* navigations, int32_t count)
{
    if (!position || position->cell < 0)
        return false;
    Array* removed = nullptr;
    if (context && (mask || count))
        removed = PathEngineContext_TakeOutIgnored(context, setup->obstacleSets, mask, navigations, count);
    const bool blocked = PathEngineAgent_IsBlockedAt(holder->agent, context, position) != 0;
    if (removed)
        PathEngineContext_PutBackIgnored(context, &removed);
    return !blocked && !PathEngineMesh_IsImpassableAt(setup->mesh, context, position);
}

// 0x82263F30
void WorldNavigation_QueueQuery(WorldNavigation* job, PathQueryBase* item)
{
    item->links = reinterpret_cast<NavigationLinkList*>(job);
    InlineArray* list;
    if (static_cast<uint32_t>(item->kind) < 2)
        list = &job->findQueries;
    else if (static_cast<uint32_t>(item->kind) < 5)
        list = &job->stepQueries;
    else
        return;
    std::memcpy(InlineArray_Push(list), item, list->elementSize);
    *item->ownerIndex = list->count - 1;
}

// 0x82274BA8
int32_t NavigationHolder_TakeQueryResult(NavigationHolder* holder, const PathQueryBase* item)
{
    NavigationWalk* const walk = holder->walk;
    if (static_cast<uint32_t>(item->kind) < 2)
    {
        const auto* const found = static_cast<const PathFindQuery*>(item);
        walk->path = found->path;
        if (!walk->path)
            return 0;
        const PathEnginePosition end = PathEnginePath_GetLastPoint(walk->path);
        const PathEnginePosition goal{found->target[0], found->target[1], found->target[2]};
        walk->pathFallsShort = PathEnginePosition_Equals(&end, &goal) ? 0 : 1;
        return 1;
    }
    if (item->kind == 2 && !static_cast<const PathStepQuery*>(item)->result)
    {
        walk->followsPath = 1;
        return 1;
    }
    return 0;
}

// 0x8236E730
PathEnginePosition NavigationSetup_FindRoomNear(NavigationSetup* setup, PathEngineContext* context,
                                               const PathEnginePosition* position, PathEngineShape* shape,
                                               int32_t distance, Entity* const* entities, int32_t count, uint32_t mask)
{
    Array* removed = nullptr;
    if (context && (mask || count))
    {
        Navigation** const list = MindNavigation_ListEntityNavigations(entities, count);
        removed = PathEngineContext_TakeOutIgnored(context, setup->obstacleSets, mask, list, list ? count : 0);
        if (list)
            Mem_Free(list);
    }
    const PathEnginePosition found = PathEngineMesh_FindClosestFreePosition(setup->mesh, shape, context, position, distance);
    if (removed)
        PathEngineContext_PutBackIgnored(context, &removed);
    return found;
}

// 0x8236EBD8
int32_t NavigationHolder_ReservePlace(NavigationHolder* holder, const PathEnginePosition* position)
{
    if (holder->walk->reservedAgent)
        NavigationHolder_ReleaseReservation(holder);
    PathEngineAgent* const agent = PathEngineMesh_NewAgent(holder->setup->mesh, AgentShape(holder), position);
    holder->walk->reservedAgent = agent;
    if (!agent)
        return 0;
    PathEngineObstacleSet_AddAgent(holder->setup->obstacleSets[0], agent);
    holder->walk->reservationTime = kHoldSeconds;
    return 1;
}

// 0x8236ED70. The Xbox takes the centre of a shape past the polygon from what's on its stack.
void NavigationHolder_GetQueryBounds(const NavigationHolder* holder, const PathEnginePosition* position,
                                   const LevelShape* shape, int32_t* bounds)
{
    const PathEnginePosition at = PathEngineAgent_GetPosition(holder->agent);
    const int32_t margin = holder->walk->boundsMargin * 100;
    switch (holder->walk->boundsKind)
    {
    case 1:
        bounds[0] = at.x - margin;
        bounds[1] = at.y - margin;
        bounds[2] = at.x + margin;
        bounds[3] = at.y + margin;
        break;
    case 3:
        bounds[0] = std::min(at.x, position->x) - margin;
        bounds[1] = std::min(at.y, position->y) - margin;
        bounds[2] = std::max(at.x, position->x) + margin;
        bounds[3] = std::max(at.y, position->y) + margin;
        break;
    case 4:
        if (shape)
        {
            Vec4 half{};
            LevelShape_GetHalfSizes(shape, &half);
            half = MeshPoint(half);
            const Vec4 centre = shape->type <= kLevelShapePolygon ? MeshPoint(shape->center) : Vec4{};
            bounds[0] = ToInt(centre.x - half.x);
            bounds[1] = ToInt(centre.y - half.y);
            bounds[2] = ToInt(half.x + centre.x);
            bounds[3] = ToInt(half.y + centre.y);
            break;
        }
        [[fallthrough]];
    case 0:
        std::memset(bounds, 0, 4 * sizeof(int32_t));
        break;
    default:
        break;
    }
}

// 0x823A6C80
int32_t NavigationHolder_IsPathStillGood(const NavigationHolder* holder, const PathEnginePosition* at,
                                             const PathEnginePosition* goal, float distance, float near, float far)
{
    void* const path = holder->walk->path;
    if (!path)
        return 0;
    const PathEnginePosition end = PathEnginePath_GetLastPoint(path);
    const bool isShort = holder->walk->pathFallsShort != 0;
    const int32_t close = Square(ToInt((isShort ? 8.0f : 5.0f) * kUnits));
    const int32_t goalMoved = DistanceSq(*goal, end);
    if (DistanceSq(end, *at) <= close || ToInt(distance * distance) <= close)
        return goalMoved < Square(ToInt(near * kUnits)) ? 1 : 0;
    if (!isShort && goalMoved >= Square(ToInt(far * kUnits)))
        return 0;
    return 1;
}

// 0x823A6DF8
void WorldNavigation_RequestPath(WorldNavigation* job, Entity* entity, PathEngineContext* context,
                                          Entity* const* entities, int32_t count, const PathEnginePosition* goal,
                                          const LevelShape* shape, float seconds, uint32_t mask, int32_t boundNear,
                                          int32_t noBounds, int32_t curve, int32_t noDirection, float curveLength,
                                          float curve1, float curve2)
{
    Navigation* const navigation = entity->navigation;
    NavigationHolder* const holder = navigation->holder;
    PathFindQuery item{};
    FillItem(&item, 0, &navigation->findQueryIndex, job->setup, holder, context, entities, count, mask);
    item.timeLimit = seconds;
    SetTarget(&item, *goal);
    if (curve)
    {
        if (!noDirection)
            FacingToMesh(entity, &item.facingZ, &item.facingX);
        item.firstTurnRatio = curve1;
        item.secondTurnRatio = curve2;
        item.curveLength = ToInt(curveLength * kUnits);
    }
    if (!noBounds)
    {
        NavigationWalk* const walk = holder->walk;
        const int32_t kind = walk->boundsKind;
        const int32_t margin = walk->boundsMargin;
        if (boundNear)
        {
            walk->boundsKind = 3;
            walk->boundsMargin = 20;
        }
        NavigationHolder_GetQueryBounds(holder, goal, shape, item.bounds);
        if (boundNear)
        {
            walk->boundsKind = kind;
            walk->boundsMargin = margin;
        }
    }
    WorldNavigation_QueueQuery(job, &item);
    holder->walk->followsPath = 0;
}

// 0x823A7010
void WorldNavigation_RequestStep(WorldNavigation* job, Navigation* navigation, const NavigationHolder* holder,
                                          PathEngineContext* context, Entity* const* entities, int32_t count,
                                          uint32_t mask, float distance)
{
    PathStepQuery item{};
    FillItem(&item, 2, &navigation->stepQueryIndex, job->setup, holder, context, entities, count, mask);
    item.path = holder->walk->path;
    item.distance = distance * kUnits;
    WorldNavigation_QueueQuery(job, &item);
}

// 0x823A70D0
int32_t NavigationHolder_GetStepDistance(const NavigationHolder* holder, const PathEnginePosition* at,
                                             const PathEnginePosition* here, float step, float offMesh, float reach,
                                             float* out)
{
    *out = 0.0f;
    if (PathEnginePath_GetPointCount(holder->walk->path) <= 1)
        return 0;
    const int32_t distanceSq = DistanceSq(*here, *at);
    const bool near = holder->walk->followsPath
                          ? distanceSq < Square(ToInt(offMesh * kUnits))
                          : static_cast<float>(std::sqrt(static_cast<double>(distanceSq))) * kMetres + step < reach;
    if (near)
        *out = step;
    return *out > 0.0f ? 1 : 0;
}

// 0x823A7200
void MindNavigation_PushStickTowards(int32_t hereZ, int32_t hereX, int32_t thereZ, int32_t thereX, float distance,
                                          float slow, float speed, WorldPad* pad)
{
    const Vec4 way{static_cast<float>(thereX - hereX) * kMetres, 0.0f, static_cast<float>(thereZ - hereZ) * kMetres,
                   0.0f};
    if (slow > 0.25f)
        speed = Math_Remap(distance, 0.25f, slow, 0.1f, speed + 0.1f);
    speed = std::min(speed, 1.0f);
    const Vec4 stick = Scale(Vec3_Normalize(way), speed);
    PadSample& sample = pad->state.samples[pad->state.latestIndex];
    sample.leftX = stick.z;
    sample.leftY = stick.x;
}

// 0x823A7328
void MindNavigation_DropPath(Entity* entity)
{
    Navigation* const navigation = entity->navigation;
    NavigationHolder* const holder = navigation->holder;
    if (holder)
    {
        Navigation_CancelQueries(navigation);
        if (holder->walk->path)
            NavigationHolder_DestroyPath(holder);
    }
    navigation->releasesWhenFree = 0;
    holder->walk->agentPosition = Add(entity->position, Vec4{1.0f, 1.0f, 1.0f, 0.0f});
}
