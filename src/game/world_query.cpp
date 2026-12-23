#include "game/world_query.h"

#include <cmath>
#include <cstring>
#include <utility>

#include "core/array.h"
#include "game/entity_math.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr float kBoundsInset = 0.1f;           // flt_820FF3BC
constexpr float kSlabEpsilon = 1e-6f;          // flt_821099B8
constexpr float kMinCastLengthSq = 0x1.AD7F2Ap-23f; // flt_82109B24
constexpr float kCastTolerance = 0x1p-23f;     // flt_82109800
constexpr float kFarDistance = 0x1.FFFFDCp+127f; // flt_82109980
constexpr uint32_t kQueryLayer = 16;
constexpr uint32_t kQueryLayerBit = 1u << kQueryLayer;
constexpr uint32_t kLayer16Keeps = 0x80000001;  // what layer 16's own mask keeps
constexpr uint32_t kLayer16Drops = 0x7FFFFFFE;  // the layers whose masks drop layer 16
constexpr uint32_t kMaterialExcludable = 0xFEF1BFFF;
constexpr uint32_t kMaterialRequired = 0x10E4000;
constexpr uint32_t kPropertyShapeTable = 8201;
constexpr int32_t kShapeTriangle = 4;
constexpr int32_t kShapeTable = 10;
constexpr int32_t kShapeBvTree = 11;
constexpr int32_t kShapeExtendedMesh = 15;

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// a + d * t on all four lanes, as vmaddfp.
Vec4 MulAdd(const Vec4& d, float t, const Vec4& a)
{
    return Vec4{d.x * t + a.x, d.y * t + a.y, d.z * t + a.z, d.w * t + a.w};
}

// to * t + from * (1 - t).
Vec4 Lerp(const Vec4& from, const Vec4& to, float t)
{
    const float s = 1.0f - t;
    return Vec4{t * to.x + s * from.x, t * to.y + s * from.y, t * to.z + s * from.z, t * to.w + s * from.w};
}

