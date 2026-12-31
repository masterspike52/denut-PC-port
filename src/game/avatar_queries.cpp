#include "game/avatar_queries.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "core/caff.h"
#include "game/asset_handlers.h"
#include "game/avatar.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/world_effects.h"
#include "game/worlds.h"

namespace
{
constexpr int kModelSphereSlot = 10;     // ModelChunks 0x28
constexpr float kMinCastSquared = 2e-7f; // a shorter cast is taken for a point
constexpr float kHitOffset = 5e-5f;      // flt_82109DA8, how far off the surface a hit is put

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

Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return Add(Vec3_TransformNormal(v, m), m.r[3]);
}

// How much the matrix scales by, from its first column.
float ColumnScale(const Matrix44& m)
{
    return std::sqrt(m.r[0].x * m.r[0].x + m.r[1].x * m.r[1].x + m.r[2].x * m.r[2].x);
}

int32_t ReadS32(const uint8_t* p)
{
    int32_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

int16_t ReadS16(const uint8_t* p)
{
    int16_t value;
    std::memcpy(&value, p, sizeof(value));
    return value;
}

const EntityBones* BoneSlot(const Entity* entity)
{
    if (!entity->world || !entity->model)
        return nullptr;
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    return static_cast<const EntityBones*>(instance->boneSlots[entity->world->frameIndex]);
}

// The model's sphere list, or null.
const uint8_t* SphereList(const Entity* entity)
{
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    if (!instance || !instance->asset)
        return nullptr;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
    return static_cast<const uint8_t*>(chunks->chunks[kModelSphereSlot]);
}

const uint8_t* SphereMasks(const Entity* entity)
{
    return reinterpret_cast<const ModelInstance*>(entity->model)->sphereMasks;
}

bool CastTooShort(const Vec4* from, Vec4* to)
{
    const Vec4 delta = Sub(*from, *to);
    if (Dot3(delta, delta) > kMinCastSquared)
        return false;
    *to = *from;
    return true;
}

// Whether the entry's kind is one off_82107880 has functions for; its others are empty or only return 0.
bool IsSphere(const uint8_t* entry)
{
    return entry[0] == 0 || entry[0] == 3;
}

// Runs test on every sphere the mask lets through; 1 when any passed.
template <typename Test>
int32_t RunSpheres(const uint8_t* list, uint32_t mask, const uint8_t* masks, Test test)
{
    int32_t any = 0;
    const int32_t count = ReadS32(list);
    const uint8_t* entry = list + 8;
    for (int32_t i = 0; i < count && entry; ++i)
    {
        const auto slotMask = static_cast<uint32_t>(ReadS32(masks + 4 * ReadS16(entry + 2)));
        const auto flags = static_cast<uint32_t>(ReadS32(entry + 4));
        if ((slotMask & flags & mask) && IsSphere(entry) && test(entry))
            any = 1;
        entry = entry[1] ? entry + entry[1] : nullptr;
    }
    return any;
}

void OffsetHit(CastHit* hit, Vec4* to)
{
    const Vec4 offset = Scale(hit->normal, kHitOffset);
    hit->position = Add(hit->position, offset);
    *to = Add(*to, offset);
}

CastHit* PushHit(Array** hits)
{
    auto* const hit = static_cast<CastHit*>(Array_Push(hits));
    *hit = CastHit{};
    return hit;
}

// Casts against the entry's sphere grown by margin, bringing to back to the hit; point gets it in the entity's space.
bool CastSphere(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse, const EntityBones* bones,
                const Vec4* from, Vec4* to, float margin, Vec4* point, Vec4* centre, float* reach)
{
    const Vec4 start = TransformPoint(*from, *inverse);
    *reach = ModelSphere_GetCentreAndRadius(entry, nullptr, bones, centre);
    if (*reach == 0.0f)
        return false;
    const Vec4 delta = Sub(TransformPoint(*to, *inverse), start);
    const Vec4 still{0.0f, 0.0f, 0.0f, 0.0f}; // flt_82E2B730
    float t;
    if (!Math_IntersectRaySphere(&start, &delta, centre, *reach + margin, &still, 1.0f, &t) || t <= 0.0f)
        return false;
    *point = Add(Scale(delta, t), start);
    *to = TransformPoint(*point, *matrix);
    return true;
}

// The point on the sphere itself, from the one margin away from it.
Vec4 OntoSphere(const Vec4& point, const Vec4& centre, float reach, float margin)
{
    return Add(Scale(Sub(centre, point), margin / (reach + margin)), point);
}
} // namespace

