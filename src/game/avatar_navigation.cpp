#include "game/avatar_navigation.h"

#include <cmath>
#include <cstdlib>

#include "core/caff.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "game/actor_mind.h"
#include "game/asset_handlers.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/model_instance.h"
#include "game/path_mesh.h"
#include "game/replay_recorder.h"
#include "game/world_clock.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "libraries/path_engine.h"

namespace
{
constexpr int32_t kHolderActor = 3;     // the holder kind with a walk
constexpr int kModelPathShapeSlot = 17; // ModelChunks 0x44
constexpr float kUnits = 100.0f;        // flt_82000AD8
constexpr float kMoved = 0.01f;         // flt_821051C0, a squared length
constexpr int32_t kSearch = 300;
constexpr int32_t kMeshLimit = 1500000;

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// A world position in the mesh's units, moved by the shape's centre. The height is counted once more, unscaled.
Vec4 MeshPoint(const Vec4& position, int32_t centreZ, int32_t centreX)
{
    return Vec4{position.z * kUnits + static_cast<float>(centreZ), position.x * kUnits + static_cast<float>(centreX),
                position.y * kUnits + position.y, 0.0f};
}

// Takes the navigation out of the list an item keeps of those it runs for.
void DropFromItem(PathQueryBase* item, const Entity_9B0* navigation)
{
    for (int32_t i = 0; i < item->ignoredCount; ++i)
        if (reinterpret_cast<const void*>(item->ignoredNavigations[i]) == navigation)
            item->ignoredNavigations[i] = nullptr;
}
} // namespace

// 0x823975A8
void avatar_util_823975A8(Entity_9B0* navigation)
{
    if (navigation->jobHolder && navigation->holder)
        avatar_util_helper_82396528(navigation->jobHolder->job, navigation);
    actorMind_util_82397620(navigation);
    if (navigation->holder)
    {
        avatar_util_helper_8236EA90(navigation->holder);
        navigation->holder = nullptr;
    }
    Mem_Free(navigation);
}

// 0x82396528
void avatar_util_helper_82396528(WorldNavigation* job, const Entity_9B0* navigation)
{
    for (auto* item = InlineArray_Begin<PathStepQuery>(job->stepQueries); item < InlineArray_End<PathStepQuery>(job->stepQueries);
         ++item)
        DropFromItem(item, navigation);
    for (auto* item = InlineArray_Begin<PathFindQuery>(job->findQueries); item < InlineArray_End<PathFindQuery>(job->findQueries);
         ++item)
        DropFromItem(item, navigation);
}

// 0x8236EA90
void avatar_util_helper_8236EA90(NavigationHolder* holder)
{
    if (holder->walk)
    {
        if (holder->walk->path)
            entityMindHuman_util_8236EB78(holder);
        if (holder->walk->secondAgent)
        {
            PathEngineAgent_vf0(holder->walk->secondAgent);
            holder->walk->secondAgent = nullptr;
        }
        entityMindHuman_util_8236EC98(holder);
        Mem_Free(holder->walk);
    }
    if (holder->agent)
    {
        if (holder->kind != kHolderActor)
            if (void* const shape = PathEngineAgent_vf2(holder->agent))
                Unknown15Object_vf0(shape);
        PathEngineAgent_vf0(holder->agent);
        holder->agent = nullptr;
    }
    Mem_Free(holder);
}

// 0x8236EC98
void entityMindHuman_util_8236EC98(NavigationHolder* holder)
{
    if (holder->walk->reservedAgent)
    {
        Unknown15Object_vf0(holder->walk->reservedAgent);
        holder->walk->reservedAgent = nullptr;
    }
    holder->walk->reservationTime = 0.0f;
}

// 0x82226608
int32_t avatar_shared_82226608(GameWorld* world, Entity_9B0* navigation)
{
    NavigationHolder* const holder = navigation->holder;
    if (!holder)
        return 0;
    if (navigation->releasesWhenFree)
    {
        actorMind_util_82397620(navigation);
        if (holder->walk->path)
            entityMindHuman_util_8236EB78(holder);
        navigation->releasesWhenFree = 0;
        if (holder->walk->secondAgent)
        {
            PathEngineAgent_vf0(holder->walk->secondAgent);
            holder->walk->secondAgent = nullptr;
        }
    }
    if (navigation->hasNoAgent)
        return 0;
    if (holder->agent)
        return 1;
    if (!WorldClock_CountDown(&world->clock, &navigation->unk14))
        return 0;
    navigation->unk14 = 1.0f;
    if (holder->kind != kHolderActor)
        return 0;
    Entity* const entity = navigation->entity;
    const NavigationSetup* const setup = world->navigation.setup;
    const uint8_t state = entity->body->sizeKind;
    PathEngineShape* shape = setup->shapes[0];
    if (state == 3)
        shape = setup->shapes[1];
    else if (state == 4 || state == 5)
        shape = setup->shapes[2];
    Common_util_821B5998(world, navigation, 0, 0, shape, setup->obstacleSets[3], entity->position);
    return 0;
}