float LengthSq3(const Vec4& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

float Fsel(float a, float b, float c)
{
    return a >= 0.0f ? b : c;
}

// The entity owning the collidable at the root of body's parents, if any.
void* RootEntity(const HavokCdBody* body)
{
    while (const HavokCdBody* parent = HavokCdBody_Parent(body))
        body = parent;
    return HavokCollidable_Entity(body);
}

int32_t BodyShapeType(const HavokCdBody* body)
{
    return HavokShape_Type(HavokCdBody_Shape(body));
}

// Whether the query skips the entity or its user data.
bool Ignored(const WorldQueryIgnored& ignore, const void* userData, const void* entity)
{
    for (void** it = ignore.begin; it < ignore.end; ++it)
    {
        if (*it == userData || *it == entity)
            return true;
    }
    return false;
}

// A triangle's material passes when it shares a mask flag, isn't excluded, and has its required flags let through.
bool MaterialPasses(uint32_t flags, uint32_t mask, uint32_t exclude)
{
    if (!(mask & flags))
        return false;
    if ((exclude & kMaterialExcludable) && (exclude & flags))
        return false;
    return !(flags & kMaterialRequired) || (flags & ~exclude & kMaterialRequired);
}

// The shape key a record keeps: the parent's under a parent of one of the types given, else the body's own.
int32_t RecordKey(const HavokCdBody* body, const HavokCdBody* parent)
{
    if (parent)
    {
        const int32_t type = BodyShapeType(parent);
        if (type == 12 || type == 13 || type == 28)
            return static_cast<int32_t>(HavokCdBody_ShapeKey(parent));
    }
    return static_cast<int32_t>(HavokCdBody_ShapeKey(body));
}

void FinishRecord(CastHit* hit, void* entity, void* userData)
{
    hit->isHit = 1;
    hit->body = entity;
    hit->entity = userData;
}

// What a hit off a mesh records: the point and normal, and the shape key.
void RecordPointHit(CastHit* hit, const HavokCdBody* body, void* entity)
{
    hit->shapeKind = 5;
    hit->unk34 = 64;
    hit->unk38 = 1;
    hit->shapePoints[0] = hit->position;
    hit->shapePoints[1] = hit->normal;
    const HavokCdBody* parent = HavokCdBody_Parent(body);
    if (!parent)
    {
        hit->shapeKey = -1;
        hit->part = 0;
        return;
    }
    hit->shapeKey = RecordKey(body, parent);
    hit->part = avatar_util_8221EF50(entity, hit->shapeKey);
}

void RecordTriangle(CastHit* hit, const Vec4& a, const Vec4& b, const Vec4& c,
                    const HavokMeshMaterial* material)
{
    hit->shapeKind = 0;
    hit->unk34 = 64;
    hit->unk38 = 1;
    hit->shapePoints[0] = a;
    hit->shapePoints[1] = b;
    hit->shapePoints[2] = c;
    hit->surface = material->surface;
    hit->surfaceFlags = material->flags;
    hit->unk20 = 0;
}

// The shape key a triangle record keeps: the parent's under a type-10 grandparent, else the triangle's own.
int32_t TriangleKey(const HavokCdBody* body, const HavokCdBody* parent)
{
    const HavokCdBody* grandparent = HavokCdBody_Parent(parent);
    if (grandparent && BodyShapeType(grandparent) == kShapeTable)
        return static_cast<int32_t>(HavokCdBody_ShapeKey(parent));
    return static_cast<int32_t>(HavokCdBody_ShapeKey(body));
}

// The ray collector Common_util_helper_82241AC0 uses to record a hit; vtable off_82000D48.
class RayHitCollector82000D48 final : public HavokRayHitCollector
{
public:
    void vf0(const HavokCdBody* body, const HavokRayHit* hit) override;

    WorldQueryIgnored ignored{};        // 0x08
    CastHit* record = nullptr; // 0x10, the record
    uint32_t includedFlags = 0; // 0x14, the material flags it takes
    uint32_t excludedFlags = 0; // 0x18, those it excludes
    Vec4 from{};                // 0x20, from
    Vec4 to{};                  // 0x30, to
    int32_t hasHit = 0;         // 0x44, set on a hit
};

// The ray collector Common_util_helper_82241AC0 uses without a record; vtable off_82000D50.
class RayHitCollector82000D50 final : public HavokRayHitCollector
{
public:
    void vf0(const HavokCdBody* body, const HavokRayHit* hit) override;

    WorldQueryIgnored ignored{}; // 0x08
    uint32_t includedFlags = 0;  // 0x10, the material flags it takes
    uint32_t excludedFlags = 0;  // 0x14, those it excludes
    Vec4 from{};                 // 0x20, from
    Vec4 to{};                   // 0x30, to
    int32_t stopsAtFirst = 0;    // 0x40, end at the first hit
    int32_t hasHit = 0;          // 0x48, set on a hit
    Vec4 hitPoint{};             // 0x50, where
};

// The cast collector World_SphereCastWithLayer uses to record a hit; vtable off_82115CB4.
class CdPointCollector82115CB4 final : public HavokCdPointCollector
{
public:
    void vf1(const HavokCdPoint* point) override;

    WorldQueryIgnored ignored{};        // 0x08
    CastHit* record = nullptr; // 0x10, the record
    uint32_t includedFlags = 0; // 0x14, the material flags it takes
    uint32_t excludedFlags = 0; // 0x18, those it excludes
    uint8_t hasHit = 0;         // 0x1C, set on a hit
};

// The cast collector World_SphereCastWithLayer uses without a record; vtable off_82115CBC.
class CdPointCollector82115CBC final : public HavokCdPointCollector
{
public:
    void vf1(const HavokCdPoint* point) override;

    WorldQueryIgnored ignored{}; // 0x08
    uint32_t includedFlags = 0;  // 0x10, the material flags it takes
    uint32_t excludedFlags = 0;  // 0x14, those it excludes
    int32_t stopsAtFirst = 0;    // 0x18, end at the first hit
    uint8_t hasHit = 0;          // 0x1C, set on a hit
    float hitDistance = 0.0f;    // 0x20, the hit's distance
};

// The overlap collector World_SphereOverlapWithLayer stops at the first pass with; vtable off_82115CC4.
class CdBodyPairCollector82115CC4 final : public HavokCdBodyPairCollector
{
public:
    void vf1(const HavokCdBody* body, const HavokCdBody* other) override;

    WorldQueryIgnored ignored{}; // 0x08
    uint32_t includedFlags = 0;  // 0x10, the material flags it takes
    uint32_t excludedFlags = 0;  // 0x14, those it excludes
    uint8_t hasHit = 0;          // 0x18, set on an overlap
};

// The overlap collector that records the closest points, grouped by entity; vtable off_82115BEC.
class CdPointCollector82115BEC final : public HavokCdPointCollector
{
public:
    void vf1(const HavokCdPoint* point) override;
    CastHit* NextRecord(void* entity);

    WorldQueryIgnored ignored{};         // 0x08
    WorldQueryResult* results = nullptr; // 0x10, the results, one per entity
    uint32_t includedFlags = 0;          // 0x14, the material flags it takes
    uint32_t excludedFlags = 0;          // 0x18, those it excludes
    uint32_t maxRecords = 32;            // 0x1C, the most records it makes
    uint32_t recordCount = 0;            // 0x20, the records made
    int32_t resultCount = 0;             // 0x24, the results used
};

// The ray collector World_CastRayWithLayer records every hit with, grouped by entity; vtable off_82115CAC.
class RayHitCollector82115CAC final : public HavokRayHitCollector
{
public:
    void vf0(const HavokCdBody* body, const HavokRayHit* hit) override;
    CastHit* NextRecord(void* entity);

    WorldQueryIgnored ignored{};         // 0x08
    WorldQueryResult* results = nullptr; // 0x10, the results, one per entity
    uint32_t maxRecords = 32;            // 0x14, the most records it makes
    uint32_t recordCount = 0;            // 0x18, the records made
    int32_t resultCount = 0;             // 0x1C, the results used
    uint32_t includedFlags = 4;          // 0x20, the material flags it takes
    uint32_t excludedFlags = 0;          // 0x24, those it excludes
    Vec4 from{};                         // 0x28, from; the Xbox keeps a pointer here and in to
    Vec4 to{};                           // 0x2C, to
};

// 0x821E84D0. Records the nearest hit on a shape of type 2 to 7, 12 or 13, or on an extended mesh's triangle whose
// material passes; the entity must have user data and not be skipped.
void RayHitCollector82000D48::vf0(const HavokCdBody* body, const HavokRayHit* hit)
{
    const HavokCdBody* parent = HavokCdBody_Parent(body);
    const int32_t type = BodyShapeType(body);
    void* entity = RootEntity(body);
    void* userData = entity ? HavokEntity_UserData(entity) : nullptr;
    if (!entity)
        return;
    if (hit->hitFraction >= earlyOutFraction || type < 2)
        return;
    CastHit* record = this->record;
    if (type == kShapeTriangle)
    {
        const void* mesh = HavokCdBody_Shape(parent);
        if (HavokShape_Type(mesh) != kShapeExtendedMesh)
            return;
        const HavokMeshMaterial* material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
        if (!material || !MaterialPasses(material->flags, includedFlags, excludedFlags))
            return;
        if (!userData || Ignored(ignored, userData, entity))
            return;
        hasHit = 1;
        earlyOutFraction = hit->hitFraction;
        const Vec4* corners = HavokTriangleShape_Vertices(HavokCdBody_Shape(body));
        RecordTriangle(record, corners[0], corners[1], corners[2], material);
        record->position = Lerp(from, to, hit->hitFraction);
        record->normal = hit->normal;
        FinishRecord(record, entity, userData);
        record->shapeKey = TriangleKey(body, parent);
        record->part = avatar_util_8221EF50(entity, record->shapeKey);
        return;
    }
    if (type > 7 && (type <= 11 || type > 13))
        return;
    if (!userData || Ignored(ignored, userData, entity))
        return;
    record->position = Lerp(from, to, hit->hitFraction);
    record->normal = hit->normal;
    record->surface = 0;
    record->surfaceFlags = 4;
    record->unk20 = 0;
    hasHit = 1;
    earlyOutFraction = hit->hitFraction;
    FinishRecord(record, entity, userData);
    RecordPointHit(record, body, entity);
}

// 0x821C0308. Takes the nearest hit whose entity has user data and isn't skipped, on an extended mesh's triangle only
// when its material passes; with stopsAtFirst set the cast ends there.
void RayHitCollector82000D50::vf0(const HavokCdBody* body, const HavokRayHit* hit)
{
    void* entity = RootEntity(body);
    if (!entity || !(hit->hitFraction < earlyOutFraction))
        return;
    void* userData = HavokEntity_UserData(entity);
    if (!userData || Ignored(ignored, userData, entity))
        return;
    if (BodyShapeType(body) == kShapeTriangle)
    {
        const void* mesh = HavokCdBody_Shape(HavokCdBody_Parent(body));
        if (HavokShape_Type(mesh) == kShapeExtendedMesh)
        {
            const HavokMeshMaterial* material =
                hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
            if (material && !MaterialPasses(material->flags, includedFlags, excludedFlags))
                return;
        }
    }
    hasHit = 1;
    hitPoint = Lerp(from, to, hit->hitFraction);
    earlyOutFraction = stopsAtFirst ? 0.0f : hit->hitFraction;
}

// 0x823464E0. Records the nearest hit like RayHitCollector82000D48, also through type-11 shapes; triangle corners are
// recorded in world space.
void CdPointCollector82115CB4::vf1(const HavokCdPoint* point)
{
    if (point->normal.w >= earlyOutDistance)
        return;
    const HavokCdBody* body = point->hitBody;
    const int32_t type = BodyShapeType(body);
    void* entity = RootEntity(body);
    if (!entity || type < 2)
        return;
    CastHit* record = this->record;
    if (type > 3)
    {
        if (type == kShapeTriangle)
        {
            const HavokCdBody* parent = HavokCdBody_Parent(body);
            const void* shape = HavokCdBody_Shape(parent);
            const int32_t parentType = HavokShape_Type(shape);
            const void* mesh;
            if (parentType == kShapeBvTree)
                mesh = HavokShape_Vf5Mesh(shape);
            else if (parentType == kShapeExtendedMesh)
                mesh = shape;
            else
                return;
            const HavokMeshMaterial* material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
            void* userData = HavokEntity_UserData(entity);
            if (!MaterialPasses(material->flags, includedFlags, excludedFlags))
                return;
            if (!userData || Ignored(ignored, userData, entity))
                return;
            Matrix44 transform;
            Rope_util_8234AB60(&transform, entity);
            const Vec4* corners = HavokTriangleShape_Vertices(HavokCdBody_Shape(body));
            Vec4 a, b, c;
            hkVector4_setTransformedPos(&a, &transform, &corners[0]);
            hkVector4_setTransformedPos(&b, &transform, &corners[1]);
            hkVector4_setTransformedPos(&c, &transform, &corners[2]);
            RecordTriangle(record, a, b, c, material);
            record->normal = point->normal;
            record->position = point->position;
            earlyOutDistance = point->normal.w;
            FinishRecord(record, entity, userData);
            record->shapeKey = parentType == kShapeBvTree ? static_cast<int32_t>(HavokCdBody_ShapeKey(body))
                                                       : TriangleKey(body, parent);
            record->part = avatar_util_8221EF50(entity, record->shapeKey);
            hasHit = 1;
            return;
        }
        if (type > 7 && (type <= 11 || type > 13))
            return;
    }
    void* userData = HavokEntity_UserData(entity);
    if (!userData || Ignored(ignored, userData, entity))
        return;
    hasHit = 1;
    record->surface = 0;
    record->surfaceFlags = 4;
    record->unk20 = 0;
    record->normal = point->normal;
    record->position = point->position;
    earlyOutDistance = point->normal.w;
    FinishRecord(record, entity, userData);
    RecordPointHit(record, body, entity);
}

// 0x82346B90. Takes the nearest hit like RayHitCollector82000D50, also through type-11 shapes, keeping its distance.
void CdPointCollector82115CBC::vf1(const HavokCdPoint* point)
{
    if (!(point->normal.w < earlyOutDistance))
        return;
    const HavokCdBody* body = point->hitBody;
    void* entity = RootEntity(body);
    if (!entity)
        return;
    void* userData = HavokEntity_UserData(entity);
    if (!userData || Ignored(ignored, userData, entity))
        return;
    if (BodyShapeType(body) == kShapeTriangle)
    {
        const void* shape = HavokCdBody_Shape(HavokCdBody_Parent(body));
        const int32_t parentType = HavokShape_Type(shape);
        const void* mesh = nullptr;
        if (parentType == kShapeBvTree)
            mesh = HavokShape_Vf5Mesh(shape);
        else if (parentType == kShapeExtendedMesh)
            mesh = shape;
        if (parentType == kShapeBvTree || parentType == kShapeExtendedMesh)
        {
            const HavokMeshMaterial* material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
            if (material && !MaterialPasses(material->flags, includedFlags, excludedFlags))
                return;
        }
    }
    hasHit = 1;
    hitDistance = point->normal.w;
    earlyOutDistance = stopsAtFirst ? 0.0f : point->normal.w;
}

// 0x823475B0. Ends the query at the first overlap whose entity has user data and isn't skipped; on a mesh triangle
// the material must pass, though one missing under a type-11 shape lets it through.
void CdBodyPairCollector82115CC4::vf1(const HavokCdBody* body, const HavokCdBody* other)
{
    (void)body;
    void* entity = RootEntity(other);
    if (!entity)
        return;
    void* userData = HavokEntity_UserData(entity);
    if (!userData || Ignored(ignored, userData, entity))
        return;
    if (BodyShapeType(other) == kShapeTriangle)
    {
        const void* shape = HavokCdBody_Shape(HavokCdBody_Parent(other));
        const int32_t parentType = HavokShape_Type(shape);
        if (parentType == kShapeBvTree)
        {
            const HavokMeshMaterial* material =
                hkpExtendedMeshShape_getMeshMaterial(HavokShape_Vf5Mesh(shape), HavokCdBody_ShapeKey(other));
            if (material && !MaterialPasses(material->flags, includedFlags, excludedFlags))
                return;
        }
        else if (parentType == kShapeExtendedMesh)
        {
            const HavokMeshMaterial* material = hkpExtendedMeshShape_getMeshMaterial(shape, HavokCdBody_ShapeKey(other));
            if (!MaterialPasses(material->flags, includedFlags, excludedFlags))
                return;
        }
    }
    endsEarly = 1;
    hasHit = 1;
}

// A cleared record in the entity's result, which is added when it has none yet.
CastHit* CdPointCollector82115BEC::NextRecord(void* entity)
{
    int32_t index = 0;
    while (index < resultCount && results[index].body != entity)
        ++index;
    if (index == resultCount)
    {
        ++resultCount;
        results[index].body = entity;
        Array_ResetOrCreate(&results[index]);
    }
    ++recordCount;
    auto* record = static_cast<CastHit*>(Array_Push(&results[index].hits));
    std::memset(record, 0, sizeof(*record));
    return record;
}

// 0x82346D90. Records every point like CdPointCollector82115CB4 does the nearest, while records are left; a mesh
// triangle needs a material that passes.
void CdPointCollector82115BEC::vf1(const HavokCdPoint* point)
{
    const HavokCdBody* body = point->hitBody;
    void* entity = RootEntity(body);
    const int32_t type = BodyShapeType(body);
    if (!entity || type < 2)
        return;
    if (type == kShapeTriangle)
    {
        const HavokCdBody* parent = HavokCdBody_Parent(body);
        const void* shape = HavokCdBody_Shape(parent);
        const int32_t parentType = HavokShape_Type(shape);
        const void* mesh;
        if (parentType == kShapeBvTree)
            mesh = HavokShape_Vf5Mesh(shape);
        else if (parentType == kShapeExtendedMesh)
            mesh = shape;
        else
            return;
        const HavokMeshMaterial* material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
        void* userData = HavokEntity_UserData(entity);
        if (!material || !MaterialPasses(material->flags, includedFlags, excludedFlags))
            return;
        if (!userData || Ignored(ignored, userData, entity) || recordCount >= maxRecords)
            return;
        CastHit* record = NextRecord(entity);
        Matrix44 transform;
        Rope_util_8234AB60(&transform, entity);
        const Vec4* corners = HavokTriangleShape_Vertices(HavokCdBody_Shape(body));
        Vec4 a, b, c;
        hkVector4_setTransformedPos(&a, &transform, &corners[0]);
        hkVector4_setTransformedPos(&b, &transform, &corners[1]);
        hkVector4_setTransformedPos(&c, &transform, &corners[2]);
        RecordTriangle(record, a, b, c, material);
        record->normal = point->normal;
        record->position = point->position;
        earlyOutDistance = point->normal.w;
        FinishRecord(record, entity, userData);
        record->shapeKey = parentType == kShapeBvTree ? static_cast<int32_t>(HavokCdBody_ShapeKey(body))
                                                   : TriangleKey(body, parent);
        record->part = avatar_util_8221EF50(entity, record->shapeKey);
        return;
    }
    if (type > 7 && (type <= 11 || type > 13))
        return;
    void* userData = HavokEntity_UserData(entity);
    if (!userData || Ignored(ignored, userData, entity) || recordCount >= maxRecords)
        return;
    CastHit* record = NextRecord(entity);
    record->surfaceFlags = 4;
    record->normal = point->normal;
    record->position = point->position;
    earlyOutDistance = point->normal.w;
    FinishRecord(record, entity, userData);
    RecordPointHit(record, body, entity);
}

// A cleared record in the entity's result, as CdPointCollector82115BEC's.
CastHit* RayHitCollector82115CAC::NextRecord(void* entity)
{
    int32_t index = 0;
    while (index < resultCount && results[index].body != entity)
        ++index;
    if (index == resultCount)
    {
        ++resultCount;
        results[index].body = entity;
        Array_ResetOrCreate(&results[index]);
    }
    ++recordCount;
    auto* record = static_cast<CastHit*>(Array_Push(&results[index].hits));
    std::memset(record, 0, sizeof(*record));
    return record;
}

// 0x823477A0. Records every hit like RayHitCollector82000D48 does the nearest, while records are left; the ray always
// goes on to its end.
void RayHitCollector82115CAC::vf0(const HavokCdBody* body, const HavokRayHit* hit)
{
    void* entity = RootEntity(body);
    if (!entity)
        return;
    earlyOutFraction = 1.0f;
    const int32_t type = BodyShapeType(body);
    if (type < 2)
        return;
    void* userData = HavokEntity_UserData(entity);
    if (type == kShapeTriangle)
    {
        const HavokCdBody* parent = HavokCdBody_Parent(body);
        const void* mesh = HavokCdBody_Shape(parent);
        if (HavokShape_Type(mesh) != kShapeExtendedMesh)
            return;
        const HavokMeshMaterial* material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
        if (!material || !MaterialPasses(material->flags, includedFlags, excludedFlags))
            return;
        if (!userData || Ignored(ignored, userData, entity) || recordCount >= maxRecords)
            return;
        CastHit* record = NextRecord(entity);
        const Vec4* corners = HavokTriangleShape_Vertices(HavokCdBody_Shape(body));
        RecordTriangle(record, corners[0], corners[1], corners[2], material);
        record->position = Lerp(from, to, hit->hitFraction);
        record->normal = hit->normal;
        FinishRecord(record, entity, userData);
        record->shapeKey = TriangleKey(body, parent);
        record->part = avatar_util_8221EF50(entity, record->shapeKey);
        return;
    }
    if (type > 7 && (type <= 11 || type > 13))
        return;
    if (!userData || Ignored(ignored, userData, entity) || recordCount >= maxRecords)
        return;
    CastHit* record = NextRecord(entity);
    record->surfaceFlags = 4;
    record->position = Lerp(from, to, hit->hitFraction);
    record->normal = hit->normal;
    FinishRecord(record, entity, userData);
    RecordPointHit(record, body, entity);
}
} // namespace

