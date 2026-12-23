#include "game/state_ledge.h"

#include <cmath>

#include "core/array.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/avatar_queries.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/script_conditions.h"
#include "game/state_common.h"
#include "game/world_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};
constexpr float kFloorNormal = 0.9f;        // a normal's y from here on is a top to stand on
constexpr float kWallNormal = 0.10000002f;  // and down to here a side to hang against
constexpr float kSamePoint = 0.01f;
constexpr uint32_t kMask = 4;

// HavokShape_Type.
constexpr int32_t kShapeConvexVertices = 7;
constexpr int32_t kShapeTree = 11;
constexpr int32_t kShapeConvexTranslate = 12;
constexpr int32_t kShapeConvexTransform = 13;
constexpr int32_t kShapeMesh = 15;

// CastHit::shapeKind.
constexpr int32_t kHitTriangle = 0;
constexpr int32_t kHitPoint = 5;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}
Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}
Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}
float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
float DistanceSquared(const Vec4& a, const Vec4& b)
{
    const Vec4 between = Sub(a, b);
    return Dot3(between, between);
}
bool SamePoint(const Vec4& a, const Vec4& b)
{
    return std::fabs(a.x - b.x) <= kSamePoint && std::fabs(a.y - b.y) <= kSamePoint &&
           std::fabs(a.z - b.z) <= kSamePoint;
}
Vec4 TriangleNormal(const Vec4* corners)
{
    return Vec3_Normalize(Vec3_Cross(Sub(corners[1], corners[0]), Sub(corners[2], corners[0])));
}

// The body's size as its entity scales it.
float Height(const EntityAC8* body)
{
    return body->entity->modelScale * body->entity->scaleY * body->height;
}
float Radius(const EntityAC8* body)
{
    return body->entity->modelScale * body->entity->scaleZ * body->radius;
}

const CastHit* HitsBegin(const Array* hits)
{
    return reinterpret_cast<const CastHit*>(hits->begin);
}
const CastHit* HitsEnd(const Array* hits)
{
    return reinterpret_cast<const CastHit*>(hits->end);
}

// A query entry of the world's, given back at the end.
class Query
{
public:
    explicit Query(GameWorld* world) : entry(Common_util_8223A330(world->queries)) {}
    ~Query()
    {
        entry->ignored.count = 0;
        entry->ignored.end = entry->ignored.data;
        entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    void Skip(void* object) { *static_cast<void**>(InlineArray_Push(&entry->ignored)) = object; }

    WorldQuery* entry;
};

// The entity's list of edges at the field, emptied; made the first time.
Array** ResetEdges(void** field)
{
    auto** const edges = reinterpret_cast<Array**>(field);
    if (*edges)
        (*edges)->end = (*edges)->begin;
    else
        *edges = Array_Create(sizeof(LedgeEdge), 16);
    return edges;
}

LedgeEdge* PushEdge(Array** edges, void* body, const Vec4& start, const Vec4& end)
{
    auto* const edge = static_cast<LedgeEdge*>(Array_Push(edges));
    edge->body = body;
    edge->start = start;
    edge->end = end;
    return edge;
}

// The edges round the convex shape a hit is on, those of its tops judged against the rest.
void AddShapeEdges(const CastHit& hit, const Vec4* point, const Vec4* direction, float radius,
                   Array** edges)
{
    void* const body = hit.body;
    Matrix44 local = *Matrix4_GetIdentity();
    alignas(16) uint8_t buffer[512];
    const void* shape = HavokEntity_Shape(body);
    const int32_t type = HavokShape_Type(shape);
    if (type == kShapeTree || type == kShapeMesh)
    {
        shape = HavokShapeContainer_ChildShape(HavokShape_Container(shape), static_cast<uint32_t>(hit.shapeKey), buffer);
        const int32_t child = HavokShape_Type(shape);
        if (type == kShapeMesh && child == kShapeConvexTranslate)
        {
            local.r[3] = HavokConvexTranslateShape_Translation(shape);
            shape = HavokConvexTransformShape_Child(shape);
        }
        else if (type == kShapeMesh && child == kShapeConvexTransform)
        {
            local = HavokConvexTransformShape_Transform(shape);
            shape = HavokConvexTransformShape_Child(shape);
        }
    }
    HavokConvexConnectivity faces;
    if (HavokShape_Type(shape) != kShapeConvexVertices || !HavokConvexVerticesShape_Connectivity(shape, &faces))
        return;

    const Matrix44 bodyTransform = HavokRigidBody_Transform(body);
    Matrix44 transform;
    hkTransform_setMul(&transform, &bodyTransform, &local);
    const Vec4* const planes = HavokConvexVerticesShape_Planes(shape);
    Vec4 localPoint;
    hkVector4_setTransformedInversePos(&localPoint, &transform, point);

    std::vector<LedgeEdge> found;
    const uint16_t* indices = faces.faceVertices;
    for (int32_t face = 0; face < faces.faceCount; ++face)
    {
        const int32_t count = faces.faceVertexCounts[face];
        const Vec4 first = HavokConvexVerticesShape_Vertex(shape, indices[0]);
        Vec4 previous = first;
        for (int32_t i = 1; i < count; ++i)
        {
            const Vec4 vertex = HavokConvexVerticesShape_Vertex(shape, indices[i]);
            Common_util_helper_8253F4E0(body, &transform, &localPoint, radius, &previous, &vertex, &planes[face],
                                        &found);
            previous = vertex;
        }
        Common_util_helper_8253F4E0(body, &transform, &localPoint, radius, &previous, &first, &planes[face], &found);
        indices += count;
    }
    for (const LedgeEdge& edge : found)
    {
        if (edge.normal.y >= kFloorNormal)
            Common_util_helper_8253F690(nullptr, &found, body, point, direction, &edge.start, &edge.end, edges,
                                        nullptr);
    }
}
} // namespace