// 0x821B5998. The world's navigationWorld and currentNavigation are what a navigation's jobHolder points to.
void Common_util_821B5998(GameWorld* world, Entity_9B0* navigation, int32_t centreZ, int32_t centreX,
                          PathEngineShape* shape, PathEngineObstacleSet* set, const Vec4& position)
{
    navigation->jobHolder = reinterpret_cast<Entity_9B0_00*>(&world->navigationWorld);
    WorldNavigation* const job = world->currentNavigation;
    if (!job->setup)
        return;
    NavigationHolder* const holder = navigation->holder;
    holder->shapeCentre[0] = centreZ;
    holder->shapeCentre[1] = centreX;
    const PathEnginePosition at = avatar_util_8236E4F0(job->setup, MeshPoint(position, centreZ, centreX));
    if (at.cell <= -1)
        return;
    holder->setup = job->setup;
    avatar_util_821D6BE8(holder, set, shape, &at);
}

// 0x821D6BE8
int32_t avatar_util_821D6BE8(NavigationHolder* holder, PathEngineObstacleSet* set, PathEngineShape* shape,
                             const PathEnginePosition* position)
{
    if (!position || position->cell < 0)
        return 0;
    PathEngineAgent* const agent = PathEngineMesh_vf56(holder->setup->mesh, shape, position);
    holder->agent = agent;
    if (!agent)
        return 0;
    PathEngineAgent_vf3(agent, holder);
    holder->obstacleSet = set;
    if (set)
        PathEngineObstacleSet_vf1(set, agent);
    return 1;
}

// 0x821D6B28
int32_t avatar_shared_821D6B28(NavigationHolder* holder, PathEngineShape* shape, const PathEnginePosition* position)
{
    if (!position || position->cell < 0)
        return 0;
    if (holder->agent)
    {
        if (holder->kind != kHolderActor)
            if (void* const old = PathEngineAgent_vf2(holder->agent))
                Unknown15Object_vf0(old);
        PathEngineAgent_vf0(holder->agent);
        holder->agent = nullptr;
    }
    return avatar_util_821D6BE8(holder, holder->obstacleSet, shape, position);
}

// 0x8236ED08
int32_t entityMindHuman_util_8236ED08(NavigationHolder* holder, const PathEnginePosition* position)
{
    if (!position || position->cell < 0)
        return 0;
    PathEngineAgent_vf6(holder->agent, position);
    return 1;
}

// 0x8224A328
bool banjoactorStrategy_util_8224A328(NavigationHolder* holder, const PathEnginePosition* position)
{
    const PathEnginePosition at = PathEngineAgent_vf5(holder->agent);
    // The Xbox's products wrap at 32 bits.
    const auto first = static_cast<uint32_t>(at.x - position->x);
    const auto second = static_cast<uint32_t>(at.y - position->y);
    return static_cast<int32_t>(first * first + second * second) >= holder->walk->stepReachSquared;
}

// 0x821DEF10
PathEngineShape* avatar_util_821DEF10(Entity* entity, int32_t* centreZ, int32_t* centreX)
{
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    if (model && model->asset)
    {
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
        const auto* const shapes = static_cast<const int32_t*>(chunks->chunks[kModelPathShapeSlot]);
        if (shapes && shapes[0] > 0)
        {
            const float scale = entity->modelScale * entity->scaleZ;
            float angles[3];
            Common_util_82217FD0(entity, angles);
            return avatar_NewRotatedPathShape(shapes + 1, angles[1], scale, centreZ, centreX);
        }
    }
    Vec4 corners[8];
    avatar_GetWorldBoxCorners(entity, corners);
    for (Vec4& corner : corners)
        corner = Sub(corner, entity->position);
    return avatar_util_82202930(corners, centreZ, centreX);
}