// 0x821C2960. dword_82DA8CB4, which would turn down a negative time, is never set.
bool Math_IntersectRaySphere(const Vec4* point, const Vec4* delta, const Vec4* centre, float radius,
                             const Vec4* velocity, float tMax, float* out)
{
    const Vec4 offset = Sub(*point, *centre);
    const Vec4 motion = Sub(*delta, *velocity);
    const float motionSq = Dot3(motion, motion); // 0x82270260
    const float outside = Dot3(offset, offset) - radius * radius;
    if (motionSq < 1e-6f)
    {
        if (outside > 0.0f)
            return false;
        *out = 0.0f;
        return true;
    }
    const float along = Dot3(offset, motion);
    if (along > 0.0f && outside > 0.0f)
        return false;
    const float discriminant = along * along - outside * motionSq;
    if (discriminant < 0.0f)
        return false;
    const float limit = motionSq * tMax + along;
    if (limit < 0.0f && limit * limit > discriminant)
        return false;
    *out = -((Math_Sqrt(discriminant) + along) / motionSq);
    return true;
}

// 0x8236F3F0
void CastHit_TransformShape(CastHit* hit, const Matrix44* matrix)
{
    if (hit->shapeKind == 0)
    {
        for (Vec4& corner : hit->shapePoints)
            corner = TransformPoint(corner, *matrix);
    }
    else if (hit->shapeKind == 1)
    {
        hit->shapePoints[0] = TransformPoint(hit->shapePoints[0], *matrix);
        hit->shapePoints[1].x *= ColumnScale(*matrix);
    }
}

// 0x822DD480. The entry's word at 4, half at 2 and byte at 10 are kept with it.
void ModelSphere_FillHit(CastHit* hit, const uint8_t* entry, const Matrix44* matrix, const Vec4* point,
                   const Vec4* centre, float radius)
{
    hit->position = TransformPoint(*point, *matrix);
    hit->normal = Vec3_TransformNormal(Scale(Sub(*point, *centre), 1.0f / radius), *matrix);
    hit->shapeKind = 1;
    hit->unk34 = 64;
    hit->unk38 = 1;
    hit->shapePoints[0] = *centre;
    hit->shapePoints[1].x = radius;
    CastHit_TransformShape(hit, matrix);
    hit->surface = entry[10];
    hit->surfaceFlags = static_cast<uint32_t>(ReadS32(entry + 4));
    hit->bone = static_cast<uint16_t>(ReadS16(entry + 2));
    hit->isHit = 1;
}

// 0x822DCA38
int32_t ModelSphere_CastRay(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, CastHit* hit)
{
    Vec4 point, centre;
    float reach;
    if (!CastSphere(entry, matrix, inverse, bones, from, to, 0.0f, &point, &centre, &reach))
        return 0;
    if (hit)
        ModelSphere_FillHit(hit, entry, matrix, &point, &centre, reach);
    return 1;
}

// 0x822DCC28
int32_t ModelSphere_CastRayAll(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, Array** hits)
{
    Vec4 point, centre;
    float reach;
    if (!CastSphere(entry, matrix, inverse, bones, from, to, 0.0f, &point, &centre, &reach))
        return 0;
    if (hits)
    {
        CastHit* const hit = PushHit(hits);
        ModelSphere_FillHit(hit, entry, matrix, &point, &centre, reach);
        OffsetHit(hit, to);
    }
    return 1;
}