// 0x8253E720
bool Common_util_helper_8253E720(Entity* entity, void** ledge, Vec4* a, Vec4* b, Vec4* c)
{
    const EntityAC8* const body = entity->body;
    if (body->abilityDelays[1] > 0.0f ||
        (!Common_util_82206CB0(entity) && !actor_state::Flag(body, kActorBodyFlagIsJumping)))
        return false;
    const CastHit& ground = body->contacts[0];
    if (ground.isHit && body->entity->position.y - ground.position.y < Height(body) * 1.2f)
        return false;

    Vec4 point = entity->position;
    point.y += Height(body) * 0.25f;
    const float reach = Radius(body) * 1.75f;
    Vec4 place;
    Vec4 normal;
    if (!Common_util_helper_8253E960(entity, point, reach, ledge, &place, &normal, a, b, c))
        return false;
    float height;
    LevelWater* const water = entity->world->water;
    if (water && Common_util_8221D328(water, &place.x, &height, nullptr, 0) && height > place.y)
        return false;
    if (Common_util_helper_8253ED18(entity, &point, Radius(body), &place, &normal))
        return true;
    return Common_util_helper_8253E960(entity, point, reach, ledge, &place, &normal, a, b, c) &&
           Common_util_helper_8253ED18(entity, &point, Radius(body), &place, &normal);
}

// 0x8253E960
bool Common_util_helper_8253E960(Entity* entity, const Vec4& point, float radius, void** ledge, Vec4* place,
                                 Vec4* normal, Vec4* a, Vec4* b, Vec4* c)
{
    constexpr uint32_t kLayers = 0x9E;
    constexpr uint32_t kExclude = 0x20000;
    const EntityAC8* const body = entity->body;
    Array* hits = nullptr;
    {
        const Query query(entity->world);
        query.entry->collisionLayers = kLayers;
        if (WorldHook7_util_82241D38(query.entry, &point, radius, kMask, kExclude, 0))
            hits = Common_util_helper_82394D20(query.entry);
    }
    if (!hits)
        return false;

    const Vec4 direction = Common_util_helper_8253EE28(hits, point);
    Array** const edges = ResetEdges(&entity->ledgeEdges);
    Array** const rejected = ResetEdges(&entity->rejectedEdges);
    Common_util_helper_8253EED0(entity, hits, &point, &direction, radius, edges, rejected);
    Common_util_helper_8253F970(*edges, *rejected);

    const LedgeEdge* nearest = nullptr;
    const auto* const end = reinterpret_cast<const LedgeEdge*>((*edges)->end);
    for (const auto* it = reinterpret_cast<const LedgeEdge*>((*edges)->begin); it < end; ++it)
    {
        if (!nearest || DistanceSquared(nearest->nearestPoint, point) > DistanceSquared(it->nearestPoint, point))
            nearest = it;
    }
    const bool found = nearest && Common_util_helper_8253FCE8(entity, body, nearest->nearestPoint, nearest->normal);
    if (found)
    {
        *ledge = nearest->body;
        *place = nearest->nearestPoint;
        *normal = nearest->normal;
        const Matrix44 transform = HavokRigidBody_Transform(nearest->body);
        Matrix44 inverse;
        hkTransform_setInverse(&inverse, &transform);
        hkVector4_setTransformedPos(a, &inverse, &nearest->nearestPoint);
        *b = Vec3_Normalize(Vec3_TransformNormal(nearest->normal, inverse));
        *c = Vec3_Normalize(Vec3_TransformNormal(Sub(nearest->end, nearest->start), inverse));
    }
    Mem_Free(hits);
    return found;
}