// 0x821E00F0
bool Aabb_ContainsPoint(const Vec4* a, const Vec4* b, const Vec4* point)
{
    if (point->x < a->x || point->x >= b->x)
        return false;
    if (point->y < a->y || point->y >= b->y)
        return false;
    return !(point->z < a->z) && point->z < b->z;
}

// 0x82367F78. Narrows [tmin, tmax] to where from + delta * t lies between a and b on one axis; false once it's empty.
// A near-zero delta keeps the range when the ends straddle the slab.
bool Aabb_ClipSegmentSlab(float a, float b, float from, float to, float delta, float* tmin, float* tmax)
{
    if (!(std::fabs(delta) >= kSlabEpsilon))
    {
        if (!(delta <= 0.0f))
            return !(to < a) && from <= b;
        return !(from < a) && to <= b;
    }
    const float inverse = 1.0f / delta;
    float nearT = (a - from) * inverse;
    float farT = (b - from) * inverse;
    if (!(nearT <= farT))
        std::swap(nearT, farT);
    if (farT < *tmin || nearT > *tmax)
        return false;
    *tmin = Fsel(nearT - *tmin, nearT, *tmin);
    *tmax = Fsel(farT - *tmax, *tmax, farT);
    return *tmax >= *tmin;
}

// 0x82368040
bool Aabb_IntersectsSegment(const Vec4* from, const Vec4* to, const Vec4* a, const Vec4* b)
{
    const Vec4 delta = Sub(*to, *from);
    float tmin = 0.0f;
    float tmax = 1.0f;
    return Aabb_ClipSegmentSlab(a->x, b->x, from->x, to->x, delta.x, &tmin, &tmax) &&
           Aabb_ClipSegmentSlab(a->y, b->y, from->y, to->y, delta.y, &tmin, &tmax) &&
           Aabb_ClipSegmentSlab(a->z, b->z, from->z, to->z, delta.z, &tmin, &tmax);
}