// 0x82202930
PathEngineShape* avatar_util_82202930(const Vec4* corners, int32_t* centreZ, int32_t* centreX)
{
    PathEngineRootInterface* const root = PathEngine_Get();
    *centreZ = 0;
    *centreX = 0;
    InlineArray points;
    InlineArray hull;
    InlineArray_Init(&points, sizeof(Vec4), 8, 0);
    InlineArray_Init(&hull, sizeof(Vec4), 8, 0);
    for (int i = 0; i < 8; ++i)
        *static_cast<Vec4*>(InlineArray_Push(&points)) =
            Vec4{std::trunc(corners[i].z * kUnits), std::trunc(corners[i].x * kUnits), 0.0f, 0.0f};

    PathEngineShape* shape = nullptr;
    if (avatar_util_helper_8236F068(&points, &hull))
    {
        const int32_t count = hull.count;
        auto* const coords = static_cast<int32_t*>(Mem_Alloc(static_cast<uint32_t>(count) * 8));
        const Vec4* const outline = InlineArray_Begin<Vec4>(hull);
        for (int32_t i = 0; i < count; ++i)
        {
            coords[i * 2] = static_cast<int32_t>(outline[i].x);
            coords[i * 2 + 1] = static_cast<int32_t>(outline[i].y);
            *centreZ += coords[i * 2];
            *centreX += coords[i * 2 + 1];
        }
        *centreZ /= count;
        *centreX /= count;
        for (int32_t i = 0; i < count; ++i)
        {
            coords[i * 2] -= *centreZ;
            coords[i * 2 + 1] -= *centreX;
        }
        shape = PathEngineRootInterface_vf8(root, count, coords);
        Mem_Free(coords);
    }
    InlineArray_Free(&points);
    InlineArray_Free(&hull);
    return shape;
}

// 0x8236F068. Points within 2 of the one before them are dropped; the hull goes up one side and back down the other.
int32_t avatar_util_helper_8236F068(InlineArray* points, InlineArray* hull)
{
    constexpr float kSame = 2.0f;
    if (points->end > points->data)
        std::qsort(points->data, points->count, points->elementSize, Compare_Vec2XY);
    Vec4* const first = InlineArray_Begin<Vec4>(*points);
    for (Vec4* it = InlineArray_End<Vec4>(*points) - 1; it - 1 >= first; --it)
    {
        const Vec4 delta = Sub(it[0], it[-1]);
        if (std::fabs(delta.x) <= kSame && std::fabs(delta.y) <= kSame && std::fabs(delta.z) <= kSame)
            InlineArray_Remove(points, it);
    }
    if (points->count < 3)
        return 0;

    const Vec4* const last = InlineArray_End<Vec4>(*points) - 1;
    const Vec4* anchor = first;
    *static_cast<Vec4*>(InlineArray_Push(hull)) = *first;
    for (const Vec4* it = first + 1; it < last; ++it)
    {
        if (!avatar_util_helper_8236F250(points, anchor, it, 1))
            continue;
        *static_cast<Vec4*>(InlineArray_Push(hull)) = *it;
        anchor = it;
    }
    *static_cast<Vec4*>(InlineArray_Push(hull)) = *last;
    anchor = last;
    for (const Vec4* it = last - 1; it > first; --it)
    {
        if (!avatar_util_helper_8236F250(points, anchor, it, 0))
            continue;
        *static_cast<Vec4*>(InlineArray_Push(hull)) = *it;
        anchor = it;
    }
    return 1;
}

// 0x8236F250. Whether every point past the candidate, or before it, is on one side of the line from anchor to it.
bool avatar_util_helper_8236F250(const InlineArray* points, const Vec4* anchor, const Vec4* candidate, int32_t forward)
{
    const Vec4* const first = InlineArray_Begin<Vec4>(*points);
    const Vec4* const last = InlineArray_End<Vec4>(*points) - 1;
    const Vec4 along = Sub(*candidate, *anchor);
    const int step = forward ? 1 : -1;
    for (const Vec4* it = candidate + step; forward ? it <= last : it >= first; it += step)
    {
        if (it == anchor)
            continue;
        const Vec4 delta = Sub(*it, *anchor);
        if (along.y * delta.x - along.x * delta.y <= 0.0f)
            return false;
    }
    return true;
}