// 0x822DCE60
int32_t ModelSphere_CastSphere(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, float radius,
                         CastHit* hit)
{
    const float margin = ColumnScale(*inverse) * radius;
    Vec4 point, centre;
    float reach;
    if (!CastSphere(entry, matrix, inverse, bones, from, to, margin, &point, &centre, &reach))
        return 0;
    if (hit)
    {
        point = OntoSphere(point, centre, reach, margin);
        ModelSphere_FillHit(hit, entry, matrix, &point, &centre, reach);
    }
    return 1;
}

// 0x822DD0D8
int32_t ModelSphere_CastSphereAll(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* from, Vec4* to, float radius, Array** hits)
{
    const float margin = ColumnScale(*inverse) * radius;
    Vec4 point, centre;
    float reach;
    if (!CastSphere(entry, matrix, inverse, bones, from, to, margin, &point, &centre, &reach))
        return 0;
    if (hits)
    {
        CastHit* const hit = PushHit(hits);
        point = OntoSphere(point, centre, reach, margin);
        ModelSphere_FillHit(hit, entry, matrix, &point, &centre, reach);
        OffsetHit(hit, to);
    }
    return 1;
}

// 0x822DD5D0. The hit keeps the point asked about, not one on the sphere.
int32_t ModelSphere_OverlapSphere(const uint8_t* entry, const Matrix44* matrix, const Matrix44* inverse,
                         const EntityBones* bones, const Vec4* point, float radius, Array** hits)
{
    const Vec4 local = TransformPoint(*point, *inverse);
    const float margin = ColumnScale(*inverse) * radius;
    Vec4 centre;
    const float reach = ModelSphere_GetCentreAndRadius(entry, nullptr, bones, &centre);
    if (reach == 0.0f)
        return 0;
    const Vec4 offset = Sub(local, centre);
    if (Dot3(offset, offset) > (margin + reach) * (margin + reach))
        return 0;
    if (hits)
        ModelSphere_FillHit(PushHit(hits), entry, matrix, &local, &centre, reach);
    return 1;
}

// 0x822DC410
int32_t ModelSphereList_CastRay(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, uint32_t mask,
                            const uint8_t* masks, CastHit* hit)
{
    if (CastTooShort(from, to))
        return 0;
    const int32_t any = RunSpheres(list, mask, masks, [&](const uint8_t* entry) {
        return ModelSphere_CastRay(entry, matrix, inverse, bones, from, to, hit);
    });
    if (any && hit)
        OffsetHit(hit, to);
    return any;
}

// 0x822DC570
int32_t ModelSphereList_CastRayAll(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, uint32_t mask,
                            const uint8_t* masks, Array** hits)
{
    if (CastTooShort(from, to))
        return 0;
    return RunSpheres(list, mask, masks, [&](const uint8_t* entry) {
        return ModelSphere_CastRayAll(entry, matrix, inverse, bones, from, to, hits);
    });
}

// 0x822DC698
int32_t ModelSphereList_CastSphere(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                            const EntityBones* bones, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                            const uint8_t* masks, CastHit* hit)
{
    if (CastTooShort(from, to))
        return 0;
    const int32_t any = RunSpheres(list, mask, masks, [&](const uint8_t* entry) {
        return ModelSphere_CastSphere(entry, matrix, inverse, bones, from, to, radius, hit);
    });
    if (any && hit)
        OffsetHit(hit, to);
    return any;
}

// 0x822DC810
int32_t ModelSphereList_CastSphereAll(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                             const EntityBones* bones, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                             const uint8_t* masks, Array** hits)
{
    if (CastTooShort(from, to))
        return 0;
    return RunSpheres(list, mask, masks, [&](const uint8_t* entry) {
        return ModelSphere_CastSphereAll(entry, matrix, inverse, bones, from, to, radius, hits);
    });
}

// 0x822DC948
int32_t ModelSphereList_OverlapSphere(const uint8_t* list, const Matrix44* matrix, const Matrix44* inverse,
                             const EntityBones* bones, const Vec4* point, float radius, uint32_t mask,
                             const uint8_t* masks, Array** hits)
{
    return RunSpheres(list, mask, masks, [&](const uint8_t* entry) {
        return ModelSphere_OverlapSphere(entry, matrix, inverse, bones, point, radius, hits);
    });
}