// 0x821E0150. The world's bounds less margin + 0.1: true at once when both ends are inside, false when neither is
// (and, with clip, the segment misses them too); otherwise to is pulled back onto each side it crosses.
bool vehicleBlockJetEngine_util(GameWorld* world, const Vec4* from, Vec4* to, float margin, int32_t clip)
{
    static const Vec4 kPlanes[6] = {
        {1.0f, 0.0f, 0.0f, 0.0f},  {0.0f, 1.0f, 0.0f, 0.0f},  {0.0f, 0.0f, 1.0f, 0.0f},
        {-1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, -1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f},
    }; // 0x82105E60 to 0x82105E80, then 0x82105EA0 to 0x82105EC0
    const float inset = margin + kBoundsInset;
    Vec4 low = world->lowCorner;
    Vec4 high = world->highCorner;
    low.x += inset;
    low.y += inset;
    low.z += inset;
    high.x -= inset;
    high.y -= inset;
    high.z -= inset;

    const bool fromInside = Aabb_ContainsPoint(&low, &high, from);
    const bool toInside = Aabb_ContainsPoint(&low, &high, to);
    if (fromInside)
    {
        if (toInside)
            return true;
    }
    else if (!toInside && (!clip || !Aabb_IntersectsSegment(from, to, &low, &high)))
    {
        return false;
    }

    const float offsets[6] = {low.x, low.y, low.z, -high.x, -high.y, -high.z};
    Vec4 delta = Sub(*to, *from);
    for (int32_t i = 0; i < 6; ++i)
    {
        float t;
        if (Plane_IntersectSegment(&kPlanes[i], offsets[i], from, &delta, &t))
        {
            *to = MulAdd(delta, t, *from);
            delta = Sub(*to, *from);
        }
    }
    return true;
}