// 0x8236F3B0
int Compare_Vec2XY(const void* a, const void* b)
{
    const auto* const left = static_cast<const Vec4*>(a);
    const auto* const right = static_cast<const Vec4*>(b);
    if (left->x < right->x)
        return -1;
    if (left->x != right->x)
        return 1;
    return left->y >= right->y ? 1 : -1;
}

// 0x8236E4F0
PathEnginePosition avatar_util_8236E4F0(const NavigationSetup* setup, const Vec4& point)
{
    const PathEnginePosition at = Common_util_82204F20(setup, point);
    return at.cell == -1 ? entityMindHuman_util_8236E400(setup, kSearch, kSearch, point) : at;
}

// 0x8236E400
PathEnginePosition entityMindHuman_util_8236E400(const NavigationSetup* setup, int32_t horizontal, int32_t vertical,
                                             const Vec4& point)
{
    const int32_t coords[3] = {static_cast<int32_t>(point.x), static_cast<int32_t>(point.y),
                               static_cast<int32_t>(point.z)};
    if (std::abs(coords[0]) + horizontal >= kMeshLimit || std::abs(coords[1]) + horizontal >= kMeshLimit)
        return PathEnginePosition{0, 0, -1};
    return PathEngineMesh_vf20(setup->mesh, coords, horizontal, vertical);
}

// 0x8236E580
PathEnginePosition entityMindHuman_util_8236E580(const NavigationSetup* setup, const Vec4& position)
{
    return avatar_util_8236E4F0(
        setup, Vec4{position.z * kUnits, position.x * kUnits, position.y * kUnits, position.x * kUnits});
}

// 0x8221AA80
void avatar_util_8221AA80(Entity* entity, int32_t keepsPath)
{
    Entity_9B0* const navigation = entity->navigation;
    if (!navigation || !avatar_shared_82226608(entity->world, navigation))
        return;
    NavigationHolder* const holder = navigation->holder;
    if (holder->kind != kHolderActor)
    {
        avatar_util_helper_822BA350(entity);
        return;
    }
    NavigationWalk* const path = holder->walk;
    if (path->reservedAgent && path->reservationTime != 0.0f)
    {
        path->reservationTime = path->reservationTime - entity->frameTime >= 0.0f ? path->reservationTime - entity->frameTime : 0.0f;
        if (path->reservationTime == 0.0f)
            entityMindHuman_util_8236EC98(holder);
    }
    if ((path->path || navigation->findQueryIndex > -1) && !keepsPath)
        avatar_util_helper_822BA5F0(entity);
    else
        avatar_util_helper_822BA350(entity);
}

// 0x822BA350. An actor's agent only moves where nothing is in the way; anything else that turns gets a new shape.
void avatar_util_helper_822BA350(Entity* entity)
{
    NavigationHolder* const holder = entity->navigation->holder;
    const Vec4 position = entity->position;
    if (!holder->obstacleSet || !PathEngineObstacleSet_vf5(holder->obstacleSet, holder->agent))
        return;
    bool turned = false;
    PathEngineShape* shape = nullptr;
    if (holder->kind == kHolderActor)
    {
        const Vec4 moved = Sub(position, holder->walk->agentPosition);
        if (Dot3(moved, moved) <= kMoved)
            return;
    }
    else
    {
        if (!(entity->bodyFlags & 0x80))
            return;
        if (Dot3(entity->angularVelocity, entity->angularVelocity) > kMoved)
        {
            turned = true;
            int32_t centreZ;
            int32_t centreX;
            shape = avatar_util_821DEF10(entity, &centreZ, &centreX);
            if (shape)
            {
                holder->shapeCentre[0] = centreZ;
                holder->shapeCentre[1] = centreX;
            }
        }
        else if (Dot3(entity->velocity, entity->velocity) <= kMoved)
        {
            return;
        }
    }

    const PathEnginePosition at =
        avatar_util_8236E4F0(holder->setup, MeshPoint(position, holder->shapeCentre[0], holder->shapeCentre[1]));
    if (at.cell <= -1)
    {
        if (shape)
            PathEngineShape_vf0(shape);
        return;
    }
    if (holder->kind == kHolderActor)
    {
        const NavigationSetup* const setup = holder->setup;
        const uint8_t place = entity->navigation->entity->navigationPlace;
        PathEngineContext* const context = place == 3 ? setup->contexts[2] : place == 2 ? setup->contexts[1] : setup->contexts[0];
        if (PathEngineMesh_vf89(setup->mesh, context, &at))
            return;
    }
    if (turned && shape)
    {
        avatar_shared_821D6B28(holder, shape, &at);
        return;
    }
    entityMindHuman_util_8236ED08(holder, &at);
    if (holder->kind == kHolderActor)
        holder->walk->agentPosition = position;
}