// 0x822AFE28
bool avatar_IsOutOfRayReach(const Entity* entity, const Vec4* from, const Vec4* to)
{
    return avatar_IsOutOfSphereCastReach(entity, from, to, 0.0f);
}

// 0x822AFED0
bool avatar_IsOutOfSphereCastReach(const Entity* entity, const Vec4* from, const Vec4* to, float radius)
{
    const Vec4 middle = Add(Scale(Sub(*to, *from), 0.5f), *from);
    const Vec4 half = Sub(*from, middle);
    const Vec4 offset = Sub(entity->position, middle);
    const float reach =
        entity->modelScale * entity->sphereRadius * entity->scaleZ + std::sqrt(Dot3(half, half)) + radius;
    return Dot3(offset, offset) > reach * reach;
}

// 0x822B0150
int32_t avatar_CastRay(Entity* entity, const Vec4* from, Vec4* to, uint32_t mask, CastHit* hit)
{
    const uint8_t* const list = SphereList(entity);
    const uint32_t allowed = static_cast<uint32_t>(entity->queryMask) & mask;
    if (!list || !allowed || avatar_IsOutOfRayReach(entity, from, to))
        return 0;
    return ModelSphereList_CastRay(list, &entity->transform, &entity->inverseTransform, BoneSlot(entity), from, to, allowed,
                               SphereMasks(entity), hit);
}

// 0x822B0230
int32_t avatar_CastRayAll(Entity* entity, const Vec4* from, Vec4* to, uint32_t mask, Array** hits)
{
    const uint8_t* const list = SphereList(entity);
    const uint32_t allowed = static_cast<uint32_t>(entity->queryMask) & mask;
    if (!list || !allowed || avatar_IsOutOfRayReach(entity, from, to))
        return 0;
    return ModelSphereList_CastRayAll(list, &entity->transform, &entity->inverseTransform, BoneSlot(entity), from, to, allowed,
                               SphereMasks(entity), hits);
}

// 0x822AFF80
int32_t avatar_CastSphere(Entity* entity, const Vec4* from, Vec4* to, float radius, uint32_t mask,
                     CastHit* hit)
{
    const uint8_t* const list = SphereList(entity);
    const uint32_t allowed = static_cast<uint32_t>(entity->queryMask) & mask;
    if (!list || !allowed || avatar_IsOutOfSphereCastReach(entity, from, to, radius))
        return 0;
    return ModelSphereList_CastSphere(list, &entity->transform, &entity->inverseTransform, BoneSlot(entity), from, to, radius, allowed,
                               SphereMasks(entity), hit);
}

// 0x822B0068
int32_t avatar_CastSphereAll(Entity* entity, const Vec4* from, Vec4* to, float radius, uint32_t mask, Array** hits)
{
    const uint8_t* const list = SphereList(entity);
    const uint32_t allowed = static_cast<uint32_t>(entity->queryMask) & mask;
    if (!list || !allowed || avatar_IsOutOfSphereCastReach(entity, from, to, radius))
        return 0;
    return ModelSphereList_CastSphereAll(list, &entity->transform, &entity->inverseTransform, BoneSlot(entity), from, to, radius, allowed,
                                SphereMasks(entity), hits);
}

// 0x822B0310
int32_t avatar_OverlapSphere(Entity* entity, const Vec4* point, float radius, uint32_t mask, Array** hits)
{
    const uint8_t* const list = SphereList(entity);
    const uint32_t allowed = static_cast<uint32_t>(entity->queryMask) & mask;
    if (!list || !allowed)
        return 0;
    const Vec4 offset = Sub(entity->position, *point);
    const float reach = entity->sphereRadius * entity->scaleZ * entity->modelScale + radius;
    if (Dot3(offset, offset) > reach * reach)
        return 0;
    return ModelSphereList_OverlapSphere(list, &entity->transform, &entity->inverseTransform, BoneSlot(entity), point, radius, allowed,
                                SphereMasks(entity), hits);
}

// 0x82211440
const ModelTextureBounds* RenderGraph_GetTextureBounds(const RenderGraph* graph, int32_t index)
{
    return reinterpret_cast<const ModelTextureBounds*>(Caff_Pointer(graph->textureBounds)) + index;
}