// 0x8224D6B0. Empties the result's records, making the array the first time.
Array** Array_ResetOrCreate(WorldQueryResult* result)
{
    if (result->hits)
        result->hits->end = result->hits->begin;
    else
        result->hits = Array_Create(static_cast<uint16_t>(sizeof(CastHit)), 10);
    return &result->hits;
}

// 0x82395098. A cleared record for the entry's next result.
CastHit* vehicleBlockJetEngine_util_82395098(WorldQuery* entry)
{
    Array** records = Array_ResetOrCreate(&entry->results[entry->resultCount]);
    auto* hit = static_cast<CastHit*>(Array_Push(records));
    std::memset(hit, 0, sizeof(*hit));
    hit->isHit = 0;
    hit->entity = nullptr;
    hit->contactFlags = 0;
    hit->body = nullptr;
    hit->part = 0;
    return hit;
}

// 0x821EFE80. Makes layer 16 of the world's group filter collide with just the layers set in layers.
void hkpGroupFilter_SetLayer16Collisions(WorldPhysics* block, uint32_t layers)
{
    uint32_t* masks = HavokGroupFilter_Masks(block->groupFilter);
    for (int32_t i = 0; i < 32; ++i)
    {
        if ((1u << i) & kQueryLayerBit)
            masks[i] &= kLayer16Keeps;
        if ((1u << i) & kLayer16Drops)
            masks[i] &= ~kQueryLayerBit;
    }
    for (int32_t i = 0; i < 32; ++i)
    {
        if ((1u << i) & kQueryLayerBit)
            masks[i] |= layers;
        if ((1u << i) & layers)
            masks[i] |= kQueryLayerBit;
    }
}

