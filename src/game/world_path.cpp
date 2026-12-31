#include "game/world_path.h"

#include <cmath>
#include <new>

#include "core/inline_array.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/mp_objectives.h"
#include "game/script_conditions.h"

namespace
{
constexpr uint16_t kElementCheckpoint = 22;

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 AddScaled(const Vec4& a, const Vec4& v, float scale)
{
    return Vec4{a.x + v.x * scale, a.y + v.y * scale, a.z + v.z * scale, a.w + v.w * scale};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

Vec4 Cross3(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

Vec4 UnitY()
{
    return Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
}

// An element's position with w 0.
Vec4 Position(const LevelElement* element)
{
    return Vec4{element->position[0], element->position[1], element->position[2], 0.0f};
}

// A Mem_Alloc'd object, null when the allocation fails.
template <typename T>
T* MemNew()
{
    void* const block = Mem_Alloc(sizeof(T));
    return block ? new (block) T() : nullptr;
}

// The side planes 0x822D11F0 sets and 0x822D0F28 repeats inline.
void SetSidePlanes(WorldPathSegment* segment)
{
    const WorldPathPoint* const from = segment->startPoint;
    const WorldPathPoint* const to = segment->endPoint;
    segment->sideNormal = Vec3_Normalize(Cross3(Sub(to->backEdge, from->backEdge), UnitY()));
    segment->sideDistance = Dot3(from->backEdge, segment->sideNormal);
    segment->otherSideNormal = Vec3_Normalize(Cross3(UnitY(), Sub(to->frontEdge, from->frontEdge)));
    segment->otherSideDistance = Dot3(from->frontEdge, segment->otherSideNormal);
}

// The halfway yaw from one segment's to the next, wrapped to 0..2pi and then to -pi..pi.
float HalfwayYaw(float from, float to)
{
    constexpr float kInvTwoPi = 0.15915494f;             // flt_82109928
    constexpr double kTwoPiDouble = 6.2831854820251465; // dbl_82109930
    constexpr double kAlmostHalf = 0.49999999;          // dbl_82109918
    const float turns = (to - from) * kInvTwoPi;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
    const float diff = static_cast<float>((static_cast<double>(turns) - whole) * kTwoPiDouble);
    const float halfway = diff * 0.5f + from;
    const float halfwayTurns = halfway * kInvTwoPi;
    const float below = static_cast<float>(std::nearbyint(static_cast<double>(halfwayTurns) - kAlmostHalf));
    const float wrapped = static_cast<float>((static_cast<double>(halfwayTurns) - below) * kTwoPiDouble);
    const float wrappedTurns = wrapped * kInvTwoPi;
    const float wrappedWhole = static_cast<float>(std::nearbyint(static_cast<double>(wrappedTurns)));
    return static_cast<float>((static_cast<double>(wrappedTurns) - wrappedWhole) * kTwoPiDouble);
}

// 0x822D1420, shared by two segment classes: the height between the points' positions at t.
float PointHeightAt(const WorldPathSegment* segment, float t)
{
    const float from = segment->startPoint->position.y;
    return (segment->endPoint->position.y - from) * t + from;
}

// The lower of a point's backEdge and frontEdge heights, as 0x8223DA98 selects it.
float LowerEdgeHeight(const WorldPathPoint* point)
{
    return point->backEdge.y - point->frontEdge.y >= 0.0f ? point->frontEdge.y : point->backEdge.y;
}
} // namespace

// 0x822D0A10. Frees it with flag bit 0.
void WorldPathPoint::Destroy(int32_t flags)
{
    if (flags & 1)
        Mem_Free(this);
}

// 0x822D0EE0. Frees it with flag bit 0.
void WorldPathSegment::Destroy(int32_t flags)
{
    if (flags & 1)
        Mem_Free(this);
}

// 0x822D1300. How far the position is from the first point toward the second, as a fraction.
float WorldPathSegment::GetFractionAt(const Vec4& position) const
{
    const float ahead = Dot3(Sub(startPoint->position, position), startPoint->direction);
    const float behind = Dot3(Sub(endPoint->position, position), startPoint->reverseDirection);
    return ahead / (behind + ahead);
}

// 0x822D11F0
void WorldPathGroundSegment::BuildPlanes()
{
    SetSidePlanes(this);
}

// 0x822D1358. Whether the position is between the points and at least the margin inside both side planes.
bool WorldPathGroundSegment::ContainsPoint(const Vec4& position, float margin) const
{
    if (!(Dot3(startPoint->direction, position) - startPoint->planeDistance >= 0.0f))
        return false;
    if (endPoint->planeDistance + Dot3(endPoint->reverseDirection, position) < 0.0f)
        return false;
    if (Dot3(sideNormal, position) - sideDistance < margin)
        return false;
    return !(Dot3(otherSideNormal, position) - otherSideDistance < margin);
}

// 0x8223DA98. The height at t between the points' lower edges.
float WorldPathGroundSegment::GetHeightAt(float t) const
{
    const float from = LowerEdgeHeight(startPoint);
    return (LowerEdgeHeight(endPoint) - from) * t + from;
}

// 0x821E41C8, Vector3_DistanceXZ
float WorldPathGroundSegment::GetDistanceBetween(const Vec4& a, const Vec4& b) const
{
    const float x = a.x - b.x;
    const float z = a.z - b.z;
    return std::sqrt(z * z + x * x);
}

float WorldPathPointHeightSegment::GetHeightAt(float t) const
{
    return PointHeightAt(this, t);
}

// 0x822D0F28. The side planes, then a floor and a ceiling the first point's halfHeight below and above the points.
void WorldPathFlyingSegment::BuildPlanes()
{
    SetSidePlanes(this);
    const WorldPathPoint* const from = startPoint;
    const WorldPathPoint* const to = endPoint;
    Vec4 low = from->position;
    low.y -= from->halfHeight;
    Vec4 lowEnd = to->position;
    lowEnd.y -= to->halfHeight;
    floorNormal = Vec3_Normalize(Cross3(from->sideDirection, Sub(lowEnd, low)));
    floorDistance = Dot3(low, floorNormal);
    Vec4 high = from->position;
    high.y += from->halfHeight;
    Vec4 highEnd = to->position;
    highEnd.y += to->halfHeight;
    ceilingNormal = Vec3_Normalize(Cross3(Sub(highEnd, high), from->sideDirection));
    ceilingDistance = Dot3(high, ceilingNormal);
}

// 0x82235DC8. As 0x822D1358, and at least the margin inside the floor and the ceiling too.
bool WorldPathFlyingSegment::ContainsPoint(const Vec4& position, float margin) const
{
    if (!(Dot3(startPoint->direction, position) - startPoint->planeDistance >= 0.0f))
        return false;
    if (endPoint->planeDistance + Dot3(endPoint->reverseDirection, position) < 0.0f)
        return false;
    if (Dot3(sideNormal, position) - sideDistance < margin)
        return false;
    if (Dot3(otherSideNormal, position) - otherSideDistance < margin)
        return false;
    if (Dot3(floorNormal, position) - floorDistance < margin)
        return false;
    return !(Dot3(ceilingNormal, position) - ceilingDistance < margin);
}

float WorldPathFlyingSegment::GetHeightAt(float t) const
{
    return PointHeightAt(this, t);
}

// 0x822D11A8. The distance between the positions.
float WorldPathFlyingSegment::GetDistanceBetween(const Vec4& a, const Vec4& b) const
{
    return Length3(Sub(a, b));
}

// 0x822CFF10. A new empty path at the end of the world's list.
WorldPath* WorldPath_Create(GameWorld* world)
{
    auto* const path = static_cast<WorldPath*>(Mem_AllocZeroed(sizeof(WorldPath)));
    WorldPath* last = world->paths;
    if (last)
    {
        while (last->next)
            last = last->next;
        last->next = path;
    }
    else
    {
        world->paths = path;
    }
    path->previous = last;
    path->next = nullptr;
    path->world = world;
    path->lapCount = 0;
    InlineArray_Init(&path->points, sizeof(WorldPathPoint*), 32, 0); // 4 bytes on the Xbox
    InlineArray_Init(&path->segments, sizeof(WorldPathSegment*), 32, 0);
    InlineArray_Init(&path->followers, sizeof(void*), 8, 0);
    return path;
}

// 0x822D0940. Adds a segment between the points, its class picked by the second point's type.
void WorldPath_AddSegment(WorldPath* path, WorldPathPoint* from, WorldPathPoint* to)
{
    auto** const slot = static_cast<WorldPathSegment**>(InlineArray_Push(&path->segments));
    WorldPathSegment* segment;
    if (to->type == 2)
    {
        segment = MemNew<WorldPathFlyingSegment>();
        segment->kind = 6;
    }
    else if (to->type == 1)
    {
        segment = MemNew<WorldPathPointHeightSegment>();
        segment->kind = 3;
    }
    else
    {
        segment = MemNew<WorldPathGroundSegment>();
        segment->kind = 0;
    }
    *slot = segment;
    segment->startPoint = from;
    segment->endPoint = to;
}

// 0x822D0110. Joins each point to the next, the last to the first on a closed path, and links the segments.
void WorldPath_BuildSegments(WorldPath* path)
{
    WorldPathPoint** const points = InlineArray_Begin<WorldPathPoint*>(path->points);
    WorldPathPoint** it = points + 1;
    for (; it < InlineArray_End<WorldPathPoint*>(path->points); ++it)
        WorldPath_AddSegment(path, it[-1], it[0]);
    if (path->isLoop)
        WorldPath_AddSegment(path, it[-1], points[0]);

    WorldPathSegment** const segments = InlineArray_Begin<WorldPathSegment*>(path->segments);
    WorldPathSegment** const end = InlineArray_End<WorldPathSegment*>(path->segments);
    for (WorldPathSegment** segment = segments + 1; segment < end; ++segment)
    {
        segment[0]->previous = segment[-1];
        segment[-1]->next = segment[0];
    }
    WorldPathSegment* const last = end[-1];
    if (path->isLoop)
    {
        last->next = segments[0];
        segments[0]->previous = last;
    }
    else
    {
        last->next = nullptr;
        segments[0]->previous = nullptr;
    }
}

// 0x822D0B90. The spline lengths through the points' innerPoint and outerPoint, summed over steps of 0.05.
void WorldPathSegment_MeasureSplineLengths(WorldPathSegment* segment)
{
    constexpr float kStep = 0.05f; // flt_82108A2C
    const WorldPathPoint* const from = segment->startPoint;
    const WorldPathPoint* const to = segment->endPoint;
    const WorldPathPoint* const before = segment->previous ? segment->previous->startPoint : from;
    const WorldPathPoint* const after = segment->next ? segment->next->endPoint : to;
    segment->innerLength = 0.0f;
    segment->outerLength = 0.0f;
    Vec4 lastMiddle = from->innerPoint;
    Vec4 lastOuter = from->outerPoint;
    float t = kStep;
    do
    {
        const Vec4 middle = Vec4_CatmullRom(before->innerPoint, from->innerPoint, to->innerPoint, after->innerPoint, t);
        const Vec4 outer = Vec4_CatmullRom(before->outerPoint, from->outerPoint, to->outerPoint, after->outerPoint, t);
        t += kStep;
        segment->innerLength += Length3(Sub(middle, lastMiddle));
        segment->outerLength += Length3(Sub(outer, lastOuter));
        lastMiddle = middle;
        lastOuter = outer;
    } while (t <= 1.0f);
}

// 0x822D01F0. Each segment's length, planes, spline lengths, direction and halfway yaw; the path's total length.
void WorldPath_MeasureSegments(WorldPath* path)
{
    WorldPathSegment** const segments = InlineArray_Begin<WorldPathSegment*>(path->segments);
    WorldPathSegment** const end = InlineArray_End<WorldPathSegment*>(path->segments);
    float length = 0.0f;
    float lastYaw = 0.0f;
    WorldPathSegment* const first = segments[0];
    if (!first->previous)
    {
        first->direction = Vec3_Normalize(Sub(first->endPoint->innerPoint, first->startPoint->innerPoint));
        Vector3_ToYaw(&lastYaw, first->direction);
    }
    for (WorldPathSegment** it = segments; it < end; ++it)
    {
        WorldPathSegment* const segment = *it;
        segment->length = Length3(Sub(segment->startPoint->position, segment->endPoint->position));
        segment->startDistance = length;
        segment->BuildPlanes();
        WorldPathSegment_MeasureSplineLengths(segment);
        segment->direction = Vec3_Normalize(Sub(segment->endPoint->innerPoint, segment->startPoint->innerPoint));
        float yaw;
        Vector3_ToYaw(&yaw, segment->direction);
        segment->yaw = HalfwayYaw(lastYaw, yaw);
        lastYaw = yaw;
        length += segment->length;
    }
    if (first->previous)
    {
        float yaw;
        Vector3_ToYaw(&yaw, first->direction);
        first->yaw = HalfwayYaw(lastYaw, yaw);
    }
    path->length = length;
}

// 0x82545CE0. A point for each type 22 element from the start on, until the chain ends or comes back to the start.
bool WorldPath_AddCheckpointPoints(WorldPath* path, GameWorld* world, uint32_t mask, uint16_t start)
{
    constexpr float kPi = 3.14159274f; // flt_82109804
    constexpr float kInset = 4.0f;     // flt_821089D8
    const LevelElementLists* const lists = world->elementLists;
    Vec4 previous{};
    for (uint16_t id = start; id;)
    {
        const auto* const element = static_cast<const LevelElementCheckpoint*>(LevelElements_FindById(lists, id));
        if (id == start)
            previous = Position(element);
        const uint16_t nextId = LevelElements_FindNextCheckpoint(lists, id, mask);
        const Vec4 next = Position(nextId ? LevelElements_FindById(lists, nextId) : element);

        // The Xbox leaves the slot unset for a type of 3 or more; here those get a point of type 0.
        auto** const slot = static_cast<WorldPathPoint**>(InlineArray_Push(&path->points));
        WorldPathPoint* const point = MemNew<WorldPathPoint>();
        *slot = point;
        if (element->pathPointType < 3)
        {
            point->type = element->pathPointType;
            point->speedLimit = 0.0f;
        }
        point->position = Position(element);
        point->angles[0] = -element->anglesAndScale[0];
        point->angles[1] = element->anglesAndScale[1] + kPi;
        point->angles[2] = element->anglesAndScale[2];
        point->halfHeight = element->halfHeight;
        point->halfWidth = element->halfWidth;
        point->speedLimit = element->speedLimit;
        point->usesAngles = element->usesAngles;

        const Vec4 unitX{kVecUnitX.x, kVecUnitX.y, kVecUnitX.z, kVecUnitX.w};
        const Vec4 facing = Vector3_RotateByEulerXYZ(element->anglesAndScale, unitX);
        point->backEdge = AddScaled(point->position, facing, -element->halfWidth);
        point->frontEdge = AddScaled(point->position, facing, element->halfWidth);
        point->sideDirection = Vec3_Normalize(Sub(point->frontEdge, point->position));
        const float room = element->halfWidth - kInset;
        point->innerPoint = AddScaled(point->position, point->sideDirection, element->innerOffset * room);
        point->outerPoint = AddScaled(point->position, point->sideDirection, element->outerOffset * room);
        const Vec4 direction = Vec3_Normalize(Sub(next, previous));
        point->planeDistance = Dot3(point->position, direction);
        point->reverseDirection = Vec4{-direction.x, -direction.y, -direction.z, -direction.w};
        point->direction = direction;
        previous = Position(element);

        id = nextId;
        if (id == start)
        {
            path->isLoop = 1;
            break;
        }
    }
    return true;
}

// 0x82549610. Whether the element's chain goes on and no group of its mask leads into its group.
bool LevelElements_IsPathStartCheckpoint(const LevelElementLists* lists, uint16_t id)
{
    const auto* const element = static_cast<const LevelElementCheckpoint*>(LevelElements_FindById(lists, id));
    const uint32_t mask = element->gameRef;
    uint16_t other = LevelElements_FindIdByType(lists, kElementCheckpoint, true, mask, false);
    if (!LevelElements_FindNextCheckpoint(lists, id, mask))
        return false;
    for (; other; other = LevelElements_FindNextIdByType(lists, other, kElementCheckpoint, true, mask))
    {
        if (static_cast<const LevelElementCheckpoint*>(LevelElements_FindById(lists, other))->nextGroup == element->group)
            return false;
    }
    return true;
}

// 0x82384DB8. A path for each group of type 22 elements in the mask, numbered from 1 while one is found.
// A rejected group leaves its new path empty on the world's list; the last one made is freed.
void World_CreateCheckpointPaths(GameWorld* world, uint32_t groups)
{
    WorldPath* path;
    int32_t group = 0;
    do
    {
        for (;;)
        {
            ++group;
            path = WorldPath_Create(world);
            const LevelElementLists* const lists = world->elementLists;
            const uint16_t id = LevelElements_FindFirstCheckpoint(lists, groups, group);
            if (!id || !LevelElements_IsPathStartCheckpoint(lists, id) || !WorldPath_AddCheckpointPoints(path, world, groups, id))
                break;
            WorldPath_BuildSegments(path);
            WorldPath_MeasureSegments(path);
            path->groupMask = groups;
            path->group = group;
        }
    } while (LevelElements_FindFirstCheckpoint(world->elementLists, groups, group));
    WorldPath_Destroy(path);
}

namespace
{
constexpr float kBelowPath = -5.0f; // flt_82D8F52C

// A point's spot across the path: its innerPoint moved toward its outerPoint by the blend.
Vec4 Across(const WorldPathPoint* point, float blend)
{
    return AddScaled(point->innerPoint, Sub(point->outerPoint, point->innerPoint), blend);
}

// How far the position is past the plane through the point across the path.
float PastPoint(const WorldPathPoint* point, const Vec4& position)
{
    return Dot3(point->direction, position) - point->planeDistance;
}

WorldPathSegment* FirstSegment(const WorldPath* path)
{
    return *InlineArray_Begin<WorldPathSegment*>(path->segments);
}

WorldPathSegment* LastSegment(const WorldPath* path)
{
    return InlineArray_End<WorldPathSegment*>(path->segments)[-1];
}

// The point the given distance along the segment, from its first point.
Vec4 AlongSegment(const WorldPathSegment* segment, float distance)
{
    return AddScaled(segment->startPoint->position, segment->direction, distance);
}
} // namespace

// 0x822CFC98. Steps the blocks, then ranks the counted ones from the furthest along.
void WorldPath_Step(WorldPath* path)
{
    WorldPath_StepFollowers(path);
    if (!path->followerCount)
        return;
    WorldPathFollower** const begin = InlineArray_Begin<WorldPathFollower*>(path->followers);
    WorldPathFollower** const end = InlineArray_End<WorldPathFollower*>(path->followers);
    int32_t counted = 0;
    for (WorldPathFollower** it = begin; it < end; ++it)
    {
        if ((*it)->isRanked)
        {
            ++counted;
            (*it)->rank = 0;
        }
    }
    for (int32_t rank = 1; rank <= counted; ++rank)
    {
        WorldPathFollower* best = nullptr;
        float furthest = -3.4028235e38f;
        for (WorldPathFollower** it = begin; it < end; ++it)
        {
            WorldPathFollower* const block = *it;
            if (block->isRanked && !block->rank && block->distance > furthest)
            {
                furthest = block->distance;
                best = block;
            }
        }
        if (best)
            best->rank = rank;
    }
}

// 0x822D06F8. Each block follows its entity, or the entity's parent, and moves its point ahead.
void WorldPath_StepFollowers(WorldPath* path)
{
    for (WorldPathFollower** it = InlineArray_Begin<WorldPathFollower*>(path->followers);
         it < InlineArray_End<WorldPathFollower*>(path->followers); ++it)
    {
        WorldPathFollower* const block = *it;
        Entity* entity = Entity_GetParent(block->entity);
        if (!entity)
            entity = block->entity;
        const Vec4 position = entity->position;
        WorldPathFollower_UpdateProgress(path, block, position);
        if (!block->aimsByDistance)
        {
            const float distance = entity->frameTime * Dot3(entity->velocity, block->segment->direction);
            WorldPathFollower_AdvanceAimPoint(path, block, distance, block->aimDistance, position);
        }
        else
        {
            const WorldPathSegment* const segment = block->segment;
            SplinePath_GetPointAtDistance(block->segment, 0, &block->aimPoint, &block->aimSegment, block->aimDistance, block->levelPathBlend,
                                          AlongSegment(segment, block->segmentFraction * segment->length));
            block->aimFraction = block->aimSegment->GetFractionAt(block->aimPoint);
        }
    }
}

// 0x821E3F30
void SplinePath_GetPointAtDistance(WorldPathSegment* segment, int32_t smooth, Vec4* out, WorldPathSegment** outSegment,
                                   float distance, float blend, const Vec4& point)
{
    float length = segment->length;
    float left = length - segment->GetFractionAt(point) * length;
    while (left < distance)
    {
        if (!segment->next)
        {
            *out = Across(segment->endPoint, blend);
            if (outSegment)
                *outSegment = segment;
            return;
        }
        segment = segment->next;
        length = segment->length;
        left += length;
    }
    const float t = (length + distance - left) / length;
    const Vec4 from = Across(segment->startPoint, blend);
    const Vec4 to = Across(segment->endPoint, blend);
    if (smooth)
    {
        const WorldPathPoint* const before = segment->previous ? segment->previous->startPoint : segment->startPoint;
        const WorldPathPoint* const after = segment->next ? segment->next->endPoint : segment->endPoint;
        *out = Vec4_CatmullRom(Across(before, blend), from, to, Across(after, blend), t);
    }
    else
    {
        *out = AddScaled(from, Sub(to, from), t);
    }
    if (outSegment)
        *outSegment = segment;
}

// 0x82235F88. Until it crosses the first point a block only measures how far it has to go.
void WorldPathFollower_UpdateProgress(WorldPath* path, WorldPathFollower* block, const Vec4& position)
{
    WorldPathSegment* const first = FirstSegment(path);
    if (block->hasStarted)
    {
        if (block->segment == first && !block->lapCount && !(PastPoint(first->startPoint, position) > 0.0f))
        {
            block->distance = 0.0f;
            block->hasStarted = 0;
        }
        WorldPathFollower_CountLap(block, path, position);
        block->isOnPath = WorldPath_UpdateCurrentSegment(path, &block->segment, Entity_IsLocalHumanPlayer(block->entity), position);
        if (block->isOnPath)
            block->lastFoundSegment = block->segment;
    }
    else
    {
        block->aimHeight = block->segment->endPoint->position.y;
        block->distance = -Length3(Sub(position, first->startPoint->position));
        if (PastPoint(first->startPoint, position) <= 0.0f)
            return;
        block->hasStarted = 1;
        block->segment = first;
    }
    WorldPathSegment* const segment = block->segment;
    const float t = segment->GetFractionAt(position);
    block->segmentFraction = t;
    block->distance = static_cast<float>(block->lapCount) * path->length + segment->length * t + segment->startDistance;
    block->aimHeight = block->aimSegment->GetHeightAt(block->aimFraction);
    if (block->keepsLevelWithPlayers)
        block->levelPathBlend = WorldPathFollower_GetLevelPathBlend(path, block);
    if (!(block->distance >= 0.0f))
        block->distance = 0.0f;
}

// 0x821D8730. Counts a lap as the last segment's end is crossed; past the target the block finishes once close.
void WorldPathFollower_CountLap(WorldPathFollower* block, WorldPath* path, const Vec4& position)
{
    const WorldPathSegment* const segment = block->segment;
    const WorldPathPoint* const end = segment->endPoint;
    if (block->hasStarted && segment == LastSegment(path))
        block->lapCount += PastPoint(end, position) > 0.0f ? 1 : 0;
    if (!((path->lapCount && block->lapCount >= path->lapCount) || (!path->isLoop && block->lapCount)))
        return;
    if (!(Length3(Sub(position, end->position)) >= end->halfWidth + 1.0f))
        block->hasFinished = 1;
    else
        --block->lapCount;
}

// 0x822D0820. Finds the segment the position is on near the current one; under it by too much doesn't count.
int32_t WorldPath_UpdateCurrentSegment(WorldPath* path, WorldPathSegment** segment, int32_t widen,
                                        const Vec4& position)
{
    WorldPathSegment* found = WorldPath_FindSegmentNear(path, *segment, 9, position);
    if (!found && widen)
        found = WorldPath_FindSegmentNear(path, *segment, 0, position);
    if (!found)
    {
        WorldPathSegment* const current = *segment;
        if (PastPoint(current->endPoint, position) > 0.0f && current->next)
            *segment = current->next;
        return 0;
    }
    if (found->kind || !(position.y - found->GetHeightAt(found->GetFractionAt(position)) < kBelowPath))
    {
        *segment = found;
        return 1;
    }
    return 0;
}

// 0x822D05E8. The segment, or the nearest of the steps around it (all the path's for 0), the position is on.
WorldPathSegment* WorldPath_FindSegmentNear(const WorldPath* path, WorldPathSegment* segment, int32_t steps,
                                   const Vec4& position)
{
    if (segment->ContainsPoint(position, 0.0f))
        return segment;
    WorldPathSegment* next = segment->next;
    WorldPathSegment* previous = segment->previous;
    if (!steps)
        steps = path->segments.count;
    const int32_t half = steps >> 1;
    for (int32_t i = 0; i < half; ++i)
    {
        if (next)
        {
            if (next->ContainsPoint(position, 0.0f))
                return next;
            next = next->next;
        }
        if (previous)
        {
            if (previous->ContainsPoint(position, 0.0f))
                return previous;
            previous = previous->previous;
        }
    }
    return nullptr;
}

// 0x822CFDB0. The blend across the path that keeps the block level with the others, by how far ahead it is.
float WorldPathFollower_GetLevelPathBlend(const WorldPath* path, const WorldPathFollower* block)
{
    if (path->followerCount < 2)
        return 0.5f;
    float sum = 0.0f;
    int32_t count = 0;
    for (WorldPathFollower** it = InlineArray_Begin<WorldPathFollower*>(path->followers);
         it < InlineArray_End<WorldPathFollower*>(path->followers); ++it)
    {
        if (Entity_IsLocalHumanPlayer((*it)->entity))
        {
            ++count;
            sum += block->distance - (*it)->distance;
        }
    }
    if (!count)
        return 0.5f;
    const float low = -block->levelRange - block->behindRange;
    const float high = block->aheadRange + block->levelRange;
    float ahead = sum / static_cast<float>(count);
    ahead = ahead - low >= 0.0f ? ahead : low;
    ahead = ahead - high >= 0.0f ? high : ahead;
    if (block->levelBlend < 0.5f)
    {
        if (ahead >= 0.0f)
            return Math_Remap(ahead, block->levelRange, block->levelRange + block->aheadRange, 0.5f, 1.0f);
        return Math_Remap(ahead, low, -block->levelRange, 0.5f - block->levelBlend, 0.5f);
    }
    if (ahead >= 0.0f)
        return Math_Remap(ahead, block->levelRange, block->levelRange + block->aheadRange, 0.5f, (1.0f - block->levelBlend) + 0.5f);
    return Math_Remap(ahead, low, -block->levelRange, 0.0f, 0.5f);
}

// 0x821E41F0. Moves the block's point ahead by the distance along the spline, onto later segments as it runs out.
void WorldPathFollower_AdvanceAimPoint(WorldPath* path, WorldPathFollower* block, float distance, float lead,
                                     const Vec4& position)
{
    for (;;)
    {
        WorldPathSegment* const segment = block->aimSegment;
        const WorldPathPoint* const before = segment->previous ? segment->previous->startPoint : segment->startPoint;
        const WorldPathPoint* const after = segment->next ? segment->next->endPoint : segment->endPoint;
        const float blend = block->pathBlend;
        const Vec4 p0 = Across(before, blend);
        const Vec4 p1 = Across(segment->startPoint, blend);
        const Vec4 p2 = Across(segment->endPoint, blend);
        const Vec4 p3 = Across(after, blend);
        if (lead != 0.0f)
            distance = (lead - block->segment->GetDistanceBetween(position, block->aimPoint)) + distance;
        if (distance <= 0.0f)
            break;
        const float length = (1.0f - blend) * segment->innerLength + segment->outerLength * blend;
        float step = distance / length;
        float t = step + block->aimFraction;
        if (t <= 1.0f)
        {
            const Vec4 ahead = Vec4_CatmullRom(p0, p1, p2, p3, t);
            const float moved = block->aimSegment->GetDistanceBetween(block->aimPoint, ahead);
            if (!(moved <= 0.0f))
                step = step / moved * distance;
            t = step + block->aimFraction;
            if (!(t > 1.0f))
            {
                block->aimFraction = t;
                block->aimPoint = Vec4_CatmullRom(p0, p1, p2, p3, t);
                WorldPathSegment* const on = block->aimSegment;
                block->aimPointOnSegment = AlongSegment(on, on->GetFractionAt(block->aimPoint) * on->length);
                break;
            }
        }
        const float moved = block->segment->GetDistanceBetween(block->aimPoint, p2);
        block->aimPoint = p2;
        block->aimPointOnSegment = block->aimSegment->endPoint->position;
        if (!segment->next)
            return;
        block->aimFraction = 0.0f;
        distance -= moved;
        block->aimSegment = segment->next;
        lead = 0.0f;
    }
    WorldPathFollower_KeepAimPointAhead(path, block, position);
}

// 0x821E40F8. Pulls the point back to half its lead ahead of the block once the block catches up with it.
void WorldPathFollower_KeepAimPointAhead(const WorldPath* path, WorldPathFollower* block, const Vec4& position)
{
    WorldPathSegment* const segment = block->aimSegment;
    float along = static_cast<float>(block->lapCount) * path->length + segment->startDistance +
                  segment->GetFractionAt(block->aimPointOnSegment) * segment->length;
    WorldPathSegment* const first = FirstSegment(path);
    if (segment == first && block->segment != first)
        along += path->length;
    const float half = block->aimDistance * 0.5f;
    if (block->distance + half > along)
        WorldPathFollower_PlaceAimPointAhead(block, half, position);
}

// 0x82273708. Puts the point the distance ahead of the position along the path, straight between the points.
void WorldPathFollower_PlaceAimPointAhead(WorldPathFollower* block, float distance, const Vec4& position)
{
    WorldPathSegment* segment = block->segment;
    float length = segment->length;
    float left = length - segment->GetFractionAt(position) * length;
    while (!(left >= distance))
    {
        if (!segment->next)
        {
            block->aimSegment = segment;
            block->aimPoint = Across(segment->endPoint, block->pathBlend);
            block->aimFraction = 1.0f;
            return;
        }
        segment = segment->next;
        length = segment->length;
        left += length;
    }
    block->aimSegment = segment;
    const float t = (length + distance - left) / length;
    const Vec4 from = Across(segment->startPoint, block->pathBlend);
    block->aimPoint = AddScaled(from, Sub(Across(segment->endPoint, block->pathBlend), from), t);
    block->aimFraction = t;
}