// 0x822BA5F0. The agent runs ahead along the path for its entity to follow, and only comes back once it has strayed.
void avatar_util_helper_822BA5F0(Entity* entity)
{
    Entity_9B0* const navigation = entity->navigation;
    if (navigation->findQueryIndex > -1)
        return;
    NavigationHolder* const holder = navigation->holder;
    const PathEnginePosition at = entityMindHuman_util_8236E580(holder->setup, entity->position);
    if (at.cell <= -1)
        return;
    holder->walk->timeSinceStep += entity->frameTime;
    if (!banjoactorStrategy_util_8224A328(holder, &at))
        return;
    actorMind_util_82397620(navigation);
    if (holder->walk->path)
        entityMindHuman_util_8236EB78(holder);
    navigation->releasesWhenFree = 0;
    entityMindHuman_util_8236ED08(holder, &at);
}

// 0x8221C8F8
void avatar_util_helper_8221C8F8(Entity_758* part)
{
    Entity_9B0* const navigation = part->navigation ? part->navigation->navigation : nullptr;
    if (!navigation || part->navigation->keepsAgentStill || !avatar_shared_82226608(part->entity->world, navigation) ||
        part->worldState != 1)
        return;
    NavigationHolder* const holder = navigation->holder;
    PathEngineShape* shape = nullptr;
    if (Dot3(part->angularVelocity, part->angularVelocity) > kMoved)
    {
        Vec4 corners[8] = {};
        Vec4 middle;
        int32_t centreZ;
        int32_t centreX;
        avatar_util_8234A438(part, corners, &middle);
        shape = avatar_util_82202930(corners, &centreZ, &centreX);
        if (shape)
        {
            holder->shapeCentre[0] = centreZ;
            holder->shapeCentre[1] = centreX;
        }
    }
    else if (Dot3(part->velocity, part->velocity) <= kMoved)
    {
        return;
    }
    Matrix44 transform;
    avatar_util_82349A98(&transform, part);
    const PathEnginePosition at =
        avatar_util_8236E4F0(holder->setup, MeshPoint(transform.r[3], holder->shapeCentre[0], holder->shapeCentre[1]));
    if (at.cell <= -1)
    {
        if (shape)
            PathEngineShape_vf0(shape);
    }
    else if (shape)
    {
        avatar_shared_821D6B28(holder, shape, &at);
    }
    else
    {
        entityMindHuman_util_8236ED08(holder, &at);
    }
}

// 0x8234A438
int32_t avatar_util_8234A438(const Entity_758* part, Vec4* corners, Vec4* middle)
{
    if (!part->body)
        return 0;
    Vec4 rotation;
    if (part->worldState == 1)
    {
        Matrix44 transform;
        avatar_util_82349A98(&transform, part);
        *middle = transform.r[3];
        rotation = Quat_Normalize(Quat_FromMatrix(transform));
    }
    else
    {
        const Matrix44 transform = HavokRigidBody_Transform(part->body);
        *middle = transform.r[3];
        hkQuaternion_setFromRotation(&rotation, &transform);
    }
    avatar_util_helper_8234A748(part->navigation->boxCentre, part->navigation->halfSize, Matrix44_RotationQuaternion(rotation), corners);
    return 1;
}

// 0x822BA188. Only what weighs over 5 or whose box is over an eighth keeps its place in the navigation.
void avatar_HandleMessage_helper_822BA188(Entity* entity, GameWorld* world)
{
    constexpr float kHeavy = 5.0f;    // flt_82104B08
    constexpr float kLarge = 0.125f;  // flt_82104B34
    constexpr uint8_t kMotionFixed = 7;
    if (!entity->navigation || !entity->navigation->holder)
        return;
    const WorldNavigation* const job = &world->navigation;
    bool keep = false;
    if (job->setup)
    {
        const int32_t kind = entity->navigation->holder->kind;
        if (kind != 0 && kind != 1)
            return;
        keep = kind == 1;
        if (!keep && entity->rigidBody)
        {
            Vec4 min;
            Vec4 max;
            Common_util_822052E8(entity, &min, &max);
            keep = entity->mass > kHeavy ||
                   std::fabs(min.z - max.z) * std::fabs(min.y - max.y) * std::fabs(min.x - max.x) > kLarge;
        }
    }
    if (!keep)
    {
        avatar_util_823975A8(entity->navigation);
        entity->navigation = nullptr;
        return;
    }
    if (job->setup->contexts[4] && !entity->gameRef && entity->rigidBody &&
        HavokEntity_MotionType(entity->rigidBody) == kMotionFixed)
    {
        avatar_HandleMessage_helper_822B9ED8(entity, world);
        return;
    }
    const NavigationSetup* const setup = entity->world->navigation.setup;
    int32_t centreZ;
    int32_t centreX;
    PathEngineShape* const shape = avatar_util_821DEF10(entity, &centreZ, &centreX);
    if (shape && setup)
        Common_util_821B5998(entity->world, entity->navigation, centreZ, centreX, shape, setup->obstacleSets[1], entity->position);
}