// 0x8221EF50. The entry for key in the table of the entity's shape (type 10, or the collection at +0x34 of a type 11),
// when the entity has property 8201; else 0.
uint32_t avatar_util_8221EF50(void* entity, int32_t key)
{
    if (!entity || key == -1)
        return 0;
    const void* shape = HavokEntity_Shape(entity);
    const int32_t type = HavokShape_Type(shape);
    if (!HavokEntity_HasProperty(entity, kPropertyShapeTable))
        return 0;
    const uint32_t* table;
    if (type == kShapeTable)
        table = HavokShape_ObjectTable(shape);
    else if (type == kShapeBvTree)
        table = HavokShape_ObjectTable(HavokShape_MoppCollection(shape));
    else
        return 0;
    return table[key];
}

// 0x8234AB60. The rigid body's transform at its world's current time.
Matrix44* Rope_util_8234AB60(Matrix44* out, void* body)
{
    Common_util_82967110(HavokEntity_Motion(body), Common_util_8295F158(HavokEntity_World(body)), out);
    return out;
}

// 0x82241AC0
int32_t Common_util_helper_82241AC0(GameWorld* world, const Vec4* from, Vec4* to, uint32_t mask,
                                    int32_t noRecord, int32_t stop, CastHit* hit,
                                    const WorldQueryIgnored* ignore, uint32_t layers)
{
    WorldPhysics* block = &world->physics;
    void* physics = block->havokWorld;
    if (!physics)
        return 0;
    HavokRayCastInput input;
    input.from = *from;
    input.to = *to;
    input.usesFilterInfo = false;
    input.filterInfo = 0;
    hkpGroupFilter_SetLayer16Collisions(block, layers);
    input.filterInfo = kQueryLayer;
    input.usesFilterInfo = true;
    if (noRecord)
    {
        RayHitCollector82000D50 collector;
        collector.earlyOutFraction = 1.0f;
        collector.ignored = *ignore;
        collector.includedFlags = mask;
        collector.excludedFlags = 0;
        collector.from = input.from;
        collector.to = input.to;
        collector.stopsAtFirst = stop;
        collector.hasHit = 0;
        hkpWorld_CastRay(physics, &input, &collector);
        if (collector.hasHit)
            *to = collector.hitPoint;
        return collector.hasHit;
    }
    RayHitCollector82000D48 collector;
    collector.earlyOutFraction = 1.0f;
    collector.ignored = *ignore;
    collector.record = hit;
    collector.includedFlags = mask;
    collector.excludedFlags = 0;
    collector.from = input.from;
    collector.to = input.to;
    collector.hasHit = 0;
    hkpWorld_CastRay(physics, &input, &collector);
    if (collector.hasHit)
        *to = hit->position;
    return collector.hasHit;
}

bool World_PhantomRayHit(HavokAabbPhantom* phantom, const Vec4& from, const Vec4& to, CastHit* hit)
{
    HavokRayCastInput input;
    input.from = from;
    input.to = to;
    input.usesFilterInfo = false;
    input.filterInfo = 2;
    RayHitCollector82000D48 collector;
    collector.earlyOutFraction = 1.0f;
    collector.record = hit;
    collector.includedFlags = 4;
    collector.from = from;
    collector.to = to;
    hkpAabbPhantom_CastRayWithCollector(phantom, &input, &collector);
    return collector.hasHit != 0;
}

// 0x82241C30. A ray from from to to, kept inside the world's bounds; a hit's entity goes to the first result.
int32_t Common_util_82241C30(WorldQuery* entry, const Vec4* from, Vec4* to, uint32_t mask, int32_t noRecord,
                             int32_t stop)
{
    entry->resultCount = 0;
    if (!(LengthSq3(Sub(*from, *to)) > kMinCastLengthSq))
    {
        *to = *from;
        return 0;
    }
    if (!vehicleBlockJetEngine_util(entry->world, from, to, 0.0f, 1))
        return 0;
    CastHit* hit = noRecord ? nullptr : vehicleBlockJetEngine_util_82395098(entry);
    const WorldQueryIgnored ignore = WorldQuery_Ignore(entry);
    const int32_t result = Common_util_helper_82241AC0(entry->world, from, to, mask, noRecord, stop, hit, &ignore,
                                                       entry->collisionLayers);
    if (result && !noRecord)
    {
        entry->results[entry->resultCount].body = hit->body;
        ++entry->resultCount;
    }
    return result;
}

// 0x82345CD0
int32_t World_CastRayWithLayer(GameWorld* world, const Vec4* from, const Vec4* to, WorldQueryResult* results,
                               const WorldQueryIgnored* ignore, uint32_t layers)
{
    WorldPhysics* block = &world->physics;
    void* physics = block->havokWorld;
    if (!physics)
        return 0;
    HavokRayCastInput input;
    input.from = *from;
    input.to = *to;
    RayHitCollector82115CAC collector;
    collector.earlyOutFraction = 1.0f;
    collector.ignored = *ignore;
    collector.results = results;
    collector.from = *from;
    collector.to = *to;
    hkpGroupFilter_SetLayer16Collisions(block, layers);
    input.filterInfo = kQueryLayer;
    input.usesFilterInfo = true;
    hkpWorld_CastRay(physics, &input, &collector);
    return collector.resultCount;
}

// 0x82394DF0
int32_t entityStrategyGruntbot_util(WorldQuery* entry, const Vec4* from, Vec4* to)
{
    entry->resultCount = 0;
    if (!(LengthSq3(Sub(*from, *to)) > kMinCastLengthSq))
    {
        *to = *from;
        return 0;
    }
    if (!vehicleBlockJetEngine_util(entry->world, from, to, 0.0f, 1))
        return 0;
    const WorldQueryIgnored ignore = WorldQuery_Ignore(entry);
    entry->resultCount = World_CastRayWithLayer(entry->world, from, to, entry->results, &ignore, entry->collisionLayers);
    return entry->resultCount;
}