// 0x8253ED18
bool Common_util_helper_8253ED18(Entity* entity, Vec4* point, float radius, const Vec4* place, const Vec4* normal)
{
    constexpr float kClearance = 0.08f;
    const Vec4 from = Add(Scale(*normal, kClearance), *point);
    Vec4 to = Add(Scale(*normal, radius + kClearance), *place);
    to.y -= radius;
    Query query(entity->world);
    query.Skip(entity);
    if (Common_util_82394E98(query.entry, &from, &to, radius * 0.95f, kMask, 0, 0, 0) != 1)
        return true;
    *point = to;
    return false;
}

// 0x8253EE28
Vec4 Common_util_helper_8253EE28(const Array* hits, const Vec4& point)
{
    // The Xbox measures the best one from the hit it's compared with, not from the point.
    const CastHit* const first = HitsBegin(hits);
    Vec4 best = first->position;
    for (const CastHit* hit = first + 1; hit < HitsEnd(hits); ++hit)
    {
        if (DistanceSquared(hit->position, point) < DistanceSquared(hit->position, best))
            best = hit->position;
    }
    return Vec3_Normalize(Sub(best, point));
}

// 0x8253EED0
void Common_util_helper_8253EED0(const Entity* entity, const Array* hits, const Vec4* point, const Vec4* direction,
                                 float radius, Array** edges, Array** rejected)
{
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    for (const CastHit* hit = HitsBegin(hits); hit < HitsEnd(hits); ++hit)
    {
        void* const body = hit->body;
        if (!body)
            continue;
        if (g_isOnline)
        {
            const uint8_t motion = HavokEntity_MotionType(body);
            if (motion != kMotionKeyframed && motion != kMotionFixed)
                continue;
        }
        if (hit->shapeKind == kHitPoint && body != entity->carriedBody)
            AddShapeEdges(*hit, point, direction, radius, edges);
        if (hit->shapeKind != kHitTriangle)
            continue;

        const Vec4* const corners = hit->shapePoints;
        const float y = TriangleNormal(corners).y;
        for (int i = 0; i < 3; ++i)
        {
            const Vec4& start = corners[i];
            const Vec4& end = corners[(i + 1) % 3];
            if (y >= kFloorNormal)
                Common_util_helper_8253F690(hits, nullptr, body, point, direction, &start, &end, edges, rejected);
            else if (std::fabs(y) > kWallNormal)
                PushEdge(rejected, body, start, end);
        }
    }
}

// 0x8253F4E0
bool Common_util_helper_8253F4E0(void* body, const Matrix44* transform, const Vec4* point, float radius,
                                 const Vec4* start, const Vec4* end, const Vec4* plane, std::vector<LedgeEdge>* edges)
{
    constexpr Vec4 kStill{0.0f, 0.0f, 0.0f, 0.0f};
    const Vec4 delta = Sub(*end, *start);
    float t;
    if (!Math_IntersectRaySphere(start, &delta, point, radius, &kStill, 1.0f, &t))
        return false;
    LedgeEdge edge{};
    edge.body = body;
    hkVector4_setTransformedPos(&edge.start, transform, start);
    hkVector4_setTransformedPos(&edge.end, transform, end);
    edge.normal = Vec3_Normalize(Vec3_TransformNormal(*plane, *transform));
    edges->push_back(edge);
    return true;
}