// 0x822B9ED8
void avatar_HandleMessage_helper_822B9ED8(Entity* entity, GameWorld* world)
{
    if (entity->navigation)
    {
        avatar_util_823975A8(entity->navigation);
        entity->navigation = nullptr;
    }
    const WorldNavigation* const job = &world->navigation;
    if (!job->setup || job->isPreprocessed)
        return;
    const Vec4& at = entity->position;
    PathEnginePosition position =
        Common_util_82204F20(job->setup, Vec4{at.z * kUnits, at.x * kUnits, at.y * kUnits, at.x * kUnits});
    if (position.cell <= -1 || avatar_HandleMessage_helper_822BA020(entity, job->setup, &position))
        return;
    int32_t centreZ;
    int32_t centreX;
    PathEngineShape* const shape = avatar_util_821DEF10(entity, &centreZ, &centreX);
    avatar_util_8236E628(job->setup, &position, centreZ, centreX, at.y * kUnits);
    if (shape && position.cell > -1)
        PathEngineContext_vf1(job->setup->contexts[4], PathEngineMesh_vf56(job->setup->mesh, shape, &position));
}

// 0x822BA020
int32_t avatar_HandleMessage_helper_822BA020(Entity* entity, const NavigationSetup* setup,
                                             const PathEnginePosition* position)
{
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    if (!model || !model->asset)
        return 0;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    const auto* const shapes = static_cast<const int32_t*>(chunks->chunks[kModelPathShapeSlot]);
    if (!shapes || !shapes[0])
        return 0;
    const float scale = entity->modelScale * entity->scaleZ;
    const int32_t* record = shapes + 1;
    for (int32_t i = 0; i < shapes[0]; ++i)
    {
        float angles[3];
        Common_util_82217FD0(entity, angles);
        int32_t centreZ;
        int32_t centreX;
        PathEngineShape* const shape = avatar_NewRotatedPathShape(record, angles[1], scale, &centreZ, &centreX);
        PathEnginePosition at = *position;
        avatar_util_8236E628(setup, &at, centreZ, centreX, entity->position.y * kUnits);
        if (shape && at.cell > -1)
            PathEngineContext_vf1(setup->contexts[4], PathEngineMesh_vf56(setup->mesh, shape, &at));
        record += 2 * record[0] + 2;
    }
    return 1;
}

// 0x8234A748
void avatar_util_helper_8234A748(const Vec4& centre, const Vec4& half, const Matrix44& matrix, Vec4* out)
{
    // Each corner's signs, from the masks at 0x82115DC0.
    static constexpr float kSigns[8][3] = {{-1.0f, -1.0f, -1.0f}, {1.0f, -1.0f, -1.0f}, {-1.0f, -1.0f, 1.0f},
                                           {1.0f, -1.0f, 1.0f},   {1.0f, 1.0f, 1.0f},   {-1.0f, 1.0f, -1.0f},
                                           {1.0f, 1.0f, -1.0f},   {-1.0f, 1.0f, 1.0f}};
    for (int i = 0; i < 8; ++i)
    {
        const Vec4 corner{centre.x + half.x * kSigns[i][0], centre.y + half.y * kSigns[i][1],
                          centre.z + half.z * kSigns[i][2], 0.0f};
        const Vec4 turned = Vec3_TransformNormal(corner, matrix);
        out[i] = Vec4{turned.x + matrix.r[3].x, turned.y + matrix.r[3].y, turned.z + matrix.r[3].z,
                      turned.w + matrix.r[3].w};
    }
}