// 0x82345DA8. Casts a sphere of radius from from to to through the world's layer 16, set to collide with layers.
int32_t World_SphereCastWithLayer(GameWorld* world, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                                  uint32_t exclude, int32_t noRecord, int32_t stop, CastHit* hit,
                                  const WorldQueryIgnored* ignore, uint32_t layers)
{
    WorldPhysics* block = &world->physics;
    void* physics = block->havokWorld;
    HavokSphereShape sphere;
    hkpSphereShape_ctor_8292ACF0(&sphere, radius);
    Matrix44 transform{};
    transform.r[0].x = 1.0f;
    transform.r[1].y = 1.0f;
    transform.r[2].z = 1.0f;
    transform.r[3] = *from;
    HavokLinearCastInput input;
    input.endPosition = *to;
    input.maxExtraPenetration = kCastTolerance;
    input.startTolerance = kCastTolerance;
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, &sphere, &transform, 0);
    if (!physics)
        return 0;
    hkpGroupFilter_SetLayer16Collisions(block, layers);
    HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);

    float fraction;
    uint8_t found;
    if (noRecord)
    {
        CdPointCollector82115CBC collector;
        collector.earlyOutDistance = kFarDistance;
        collector.ignored = *ignore;
        collector.includedFlags = mask;
        collector.excludedFlags = exclude;
        collector.stopsAtFirst = stop;
        collector.hasHit = 0;
        collector.hitDistance = 0.0f;
        hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, nullptr);
        found = collector.hasHit;
        fraction = collector.earlyOutDistance;
    }
    else
    {
        CdPointCollector82115CB4 collector;
        collector.earlyOutDistance = kFarDistance;
        collector.ignored = *ignore;
        collector.record = hit;
        collector.includedFlags = mask;
        collector.excludedFlags = exclude;
        collector.hasHit = 0;
        hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, &collector);
        fraction = Fsel(-collector.earlyOutDistance, 0.0f, collector.earlyOutDistance);
        found = collector.hasHit;
    }
    if (!found)
        return 0;
    *to = MulAdd(Sub(*to, *from), fraction, *from);
    return 1;
}

// 0x823460C0
int32_t World_SphereOverlapWithLayer(GameWorld* world, const Vec4* point, float radius, uint32_t mask,
                                     uint32_t exclude, int32_t stop, WorldQueryResult* results,
                                     const WorldQueryIgnored* ignore, uint32_t layers)
{
    WorldPhysics* block = &world->physics;
    void* physics = block->havokWorld;
    HavokSphereShape sphere;
    hkpSphereShape_ctor_8292ACF0(&sphere, radius);
    Matrix44 transform{};
    transform.r[0].x = 1.0f;
    transform.r[1].y = 1.0f;
    transform.r[2].z = 1.0f;
    transform.r[3] = *point;
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, &sphere, &transform, 0);
    if (!physics)
        return 0;
    hkpGroupFilter_SetLayer16Collisions(block, layers);
    HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);
    if (stop)
    {
        CdBodyPairCollector82115CC4 collector;
        collector.ignored = *ignore;
        collector.includedFlags = mask;
        collector.excludedFlags = exclude;
        hkpWorld__getPenetrations(physics, &collidable, &collector);
        return collector.hasHit != 0;
    }
    CdPointCollector82115BEC collector;
    collector.earlyOutDistance = kFarDistance;
    collector.ignored = *ignore;
    collector.results = results;
    collector.includedFlags = mask;
    collector.excludedFlags = exclude;
    hkpWorld__getClosestPoints(physics, &collidable, &collector);
    return collector.resultCount;
}

int32_t World_LinearCastStarts(void* physics, const HavokCollidable* collidable, const HavokLinearCastInput* input,
                               HavokCdPointCollector* collector, WorldQueryResult* results,
                               const WorldQueryIgnored* ignore)
{
    CdPointCollector82115BEC start;
    start.earlyOutDistance = kFarDistance;
    start.ignored = *ignore;
    start.results = results;
    start.includedFlags = 4;
    hkpWorldLinearCaster_dtor(physics, collidable, input, collector, &start);
    return start.resultCount;
}

// 0x82345F80
int32_t entityAvatarProjectile_Slot6_helper_82345F80(GameWorld* world, const Vec4* from, const Vec4* to,
                                                     WorldQueryResult* results, const WorldQueryIgnored* ignore,
                                                     uint32_t layers)
{
    WorldPhysics* block = &world->physics;
    void* physics = block->havokWorld;
    HavokSphereShape sphere;
    hkpSphereShape_ctor_8292ACF0(&sphere, 0.1f);
    Matrix44 transform{};
    transform.r[0].x = 1.0f;
    transform.r[1].y = 1.0f;
    transform.r[2].z = 1.0f;
    transform.r[3] = *from;
    HavokLinearCastInput input;
    input.endPosition = *to;
    input.maxExtraPenetration = kCastTolerance;
    input.startTolerance = kCastTolerance;
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, &sphere, &transform, 0);
    if (!physics)
        return 0;
    hkpGroupFilter_SetLayer16Collisions(block, layers);
    HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);
    CdPointCollector82115BEC collector;
    collector.earlyOutDistance = kFarDistance;
    collector.ignored = *ignore;
    collector.results = results;
    collector.includedFlags = 4;
    hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, nullptr);
    return collector.resultCount;
}