// 0x8253F690
void Common_util_helper_8253F690(const Array* hits, const std::vector<LedgeEdge>* shapeEdges, void* body,
                                 const Vec4* point, const Vec4* direction, const Vec4* start, const Vec4* end,
                                 Array** edges, Array** rejected)
{
    constexpr float kFacing = -0.6f;
    const Vec4 along = Sub(*end, *start);
    const Vec4 normal = Vec3_Normalize(Vec3_Cross(along, kUp));
    const float facing = Dot3(*direction, normal);
    const float distance = Dot3(normal, *start) - Dot3(normal, *point);
    if (!(facing < 0.0f) || distance > 0.0f)
    {
        if (rejected)
            PushEdge(rejected, body, *start, *end);
        return;
    }
    if (facing > kFacing)
        return;
    if (!(hits ? Common_util_helper_8253FA78(hits, direction, start, end)
               : Common_util_helper_8253FBF0(shapeEdges, direction, start, end)))
        return;

    LedgeEdge* const edge = PushEdge(edges, body, *start, *end);
    edge->normal = normal;
    const Vec4 at = Add(Scale(*direction, distance / facing), *point);
    const float reached = Dot3(Vec3_Normalize(along), Sub(at, *start));
    if (reached < 0.0f)
        edge->nearestPoint = *start;
    else if (reached > actor_state::Length3(along))
        edge->nearestPoint = *end;
    else
        edge->nearestPoint = at;
    const float length = actor_state::LengthXZ(along);
    const float share = length > 0.0f ? actor_state::LengthXZ(Sub(*start, edge->nearestPoint)) / length : 0.0f;
    edge->nearestPoint.y = (end->y - start->y) * share + start->y;
}

// 0x8253F970
void Common_util_helper_8253F970(Array* edges, const Array* rejected)
{
    const auto* const rejectedEnd = reinterpret_cast<const LedgeEdge*>(rejected->end);
    auto* edge = reinterpret_cast<LedgeEdge*>(edges->begin);
    while (edge < reinterpret_cast<LedgeEdge*>(edges->end))
    {
        bool ruledOut = false;
        for (const auto* it = reinterpret_cast<const LedgeEdge*>(rejected->begin); it < rejectedEnd && !ruledOut; ++it)
        {
            ruledOut = (SamePoint(it->start, edge->start) && SamePoint(it->end, edge->end)) ||
                       (SamePoint(it->start, edge->end) && SamePoint(it->end, edge->start));
        }
        if (!ruledOut)
        {
            ++edge;
            continue;
        }
        // The last one takes its place and is looked at next.
        auto* const last = reinterpret_cast<LedgeEdge*>(edges->end) - 1;
        if (edge < last)
            *edge = *last;
        edges->end -= edges->elementSize;
    }
}

// 0x8253FA78
bool Common_util_helper_8253FA78(const Array* hits, const Vec4* direction, const Vec4* start, const Vec4* end)
{
    for (const CastHit* hit = HitsBegin(hits); hit < HitsEnd(hits); ++hit)
    {
        if (hit->shapeKind != kHitTriangle)
            continue;
        const Vec4 normal = TriangleNormal(hit->shapePoints);
        if (!(std::fabs(normal.y) <= kWallNormal) || !(Dot3(normal, *direction) < 0.0f))
            continue;
        for (int i = 0; i < 3; ++i)
        {
            if (!SamePoint(*start, hit->shapePoints[i]))
                continue;
            for (int j = 0; j < 3; ++j)
            {
                if (i != j && SamePoint(*end, hit->shapePoints[j]))
                    return true;
            }
        }
    }
    return false;
}

// 0x8253FBF0
bool Common_util_helper_8253FBF0(const std::vector<LedgeEdge>* shapeEdges, const Vec4* direction, const Vec4* start,
                                 const Vec4* end)
{
    for (const LedgeEdge& edge : *shapeEdges)
    {
        if (std::fabs(edge.normal.y) > kWallNormal || Dot3(edge.normal, *direction) >= 0.0f)
            continue;
        if (SamePoint(*start, edge.start))
        {
            if (SamePoint(*end, edge.end))
                return true;
        }
        else if (SamePoint(*start, edge.end) && SamePoint(*end, edge.start))
        {
            return true;
        }
    }
    return false;
}

// 0x8253FCE8
bool Common_util_helper_8253FCE8(Entity* entity, const EntityAC8* body, const Vec4& place, const Vec4& normal)
{
    const Vec4 from = Add(Scale(normal, Radius(body)), place);
    Vec4 to = from;
    to.y -= Height(body) * 0.8f;
    Query query(entity->world);
    query.Skip(entity);
    return Common_util_82241C30(query.entry, &from, &to, kMask, 1, 1) == 0;
}

// 0x82394D20
Array* Common_util_helper_82394D20(const WorldQuery* entry)
{
    uint32_t count = 0;
    for (int32_t i = 0; i < entry->resultCount; ++i)
        count += Array_Count(entry->results[i].hits);
    Array* hits = Array_Create(sizeof(CastHit), count);
    for (int32_t i = 0; i < entry->resultCount; ++i)
    {
        const Array* const result = entry->results[i].hits;
        for (const CastHit* hit = HitsBegin(result); hit < HitsEnd(result); ++hit)
            *static_cast<CastHit*>(Array_Push(&hits)) = *hit;
    }
    return hits;
}