// 0x82BC37F0
float Texture_GetDistanceForMips(float scale, float levels, float texelScale)
{
    return Math_Sqrt(scale / (Math_PowEstimate(4.0f, levels - 1.0f) * texelScale));
}

// 0x829FB280
float Math_PowEstimate(float base, float exponent)
{
    constexpr float kLimit = 127.0f; // past the largest and the smallest power of 2 a float holds
    constexpr float kLog2Terms[9] = {-0.0088746967f, 0.050277509f, -0.13453425f, 0.23923166f, -0.34599602f,
                                     0.47832355f,    -0.72111464f, 1.4426868f,   0.00000004886358f};
    constexpr float kExp2Terms[6] = {0.0018951073f, 0.0089462148f, 0.055863284f,
                                     0.24014077f,   0.69315463f,   0.99999988f};

    const auto whole = static_cast<int32_t>(exponent);
    if (base == 0.0f || (base < 0.0f && exponent != static_cast<float>(whole)))
    {
        if (exponent < 0.0f)
            return std::numeric_limits<float>::max();
        return exponent == 0.0f ? 1.0f : 0.0f;
    }

    const auto bits = std::bit_cast<uint32_t>(base);
    const float t = std::bit_cast<float>((bits & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
    float log2 = 0.0f;
    for (const float term : kLog2Terms)
        log2 = log2 * t + term;
    const float power = (log2 + static_cast<float>(static_cast<int32_t>(bits >> 23 & 0xFF) - 127)) * exponent;
    if (power <= -kLimit)
        return 0.0f;
    if (power >= kLimit)
        return std::numeric_limits<float>::max();

    const auto shift = static_cast<int32_t>(power);
    const float rest = power - static_cast<float>(shift);
    float value = 1.0f;
    if (rest != 0.0f)
    {
        value = 0.0f;
        for (const float term : kExp2Terms)
            value = value * rest + term;
        value = std::clamp(value, 0.5f, 1.9999999f);
    }
    if (std::signbit(base) && (whole & 1))
        value = -value;
    return std::bit_cast<float>(std::bit_cast<uint32_t>(value) + (static_cast<uint32_t>(shift) << 23));
}

// 0x82227628
WorldDrawEntry* avatar_AddToDrawList(Entity* entity, void* const* localPlayers, WorldDrawList* list)
{
    return entity->model ? Entity_AddToDrawList(entity, localPlayers, list) : nullptr;
}

// 0x82219FD8. The flags it's drawn with come from its drawFlags and which viewports it's shown, faded or looked from
// in.
WorldDrawEntry* Entity_AddToDrawList(Entity* entity, void* const* localPlayers, WorldDrawList* list)
{
    WorldDrawEntry* const entry = WorldDrawList_AddEntry(list);
    entry->model = reinterpret_cast<ModelInstance*>(entity->model);
    *entry->frames = entity->transform;
    Entity_GetDrawSphere(entity, &entry->center, &entry->radius);
    const Vec4 tint = Entity_GetColour(entity);
    entry->color[0] = tint.x;
    entry->color[1] = tint.y;
    entry->color[2] = tint.z;
    entry->color[3] = tint.w;

    const float opacity = entity->firstOpacity - entity->secondOpacity >= 0.0f ? entity->secondOpacity : entity->firstOpacity;
    const int32_t faded[2] = {entity->isFadedFirst, entity->isFadedSecond};
    for (int viewport = 0; viewport < 2; ++viewport)
    {
        uint32_t flags = entity->drawFlags;
        if (entity->hiddenCount || !entity->isShownInSlot[viewport])
            flags |= 0x400;
        if (faded[viewport])
        {
            entry->color[3] = opacity;
            flags |= 0x820;
        }
        if (entity == localPlayers[viewport])
            flags |= 0x8000;
        if (entity->onlyCamera && g_viewportCameras[viewport] == entity->onlyCamera)
            flags |= 0x100000;
        entry->flags[viewport] = flags;
    }
    return entry;
}