// 0x82346230
int32_t actor_Slot6_helper_82346230(GameWorld* world, const Vec4* from, const Vec4* to, uint32_t maxHits,
                                    WorldQueryResult* results, const WorldQueryIgnored* ignore, float radius)
{
    constexpr uint32_t kLayers = 0xFFBDFFFF;
    WorldPhysics* const block = &world->physics;
    void* const physics = block->havokWorld;
    const Vec4* const bounds = HavokWorld_BroadPhaseBox(physics);
    for (const Vec4* const end : {from, to})
    {
        const bool inside = end->x - radius >= bounds[0].x && end->y - radius >= bounds[0].y &&
                            end->z - radius >= bounds[0].z && bounds[1].x >= end->x + radius &&
                            bounds[1].y >= end->y + radius && bounds[1].z >= end->z + radius;
        if (!inside)
            return 0;
    }
    HavokSphereShape sphere;
    hkpSphereShape_ctor_8292ACF0(&sphere, radius);
    Matrix44 transform{};
    transform.r[0].x = 1.0f;
    transform.r[1].y = 1.0f;
    transform.r[2].z = 1.0f;
    transform.r[3] = *from;
    HavokLinearCastInput input;
    input.endPosition = *to;
    input.maxExtraPenetration = kCastTolerance;
    input.startTolerance = kCastTolerance;
    HavokCollidable collidable;
    hkpCollidable_ctor(&collidable, &sphere, &transform, 0);
    hkpGroupFilter_SetLayer16Collisions(block, kLayers);
    HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);
    CdPointCollector82115BEC collector;
    collector.earlyOutDistance = kFarDistance;
    collector.ignored = *ignore;
    collector.results = results;
    collector.includedFlags = 4;
    collector.maxRecords = maxHits;
    hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, nullptr);
    return collector.resultCount;
}

// 0x823463F8
int32_t vehicleBlockJetEngine_InitClass_callback_helper_823463F8(GameWorld* world, const Vec4* from, Vec4* to,
                                                                 CastHit* hit,
                                                                 const WorldQueryIgnored* ignore, uint32_t layers,
                                                                 HavokAabbPhantom* phantom)
{
    if (!phantom)
        return 0;
    RayHitCollector82000D48 collector;
    collector.earlyOutFraction = 1.0f;
    collector.ignored = *ignore;
    collector.record = hit;
    collector.includedFlags = 4;
    collector.from = *from;
    collector.to = *to;
    hkpGroupFilter_SetLayer16Collisions(&world->physics, layers);
    HavokRayCastInput input;
    input.from = *from;
    input.to = *to;
    input.usesFilterInfo = true;
    input.filterInfo = kQueryLayer;
    hkpAabbPhantom_CastRayWithCollector(phantom, &input, &collector);
    if (!collector.hasHit)
        return 0;
    *to = hit->position;
    return 1;
}

// 0x82241D38
int32_t WorldHook7_util_82241D38(WorldQuery* entry, const Vec4* point, float radius, uint32_t mask,
                                 uint32_t exclude, int32_t stop)
{
    GameWorld* world = entry->world;
    entry->resultCount = 0;
    Vec4 low = world->lowCorner;
    Vec4 high = world->highCorner;
    low.x += radius;
    low.y += radius;
    low.z += radius;
    high.x -= radius;
    high.y -= radius;
    high.z -= radius;
    if (!Aabb_ContainsPoint(&low, &high, point))
        return 0;
    const WorldQueryIgnored ignore = WorldQuery_Ignore(entry);
    entry->resultCount = World_SphereOverlapWithLayer(world, point, radius, mask, exclude, stop, entry->results, &ignore,
                                                entry->collisionLayers);
    return entry->resultCount;
}

// 0x82394E98. Common_util_82241C30 with a sphere of radius, kept that far inside the world's bounds.
int32_t Common_util_82394E98(WorldQuery* entry, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                             uint32_t exclude, int32_t noRecord, int32_t stop)
{
    entry->resultCount = 0;
    if (!(LengthSq3(Sub(*from, *to)) > kMinCastLengthSq))
    {
        *to = *from;
        return 0;
    }
    if (!vehicleBlockJetEngine_util(entry->world, from, to, radius, 0))
        return 0;
    CastHit* hit = noRecord ? nullptr : vehicleBlockJetEngine_util_82395098(entry);
    const WorldQueryIgnored ignore = WorldQuery_Ignore(entry);
    const int32_t result = World_SphereCastWithLayer(entry->world, from, to, radius, mask, exclude, noRecord, stop,
                                                     hit, &ignore, entry->collisionLayers);
    if (result && !noRecord)
    {
        entry->results[entry->resultCount].body = hit->body;
        ++entry->resultCount;
    }
    return result;
}

// 0x82394FB8
int32_t vehicleBlockJetEngine_InitClass_callback_helper_82394FB8(WorldQuery* entry, const Vec4* from, Vec4* to,
                                                                 HavokAabbPhantom* phantom)
{
    entry->resultCount = 0;
    if (!(LengthSq3(Sub(*from, *to)) > kMinCastLengthSq))
    {
        *to = *from;
        return 0;
    }
    if (!vehicleBlockJetEngine_util(entry->world, from, to, 0.0f, 1))
        return 0;
    CastHit* const hit = vehicleBlockJetEngine_util_82395098(entry);
    const WorldQueryIgnored ignore = WorldQuery_Ignore(entry);
    const int32_t result = vehicleBlockJetEngine_InitClass_callback_helper_823463F8(
        entry->world, from, to, hit, &ignore, entry->collisionLayers, phantom);
    if (result)
    {
        entry->results[entry->resultCount].body = hit->body;
        ++entry->resultCount;
    }
    return result;
}

// 0x82264788. Kind 0 takes the normal of the triangle in shapePoints, kind 5 its shapePoints[1], any other normal.
Vec4 banjoactorBody_util_82264788(const CastHit* hit)
{
    if (hit->shapeKind == 5)
        return hit->shapePoints[1];
    if (hit->shapeKind)
        return hit->normal;
    const Vec4 a = Sub(hit->shapePoints[1], hit->shapePoints[0]);
    const Vec4 b = Sub(hit->shapePoints[2], hit->shapePoints[0]);
    return Vec3_Normalize(Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f});
}
