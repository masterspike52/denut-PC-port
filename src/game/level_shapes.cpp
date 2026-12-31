#include "game/level_shapes.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/array.h"
#include "game/state_common.h"

namespace
{
// The PowerPC fsel: b when a >= 0, else c (also for a NaN).
float Fsel(float a, float b, float c)
{
    return a >= 0.0f ? b : c;
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float LengthXZ(const Vec4& point, const Vec4& centre)
{
    const float dx = point.x - centre.x;
    const float dz = point.z - centre.z;
    return std::sqrt(dz * dz + dx * dx);
}
} // namespace

// 0x8221C240. The Xbox calls the CRT sin and cos.
void Math_SinCos(float angle, float* sinOut, float* cosOut)
{
    *sinOut = std::sin(angle);
    *cosOut = std::cos(angle);
}

namespace
{
// Past this magnitude the Xbox's inlined sin and cos give a NaN.
constexpr float kTrigLimit = 0x1.639DEp+27f;
} // namespace

// 0x8221C130. The Xbox inlines a polynomial sin.
float Math_PolynomialSin(float angle)
{
    if (std::fabs(angle) >= kTrigLimit)
        return std::numeric_limits<float>::quiet_NaN();
    return std::sin(angle);
}

// 0x8221C298. The Xbox inlines a polynomial cos.
float Math_PolynomialCos(float angle)
{
    if (std::fabs(angle) >= kTrigLimit)
        return std::numeric_limits<float>::quiet_NaN();
    return std::cos(angle);
}

// 0x8221BFA0. Rotates v by the x, y and z angles; the Xbox adds a vector register it never sets, taken as 0.
Vec4 Vector3_RotateByEuler(const float* angles, const Vec4& v)
{
    float sa;
    float ca;
    float sb;
    float cb;
    float sc;
    float cc;
    Math_SinCos(angles[0], &sa, &ca);
    Math_SinCos(angles[1], &sb, &cb);
    Math_SinCos(angles[2], &sc, &cc);
    const Vec4 row0{sb * sa * sc + cc * cb, sc * ca, sc * cb * sa - cc * sb, 0.0f};
    const Vec4 row1{sb * sa * cc - sc * cb, cc * ca, sc * sb + cc * cb * sa, 0.0f};
    const Vec4 row2{sb * ca, -sa, cb * ca, 0.0f};
    return Vec4{v.x * row0.x + v.y * row1.x + v.z * row2.x, v.x * row0.y + v.y * row1.y + v.z * row2.y,
                v.x * row0.z + v.y * row1.z + v.z * row2.z, 0.0f};
}

// 0x82201138
Vec4 Vector3_RotateAboutY(const Vec4& v, float angle)
{
    float s;
    float c;
    Math_SinCos(angle, &s, &c);
    return Vec4{v.z * s + v.x * c, v.y, v.z * c - v.x * s, 0.0f};
}

// 0x82208AE8. Moves v the distance along the yaw angle.
Vec4 Vector3_MoveAlongYaw(const Vec4& v, float angle, float distance)
{
    float s;
    float c;
    Math_SinCos(angle, &s, &c);
    return Vec4{s * distance + v.x, v.y, c * distance + v.z, v.w};
}

// 0x82398EA8. A type past the polygon leaves out untouched.
void LevelShape_GetHalfSizes(const LevelShape* shape, Vec4* out)
{
    switch (shape->type)
    {
    case kLevelShapeCylinder:
        *out = Vec4{shape->extents[2], 0.0f, shape->extents[2], 0.0f};
        break;
    case kLevelShapeBox:
        *out = Vec4{shape->extents[0], shape->extents[1], shape->extents[2], 0.0f};
        break;
    case kLevelShapePolygon:
        *out = Vec4{shape->boundingRadius, 0.0f, shape->boundingRadius, 0.0f};
        break;
    default:
        break;
    }
}

// 0x82398C50. A box's comes from two of its turned corners, so it's only whole at quarter turns.
int32_t LevelShape_GetAabb(const LevelShape* shape, Vec4* min, Vec4* max)
{
    const Vec4& centre = shape->center;
    switch (shape->type)
    {
    case kLevelShapeCylinder:
    {
        // The Xbox leaves both w's as they were.
        const float radius = shape->extents[2];
        min->x = centre.x - radius;
        min->y = centre.y;
        min->z = centre.z - radius;
        max->x = radius + centre.x;
        max->y = shape->extents[0] + centre.y;
        max->z = radius + centre.z;
        return 1;
    }
    case kLevelShapeBox:
    {
        const Vec4 half{shape->extents[0], shape->extents[1], shape->extents[2], 0.0f};
        const Vec4 low = Vector3_RotateAboutY(Vec4{-half.x, -half.y, -half.z, 0.0f}, shape->extents[3]);
        const Vec4 high = Vector3_RotateAboutY(half, shape->extents[3]);
        const Vec4 a{low.x + centre.x, low.y + centre.y, low.z + centre.z, low.w + centre.w};
        const Vec4 b{high.x + centre.x, high.y + centre.y, high.z + centre.z, high.w + centre.w};
        *min = Vec4{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
        *max = Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
        return 1;
    }
    case kLevelShapePolygon:
    {
        const float radius = shape->boundingRadius;
        *min = Vec4{centre.x - radius, centre.y - radius, centre.z - radius, centre.w - radius};
        *max = Vec4{centre.x + radius, centre.y + radius, centre.z + radius, centre.w + radius};
        return 1;
    }
    default:
        return 0;
    }
}

// 0x8222FAE8. Writes how far outside the shape the point is when it isn't inside.
int32_t LevelShape_CylinderContainsPoint(const LevelShape* shape, const Vec4* point, float* distance)
{
    const float height = shape->extents[0];
    const float radius = shape->extents[2];
    if (shape->flags & kLevelShapeFlagXZ)
    {
        const float outside = LengthXZ(*point, shape->center) - radius;
        if (outside <= 0.0f)
            return 1;
        if (distance)
            *distance = outside;
        return 0;
    }
    if (height != 0.0f)
    {
        const float outside = LengthXZ(*point, shape->center) - radius;
        if (!(outside <= 0.0f))
        {
            if (distance)
                *distance = outside;
            return 0;
        }
        if (point->y < shape->center.y)
            return 0;
        return point->y < shape->center.y + height;
    }
    const Vec4 d = Sub(*point, shape->center);
    const float outside = std::sqrt(Dot3(d, d)) - radius;
    if (outside > 0.0f)
    {
        *distance = outside;
        return 0;
    }
    return 1;
}

// 0x823992F0. Writes how far outside the box the point is when it isn't inside.
int32_t LevelShape_BoxContainsPoint(const LevelShape* shape, const Vec4* point, float* distance)
{
    Vec4 local = Sub(*point, shape->center);
    const float yaw = shape->extents[3];
    if (yaw != 0.0f)
        local = Vector3_RotateAboutY(local, -yaw);

    const float halfX = shape->extents[0];
    const float halfZ = shape->extents[2];
    const float belowX = -halfX - local.x;
    const float aboveX = local.x - halfX;
    const float belowZ = -halfZ - local.z;
    const float aboveZ = local.z - halfZ;
    int32_t inside = 1;
    float outsideXZ = 0.0f;
    if (belowX > 0.0f || aboveX > 0.0f || belowZ > 0.0f || !(aboveZ <= 0.0f))
    {
        inside = 0;
        float x = Fsel(belowX, belowX, 0.0f);
        float z = Fsel(belowZ, belowZ, 0.0f);
        x = Fsel(aboveX - x, aboveX, x);
        z = Fsel(aboveZ - z, aboveZ, z);
        outsideXZ = std::sqrt(z * z + x * x);
    }
    if (shape->flags & kLevelShapeFlagXZ)
    {
        *distance = outsideXZ;
        return inside;
    }

    const float height = std::fabs(point->y - shape->center.y);
    float halfY = shape->extents[1];
    if (halfY == 0.0f)
        halfY = Fsel(halfX - halfZ, halfX, halfZ);
    float outsideY = 0.0f;
    bool insideY = true;
    const float aboveY = height - halfY;
    if (!(aboveY <= 0.0f))
    {
        outsideY = aboveY;
        insideY = false;
    }
    if (inside && insideY)
        return 1;
    const float x = Fsel(outsideXZ, outsideXZ, 0.0f);
    const float y = Fsel(outsideY, outsideY, 0.0f);
    *distance = std::sqrt(y * y + x * x);
    return 0;
}

// 0x82399488
int32_t LevelShape_BoxContainsPointXZ(const LevelShape* shape, const Vec4* point)
{
    Vec4 local = Sub(*point, shape->center);
    const float yaw = shape->extents[3];
    if (yaw != 0.0f)
        local = Vector3_RotateAboutY(local, -yaw);

    const float halfX = shape->extents[0];
    if (-halfX - local.x > 0.0f || local.x - halfX > 0.0f)
        return 0;
    const float halfZ = shape->extents[2];
    if (-halfZ - local.z > 0.0f)
        return 0;
    return local.z - halfZ <= 0.0f;
}

// 0x823996C0. Whether the edge from a to b crosses the ray from the point along +x.
int32_t LevelShape_PolygonEdgeCrossesRay(const LevelShapeVertex* a, const LevelShapeVertex* b, const Vec4& point,
                                         float length)
{
    const float za = a->z;
    const float zb = b->z;
    const float z = point.z;
    const bool spans = za > zb ? z >= zb && z < za : z >= za && z < zb;
    if (!spans || a->edgeSlope == 0.0f)
        return 0;
    const float x = (z - a->edgeIntercept) / a->edgeSlope;
    const float start = point.x;
    const float end = start + length;
    if (start > end)
        return x >= end && x < start;
    return x >= start && x < end;
}

// 0x823995C8. An even-odd test of the corners on the xz plane.
int32_t LevelShape_PolygonContainsPointXZ(const LevelShape* shape, const Vec4* point, bool checkRadius)
{
    if (checkRadius)
    {
        const Vec4 d = Sub(*point, shape->center);
        if (!(Dot3(d, d) <= shape->boundingRadius * shape->boundingRadius))
            return 0;
    }
    const float length = shape->boundingRadius - (point->x - shape->center.x);
    int32_t crossings = 0;
    const LevelShapeVertex* previous = nullptr;
    const LevelShapeVertex* const first = InlineArray_Begin<LevelShapeVertex>(shape->polygon);
    for (const LevelShapeVertex* vertex = first; vertex < InlineArray_End<LevelShapeVertex>(shape->polygon); ++vertex)
    {
        if (previous && LevelShape_PolygonEdgeCrossesRay(previous, vertex, *point, length))
            ++crossings;
        previous = vertex;
    }
    if (previous && LevelShape_PolygonEdgeCrossesRay(previous, first, *point, length))
        ++crossings;
    return crossings % 2 != 0;
}

// 0x82399548
int32_t LevelShape_PolygonContainsPoint(const LevelShape* shape, const Vec4* point, bool checkRadius)
{
    const int32_t inside = LevelShape_PolygonContainsPointXZ(shape, point, checkRadius);
    if (shape->flags & kLevelShapeFlagXZ)
        return inside;
    const float low = shape->lowestY;
    const float high = shape->highestY;
    const float y = point->y;
    const bool insideY = low > high ? y >= high && y < low : y >= low && y < high;
    return static_cast<int32_t>(insideY) & inside;
}

// 0x82398A58
int32_t LevelShape_ContainsPoint(const Vec4* point, const LevelShape* shape)
{
    float distance;
    switch (shape->type)
    {
    case kLevelShapeCylinder:
        return LevelShape_CylinderContainsPoint(shape, point, &distance);
    case kLevelShapeBox:
        return LevelShape_BoxContainsPoint(shape, point, &distance);
    case kLevelShapePolygon:
        return LevelShape_PolygonContainsPoint(shape, point, true);
    default:
        return 0;
    }
}

// 0x82399058
int32_t LevelShape_ContainsPointXZ(const LevelShape* shape, const Vec4* point)
{
    switch (shape->type)
    {
    case kLevelShapeCylinder:
        return !(LengthXZ(*point, shape->center) - shape->extents[2] > 0.0f);
    case kLevelShapeBox:
        return LevelShape_BoxContainsPointXZ(shape, point);
    case kLevelShapePolygon:
    {
        const Vec4 d = Sub(*point, shape->center);
        if (Dot3(d, d) > shape->boundingRadius * shape->boundingRadius)
            return 0;
        return LevelShape_PolygonContainsPointXZ(shape, point, false);
    }
    default:
        return 0;
    }
}

// 0x823987B8. A box's is as if it weren't turned; a polygon gets five tries within its radius.
int32_t LevelShape_RandomPointInside(const LevelShapes*, const LevelShape* shape, Vec4* out)
{
    constexpr float kTwoPi = 6.2831855f;
    constexpr int32_t kPolygonTries = 5;
    const auto randomAround = [shape](float radius) {
        const float distance = actor_state::Random() * radius;
        const float angle = actor_state::Random() * kTwoPi;
        return Vector3_MoveAlongYaw(shape->center, angle, distance);
    };
    const auto randomWithin = [](float half) { return (half - -half) * actor_state::Random() - half; };
    switch (shape->type)
    {
    case kLevelShapeCylinder:
        *out = randomAround(shape->extents[2]);
        return 1;
    case kLevelShapeBox:
    {
        const float z = randomWithin(shape->extents[2]);
        const float y = randomWithin(shape->extents[1]);
        const float x = randomWithin(shape->extents[0]);
        *out = Vec4{shape->center.x + x, shape->center.y + y, shape->center.z + z, shape->center.w};
        return 1;
    }
    case kLevelShapePolygon:
        for (int32_t i = 0; i < kPolygonTries; ++i)
        {
            const Vec4 point = randomAround(shape->boundingRadius);
            if (LevelShape_PolygonContainsPoint(shape, &point, false))
            {
                *out = point;
                return 1;
            }
        }
        return 0;
    default:
        return 0;
    }
}

// 0x823991A0. Appends a shape, to secondShapes when its flags have 0x100; the caller fills in the geometry.
LevelShape* LevelShapes_Add(LevelShapes* shapes, uint16_t type, uint16_t id, uint32_t flags, uint16_t elementId,
                            uint8_t cameraMode, uint8_t cameraDistanceKind, uint8_t unk1E, uint8_t unk1F, int32_t objectType,
                            int32_t unk18, uint16_t amount)
{
    constexpr uint32_t kSecondList = 0x100;
    InlineArray* list = flags && (flags & kSecondList) ? &shapes->secondShapes : &shapes->shapes;
    auto* shape = static_cast<LevelShape*>(InlineArray_Push(list));
    shape->flags = flags;
    shape->elementId = elementId;
    shape->owner = shapes;
    shape->cameraMode = cameraMode;
    shape->cameraDistanceKind = cameraDistanceKind;
    shape->unk1E = unk1E;
    shape->objectType = objectType > 1 ? objectType : 0;
    shape->type = type;
    shape->id = id;
    shape->amount = amount;
    shape->unk1F = unk1F;
    shape->unk18 = unk18;
    shapes->allFlags |= flags;
    return shape;
}

namespace
{
// Gives the corner the edge to the next one: its slope in z over x (zero when upright) and intercept.
void SetPolygonEdge(LevelShapeVertex* corner, const Vec4& next)
{
    const float dx = next.x - corner->x;
    corner->edgeSlope = dx == 0.0f ? 0.0f : (next.z - corner->z) / dx;
    corner->edgeIntercept = corner->z - corner->x * corner->edgeSlope;
}
} // namespace

// 0x82397CD0. Centres the shape on the points' mean; its radius reaches the farthest point, raised or not, and its
// height range spans the points' y with the height added on top. The sum starts from a VMX constant taken as zero.
void LevelShapes_AddPolygon(LevelShapes* shapes, uint8_t id, uint32_t flags, uint16_t elementId, Array* points, uint8_t,
                              uint8_t cameraMode, uint8_t cameraDistanceKind, float height, uint8_t unk1E, uint8_t unk1F,
                              int32_t objectType, int32_t unk18, uint16_t amount)
{
    LevelShape* const shape = LevelShapes_Add(shapes, kLevelShapePolygon, id, flags, elementId, cameraMode, cameraDistanceKind, unk1E, unk1F,
                                              objectType, unk18, amount);
    const auto* const begin = reinterpret_cast<const Vec4*>(points->begin);
    const auto* const end = reinterpret_cast<const Vec4*>(points->end);
    Vec4 sum{};
    float count = 0.0f;
    for (const Vec4* point = begin; point < end; ++point)
    {
        sum = Vec4{sum.x + point->x, sum.y + point->y, sum.z + point->z, sum.w + point->w};
        count += 1.0f;
    }
    const float scale = 1.0f / count;
    const Vec4 centre{sum.x * scale, sum.y * scale, sum.z * scale, sum.w * scale};
    shape->highestY = centre.y;
    shape->lowestY = centre.y;
    InlineArray_Init(&shape->polygon, sizeof(LevelShapeVertex), static_cast<uint32_t>(static_cast<int32_t>(count)), 0);

    float farthest = 0.0f;
    LevelShapeVertex* previous = nullptr;
    for (const Vec4* point = begin; point < end; ++point)
    {
        auto* const corner = static_cast<LevelShapeVertex*>(InlineArray_Push(&shape->polygon));
        corner->x = point->x;
        corner->y = point->y;
        corner->z = point->z;
        if (previous)
            SetPolygonEdge(previous, *point);
        previous = corner;
        const Vec4 d = Sub(*point, centre);
        farthest = std::max(farthest, Dot3(d, d));
        Vec4 raised = *point;
        raised.y += height;
        const Vec4 r = Sub(raised, centre);
        farthest = std::max(farthest, Dot3(r, r));
        if (point->y < shape->lowestY)
            shape->lowestY = point->y;
        if (point->y > shape->highestY)
            shape->highestY = point->y;
    }
    if (previous)
        SetPolygonEdge(previous, *begin);
    shape->boundingRadius = std::sqrt(farthest);
    shape->center = centre;
    shape->highestY += height;
}

// 0x82398AC8. The first shape with the id that holds the point, or null.
LevelShape* LevelShapes_FindByIdContainingPoint(const LevelShapes* shapes, const Vec4* point, int32_t id, bool xzOnly)
{
    for (LevelShape* shape = shapes->begin; shape < shapes->end; ++shape)
    {
        if (shape->id != id)
            continue;
        if (xzOnly)
        {
            if (LevelShape_ContainsPointXZ(shape, point))
                return shape;
            continue;
        }
        if (LevelShape_ContainsPoint(point, shape))
            return shape;
    }
    return nullptr;
}

// 0x82398B90. Pushes each shape with the id that holds the point onto out, an array of pointers.
void LevelShapes_CollectContainingPoint(const LevelShapes* shapes, const Vec4* point, int32_t id, InlineArray* out)
{
    for (LevelShape* shape = shapes->begin; shape < shapes->end; ++shape)
    {
        if (shape->id != id)
            continue;
        float distance = 0.0f;
        int32_t inside;
        if (shape->type == kLevelShapeCylinder)
            inside = LevelShape_CylinderContainsPoint(shape, point, &distance);
        else if (shape->type == kLevelShapeBox)
            inside = LevelShape_BoxContainsPoint(shape, point, &distance);
        else if (shape->type == kLevelShapePolygon)
            inside = LevelShape_PolygonContainsPoint(shape, point, true);
        else
            continue;
        if (inside)
            *static_cast<LevelShape**>(InlineArray_Push(out)) = shape;
    }
}

// 0x82397F88. A polygon gives no distance, so one that doesn't hold the point is as far as the shape before it.
LevelShape* LevelShapes_FindContainingOrNearest(const LevelShapes* shapes, const Vec4* point, uint32_t flags)
{
    LevelShape* best = nullptr;
    float bestDistance = std::numeric_limits<float>::max();
    float distance = 0.0f;
    for (LevelShape* shape = shapes->begin; shape < shapes->end; ++shape)
    {
        if (!(shape->flags & flags))
            continue;
        int32_t inside = 0;
        switch (shape->type)
        {
        case kLevelShapeCylinder:
            inside = LevelShape_CylinderContainsPoint(shape, point, &distance);
            break;
        case kLevelShapeBox:
            inside = LevelShape_BoxContainsPoint(shape, point, &distance);
            break;
        case kLevelShapePolygon:
            inside = LevelShape_PolygonContainsPoint(shape, point, true);
            break;
        default:
            break;
        }
        if (inside)
            return shape;
        if (!best || distance < bestDistance)
        {
            best = shape;
            bestDistance = distance;
        }
    }
    return best;
}

// 0x82206B70. The first shape with any of the flags that holds the point; objectType 0 takes any shape's.
LevelShape* LevelShapes_FindByFlagsContainingPoint(const LevelShapes* shapes, const Vec4* point, uint32_t flags, int32_t objectType)
{
    if (!(shapes->allFlags & flags))
        return nullptr;
    for (LevelShape* shape = shapes->begin; shape < shapes->end; ++shape)
    {
        if (!(shape->flags & flags))
            continue;
        if (objectType && shape->objectType && objectType != shape->objectType)
            continue;
        float distance;
        int32_t inside = 0;
        switch (shape->type)
        {
        case kLevelShapeCylinder:
            inside = LevelShape_CylinderContainsPoint(shape, point, &distance);
            break;
        case kLevelShapeBox:
            inside = LevelShape_BoxContainsPoint(shape, point, &distance);
            break;
        case kLevelShapePolygon:
            inside = LevelShape_PolygonContainsPoint(shape, point, true);
            break;
        default:
            break;
        }
        if (inside)
            return shape;
    }
    return nullptr;
}

// 0x82398070. Of the flag 0x100 shapes big enough for the extent, the first holding the point, else the nearest by
// the last distance a test wrote; the Xbox starts that distance unset and polygons leave it stale.
int32_t LevelShapes_FindPlaceThatFits(const LevelShapes* shapes, const Vec4* point, const Vec4* extent,
                                         Vec4* position, Vec4* rotation, int32_t* flag)
{
    const LevelShape* best = nullptr;
    float bestDistance = std::numeric_limits<float>::max();
    float distance = 0.0f;
    const LevelShape* const end = InlineArray_End<LevelShape>(shapes->secondShapes);
    for (const LevelShape* shape = InlineArray_Begin<LevelShape>(shapes->secondShapes); shape < end; ++shape)
    {
        if (shape->type == kLevelShapeBox)
        {
            const float sizeX = shape->extents[0] * 2.0f;
            const float sizeY = shape->extents[1];
            const float sizeZ = shape->extents[2] * 2.0f;
            if (sizeX < extent->x || (sizeY > 0.5f && sizeY < extent->y) || sizeZ < extent->z)
                continue;
        }
        else if (shape->type == kLevelShapeCylinder)
        {
            const float height = shape->extents[0];
            const float radius = shape->extents[2];
            if (height <= 0.0f)
            {
                if (radius < std::fabs(extent->y))
                    continue;
            }
            else if (height < extent->y || radius < std::sqrt(extent->x * extent->x + extent->z * extent->z))
                continue;
        }
        int32_t inside = 0;
        switch (shape->type)
        {
        case kLevelShapeCylinder:
            inside = LevelShape_CylinderContainsPoint(shape, point, &distance);
            break;
        case kLevelShapeBox:
            inside = LevelShape_BoxContainsPoint(shape, point, &distance);
            break;
        case kLevelShapePolygon:
            inside = LevelShape_PolygonContainsPoint(shape, point, true);
            break;
        default:
            break;
        }
        if (inside)
        {
            best = shape;
            break;
        }
        if (!best || distance < bestDistance)
        {
            bestDistance = distance;
            best = shape;
        }
    }
    if (!best)
    {
        *position = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        return 0;
    }
    if (best->type <= kLevelShapePolygon)
        *position = best->center;
    if (rotation)
    {
        if (best->type == kLevelShapeBox)
        {
            const float angles[3] = {0.0f, best->extents[3], 0.0f};
            *rotation = Quat_Normalize(Quat_FromEuler(angles));
        }
        else
            *rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    if (flag)
        *flag = best->flags & 0x40000;
    return 1;
}
