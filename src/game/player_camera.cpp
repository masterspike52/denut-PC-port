#include "game/player_camera.h"

#include <cmath>
#include <cstring>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/challenges.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/world_query.h"
#include "libraries/havok.h"

namespace
{
constexpr int32_t kCameraModeAction = 10;  // made anew each time it is asked for
constexpr int32_t kCameraModeReplay = 20;  // dword_82E28D60, set by the static initialiser 0x82CF15D8
constexpr int32_t kCameraModeCount = 26;
constexpr int32_t kBrawlObjectType = 385;  // as mp_objectives names it
constexpr int kPadKindUser = 3;
constexpr uint32_t kFlagCameraXFlip = 0x3E;   // Player_SetFlag's set 1; flips the camera stick's x
constexpr int kCameraDistanceCounter = 5;     // the profile's game state counter that picks the distance
constexpr uint32_t kStickButton = 0x80;       // the right stick's press
constexpr int32_t kLevelScriptEvent51 = 51;   // replay event 51: the camera's new target
constexpr float kReplayStep = 0.04f;          // flt_821004F4
constexpr float kJumpDistance = 30.0f;        // flt_821024E0
constexpr float kFlickTime = 0.4f;            // flt_82100528
constexpr float kFlickReset = 10.0f;          // flt_821089C0
constexpr float kSmallVolume = 1500.0f;       // flt_82DA2870
constexpr float kCastTolerance = 0x1p-23f;    // flt_82109800
constexpr float kFarDistance = 0x1.FFFFDCp+127f; // flt_82109980
constexpr uint32_t kQueryLayer = 16;
constexpr uint32_t kProbeLayers = 0x2014E03E;
constexpr uint32_t kProbeMaterials = 4;
constexpr uint32_t kProbeExcluded = 0x5044000;
constexpr uint32_t kMaterialExcludable = 0xFEF1BFFF;
constexpr uint32_t kMaterialRequired = 0x10E4000;
constexpr uint32_t kPropertySkippedNear = 8228; // skipped when the target has type 385 and is inside its box
constexpr uint32_t kPropertySmall = 8209;       // uses the probe's minSmallVolume for the smallest volume
constexpr uint32_t kPropertyNoCamera = 8203;    // never blocks the camera
constexpr int32_t kShapeTriangle = 4;
constexpr int32_t kShapeBvTree = 11;
constexpr int32_t kShapeExtendedMesh = 15;

// off_82D9CCB8, the modes' names in the camera's mode table.
constexpr const char* kCameraModeNames[kCameraModeCount] = {
    "cameraMode_Null",    "cameraMode_String", "cameraMode_Chase",       "cameraMode_Flight",
    "cameraMode_Editor",  "cameraMode_Polar",  "cameraMode_VehicleFree", "cameraMode_Pan",
    "cameraMode_Hover",   "cameraMode_Swim",   "cameraMode_Action",      "cameraMode_Debug",
    "cameraMode_Jump",    "cameraMode_Water",  "cameraMode_LedgeGrab",   "cameraMode_Turret",
    "cameraMode_JumpInVehicle", "cameraMode_Tracking", "cameraMode_Carry", "cameraMode_TightRope",
    "cameraMode_Replay",  "cameraMode_Fall",   "cameraMode_JumpOutOfVehicle", "cameraMode_CloseUp",
    "cameraMode_ClimbPole", "cameraMode_Floating"};

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// a + d * t on all four lanes, as vmaddfp.
Vec4 MulAdd(const Vec4& d, float t, const Vec4& a)
{
    return Vec4{d.x * t + a.x, d.y * t + a.y, d.z * t + a.z, d.w * t + a.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

float Fsel(float a, float b, float c)
{
    return a >= 0.0f ? b : c;
}

GameWorld* CurrentWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

// The world's first enclosedAreaSegments entry with the key, or null.
EnclosedAreaSegment* FindSegment(GameWorld* world, const void* key)
{
    auto* const end = InlineArray_End<EnclosedAreaSegment>(world->enclosedAreaSegments);
    for (auto* entry = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments); entry < end; ++entry)
    {
        if (entry->owner == key)
            return entry;
    }
    return nullptr;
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

bool MaterialPasses(uint32_t flags, uint32_t mask, uint32_t exclude)
{
    if (!(mask & flags))
        return false;
    if ((exclude & kMaterialExcludable) && (exclude & flags))
        return false;
    return !(flags & kMaterialRequired) || (flags & ~exclude & kMaterialRequired);
}

// The shapes a hit is recorded off as a point: types 2 and 3, 5 to 7, 12 and 13.
bool PointShape(int32_t type)
{
    return (type >= 2 && type <= 3) || (type >= 5 && type <= 7) || (type >= 12 && type <= 13);
}

// Whether point less margin to point plus margin lies in [min, max] on x, y and z.
bool FitsBox(const Vec4& min, const Vec4& max, const Vec4& low, const Vec4& high, float margin)
{
    return low.x - margin >= min.x && low.y - margin >= min.y && low.z - margin >= min.z &&
           max.x >= high.x + margin && max.y >= high.y + margin && max.z >= high.z + margin;
}

void ResetSkipped(PlayerCameraProbe* probe)
{
    probe->skippedEntities.end = probe->skippedEntities.data;
    probe->skippedEntities.count = 0;
}

// What DataRef_helper_822BE820 copies into a hit record whole: CastHit's 0x30 to 0x70.
struct ProbeHitShape
{
    int32_t shapeKind = 0; // 0x00, the record's
    int32_t unk04 = 0;
    int32_t unk08 = 0;
    Vec4 points[3]{};   // 0x10, the record's shapePoints; a point hit leaves the third unset on the Xbox
};

// 0x822BE820. Fills the probe's hit record and adds the hit to hits.
int32_t DataRef_helper_822BE820(PlayerCameraProbe* probe, CastHit* hit, Entity* userData, void* entity,
                                uint8_t material, uint32_t flags, const ProbeHitShape& shape, const Vec4& point,
                                const Vec4& normal)
{
    hit->surface = material;
    hit->surfaceFlags = flags;
    hit->position = point;
    hit->unk20 = 0;
    hit->normal = normal;
    hit->shapeKind = shape.shapeKind;
    hit->unk34 = shape.unk04;
    hit->unk38 = shape.unk08;
    hit->shapePoints[0] = shape.points[0];
    hit->shapePoints[1] = shape.points[1];
    hit->shapePoints[2] = shape.points[2];
    hit->body = entity;
    hit->isHit = 1;
    hit->entity = userData;
    Vec4* const entry = static_cast<Vec4*>(InlineArray_Push(&probe->hits));
    entry[0] = point;
    entry[1] = normal;
    return 1;
}

// The ray collector the probe casts with; vtable off_82000C3C.
class ProbeRayCollector final : public HavokRayHitCollector
{
public:
    void vf0(const HavokCdBody* body, const HavokRayHit* hit) override;

    Vec4 from{};                        // 0x10, from
    Vec4 to{};                          // 0x20, to
    uint32_t includedFlags = 0;         // 0x30, the material flags it takes
    uint32_t excludedFlags = 0;         // 0x34, those it excludes
    PlayerCameraProbe* probe = nullptr; // 0x38
    int32_t hasHit = 0;                 // 0x40, set on a hit
};

// The sweep and overlap collector the probe casts with; vtable off_82000C60.
class ProbeCastCollector final : public HavokCdPointCollector
{
public:
    void vf1(const HavokCdPoint* point) override;

    uint32_t includedFlags = 0;         // 0x10, the material flags it takes
    uint32_t excludedFlags = 0;         // 0x14, those it excludes
    int32_t unk1C = 0;                  // 0x1C
    int32_t unk20 = 0;                  // 0x20
    uint8_t hasHit = 0;                 // 0x24, set on a hit
    PlayerCameraProbe* probe = nullptr; // 0x30
    int32_t unk34 = 0;                  // 0x34, cameraModeGame_util_822BE988's unk
    Vec4 direction{};                   // 0x40, to less from
    Vec4 from{};                        // 0x50, from
    Vec4 to{};                          // 0x60, to
};

// 0x821C73D8. Records the nearest hit the probe lets block it: a point off most shapes, or an extended mesh's
// triangle whose material passes (its corners untransformed).
void ProbeRayCollector::vf0(const HavokCdBody* body, const HavokRayHit* hit)
{
    void* const entity = RootEntity(body);
    if (!entity || !(hit->hitFraction < earlyOutFraction))
        return;
    const int32_t type = BodyShapeType(body);
    auto* const userData = static_cast<Entity*>(HavokEntity_UserData(entity));
    const float t = hit->hitFraction;
    const float s = 1.0f - t;
    const Vec4 point{t * to.x + s * from.x, t * to.y + s * from.y, t * to.z + s * from.z,
                     t * to.w + s * from.w};
    if (!hkpWorldRayCaster_util(probe, userData, entity))
        return;
    CastHit* const record = &probe->hit;
    if (type == kShapeTriangle)
    {
        const void* const mesh = HavokCdBody_Shape(HavokCdBody_Parent(body));
        if (HavokShape_Type(mesh) != kShapeExtendedMesh)
            return;
        const HavokMeshMaterial* const material = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
        // Written before the material is tested, as on the Xbox.
        record->surface = material->surface;
        record->unk20 = 0;
        record->surfaceFlags = material->flags;
        if (!MaterialPasses(material->flags, includedFlags, excludedFlags))
            return;
        hasHit = 1;
        earlyOutFraction = t;
        record->unk34 = 64;
        record->unk38 = 1;
        record->shapeKind = 0;
        const Vec4* const corners = HavokTriangleShape_Vertices(HavokCdBody_Shape(body));
        record->shapePoints[0] = corners[0];
        record->shapePoints[1] = corners[1];
        record->shapePoints[2] = corners[2];
        record->position = point;
        record->normal = hit->normal;
    }
    else if (PointShape(type))
    {
        record->position = point;
        record->normal = hit->normal;
        record->surfaceFlags = 4;
        record->surface = 0;
        record->unk20 = 0;
        record->shapeKind = 5;
        record->unk34 = 64;
        record->unk38 = 1;
        record->shapePoints[0] = record->position;
        record->shapePoints[1] = record->normal;
        hasHit = 1;
        earlyOutFraction = t;
    }
    else
    {
        return;
    }
    record->entity = userData;
    record->body = entity;
    record->isHit = 1;
}

// 0x821F3DB8 (DataRef_82000C64). Records every hit the probe lets block it, a triangle's corners in world space;
// once one is recorded, each later point it is shown pulls the cast's distance in.
void ProbeCastCollector::vf1(const HavokCdPoint* point)
{
    const HavokCdBody* const body = point->hitBody;
    const int32_t type = BodyShapeType(body);
    void* const entity = RootEntity(body);
    if (!entity)
        return;
    auto* const userData = static_cast<Entity*>(HavokEntity_UserData(entity));
    if (!hkpWorldRayCaster_util(probe, userData, entity))
        return;
    CastHit* const record = &probe->hit;
    ProbeHitShape shape;
    uint8_t material = 0;
    uint32_t flags = 4;
    bool take = false;
    if (type == kShapeTriangle)
    {
        const void* const parent = HavokCdBody_Shape(HavokCdBody_Parent(body));
        const int32_t parentType = HavokShape_Type(parent);
        const void* mesh = nullptr;
        if (parentType == kShapeBvTree)
            mesh = HavokShape_Vf5Mesh(parent);
        else if (parentType == kShapeExtendedMesh)
            mesh = parent;
        if (mesh)
        {
            const HavokMeshMaterial* const found = hkpExtendedMeshShape_getMeshMaterial(mesh, HavokCdBody_ShapeKey(body));
            if (MaterialPasses(found->flags, includedFlags, excludedFlags))
            {
                Matrix44 transform;
                Rope_util_8234AB60(&transform, entity);
                const Vec4* const corners = HavokTriangleShape_Vertices(HavokCdBody_Shape(body));
                for (int i = 0; i < 3; ++i)
                    hkVector4_setTransformedPos(&shape.points[i], &transform, &corners[i]);
                shape.shapeKind = 0;
                material = found->surface;
                flags = found->flags;
                take = true;
            }
        }
    }
    else if (PointShape(type))
    {
        shape.shapeKind = 5;
        shape.points[0] = point->position;
        shape.points[1] = point->normal;
        take = true;
    }
    if (take)
    {
        shape.unk04 = 64;
        shape.unk08 = 1;
        hasHit = static_cast<uint8_t>(DataRef_helper_822BE820(probe, record, userData, entity, material, flags, shape,
                                                             point->position, point->normal));
    }
    if (hasHit)
        earlyOutDistance = point->normal.w;
}
} // namespace

// 0x82368170
float Math_EaseInOutSine(float t)
{
    return (Math_Sin_8221C130(t * 3.1415927f - 1.5707964f) + 1.0f) * 0.5f;
}

// 0x821B42B8. The right stick's x past its 0.1 dead zone, rescaled to reach 1 and flipped for the user's setting.
float Pad_GetCameraStickX(WorldPad* pad)
{
    const float x = pad->state.samples[pad->state.latestIndex].rightX;
    if (std::fabs(x) <= 0.1f)
        return 0.0f;
    float value = -x;
    if (pad->kind == kPadKindUser)
    {
        const Profile* const user = pad->getProfile(pad);
        const bool flip = (user->globalFlags->data[kFlagCameraXFlip >> 3] & (1 << (kFlagCameraXFlip & 7))) != 0;
        value *= flip ? -1.0f : 1.0f;
    }
    const float magnitude = std::fabs(value);
    if (magnitude <= 0.1f)
        return 0.0f;
    return (magnitude - 0.1f) * 1.1111112f * Fsel(value, 1.0f, -1.0f);
}

// 0x821B4128. Without a pad the timers run twice, as on the Xbox.
int32_t entityMindPlayer_util_helper(PlayerCameraStick* stick, WorldPad* pad, float dt)
{
    float x;
    if (pad)
    {
        x = Pad_GetCameraStickX(pad);
    }
    else
    {
        x = 0.0f;
        stick->sinceRight += dt;
        stick->sinceLeft += dt;
        stick->flick = 0;
        stick->pushedTime += dt;
    }
    stick->flick = 0;
    const float held = stick->pushedTime;
    if (std::fabs(x) >= 0.5f)
    {
        stick->pushedTime = held + dt;
    }
    else
    {
        if (held < kFlickTime && stick->sinceLeft < held)
        {
            stick->flick = 1;
            stick->sinceLeft = kFlickReset;
        }
        else if (held < kFlickTime && stick->sinceRight < held)
        {
            stick->flick = -1;
            stick->sinceRight = kFlickReset;
        }
        else if (held > kFlickTime)
        {
            stick->flick = 2;
        }
        stick->pushedTime = std::fabs(x) >= 0.1f ? held + dt : 0.0f;
    }
    stick->sinceLeft = x >= -0.9f ? stick->sinceLeft + dt : 0.0f;
    stick->sinceRight = x <= 0.9f ? stick->sinceRight + dt : 0.0f;
    return stick->flick;
}

// 0x822BDE00
void cameraModeString_util(const Vec4* from, const Vec4* to, Vec4* rotation)
{
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, Sub(*to, *from));
    const float angles[3] = {-pitch, yaw + 3.1415927f, 0.0f};
    *rotation = Quat_Normalize(Quat_FromEuler(angles));
}

// 0x82216F80. The entity's box in world space, w 0.
void Common_util_82216F80(void* entity, Vec4* min, Vec4* max)
{
    Matrix44 transform;
    Rope_util_8234AB60(&transform, entity);
    Vec4 aabb[2];
    HavokShape_GetAabb(HavokEntity_Shape(entity), &transform, 0.0f, aabb);
    *min = Vec4{aabb[0].x, aabb[0].y, aabb[0].z, 0.0f};
    *max = Vec4{aabb[1].x, aabb[1].y, aabb[1].z, 0.0f};
}

// 0x821C7690. Fixed and keyframed bodies block unless marked; a moving one must be big enough, not the probe's
// alsoSkipped and far enough from the target.
bool hkpWorldRayCaster_util(PlayerCameraProbe* probe, Entity* userData, void* entity)
{
    Vec4 min;
    Vec4 max;
    Common_util_82216F80(entity, &min, &max);
    if (!userData)
        return false;
    auto* const end = InlineArray_End<Entity*>(probe->skippedEntities);
    for (auto* it = InlineArray_Begin<Entity*>(probe->skippedEntities); it < end; ++it)
    {
        if (*it == userData || *it == entity)
            return false;
    }
    const Vec4 size = Sub(max, min);
    if (userData->tag == kBrawlObjectType)
        return false;
    const uint8_t motion = HavokEntity_MotionType(entity);
    if (motion != 7 && motion != 6)
    {
        if (!userData->collidesCount)
            return false;
        if (probe->alsoSkipped && userData == probe->alsoSkipped)
            return false;
        if (userData->isHeld)
            return false;
        const float volume = size.z * size.y * size.x;
        if (probe->targetIsBrawler)
        {
            const Vec4& p = probe->skippedPoint;
            const bool inside = max.x >= p.x && max.y >= p.y && max.z >= p.z && p.x >= min.x && p.y >= min.y &&
                                p.z >= min.z;
            if (inside && volume < kSmallVolume)
                return false;
            if (HavokEntity_HasProperty(entity, kPropertySkippedNear))
                return false;
        }
        const float smallest = HavokEntity_HasProperty(entity, kPropertySmall) ? probe->minSmallVolume : probe->minVolume;
        if (volume < smallest)
            return false;
        const Vec4 offset = Sub(probe->targetPosition, HavokEntity_Position(entity));
        if (!probe->ignoresSkipDistance && Dot3(offset, offset) < probe->skipDistance * probe->skipDistance)
            return false;
    }
    return !HavokEntity_HasProperty(entity, kPropertyNoCamera);
}

// 0x822BF768. Whether the cast, grown by the radius, fits the phantom's box.
bool cameraModeGame_util_helper(const PlayerCameraProbe* probe, const Vec4* to, float radius, const Vec4& from)
{
    if (!probe->phantom || !probe->usesPhantom || radius == 0.0f)
        return false;
    Vec4 low = from;
    Vec4 high = from;
    if (to)
    {
        low = Vec4{std::fmin(from.x, to->x), std::fmin(from.y, to->y), std::fmin(from.z, to->z), 0.0f};
        high = Vec4{std::fmax(from.x, to->x), std::fmax(from.y, to->y), std::fmax(from.z, to->z), 0.0f};
    }
    return FitsBox(probe->phantomLow, probe->phantomHigh, low, high, radius);
}

// 0x822BE988. frontHit is set when the hit faces the cast (or the cast has no length); with blockingOnly only such a
// hit counts. hitPoint gets where a sweep stops.
int32_t cameraModeGame_util_822BE988(PlayerCameraProbe* probe, const Vec4* to, int32_t blockingOnly, Vec4* hitPoint,
                                     int32_t* frontHit, int32_t unk, float radius, const Vec4& from)
{
    GameWorld* const world = probe->world;
    if (!world || !probe->isEnabled)
        return 0;
    WorldPhysics* const block = &world->physics;
    void* const physics = block->havokWorld;
    probe->hits.end = probe->hits.data;
    probe->hits.count = 0;
    Vec4 result = to ? *to : from;
    if (radius < 0.0f)
        radius = probe->radius;
    const bool phantom = cameraModeGame_util_helper(probe, to, radius, from);
    const Vec4* const extents = HavokWorld_BroadPhaseBox(physics);
    if (!FitsBox(extents[0], extents[1], from, from, radius))
        return 0;
    if (to && !FitsBox(extents[0], extents[1], *to, *to, radius))
        return 0;
    if (probe->target)
        *static_cast<Entity**>(InlineArray_Push(&probe->skippedEntities)) = probe->target;
    if (probe->followed)
        *static_cast<Entity**>(InlineArray_Push(&probe->skippedEntities)) = probe->followed;
    hkpGroupFilter_SetLayer16Collisions(block, kProbeLayers);

    int32_t found;
    if (radius == 0.0f && to)
    {
        ProbeRayCollector collector;
        collector.earlyOutFraction = 1.0f;
        collector.from = from;
        collector.to = *to;
        collector.includedFlags = kProbeMaterials;
        collector.excludedFlags = kProbeExcluded;
        collector.probe = probe;
        collector.hasHit = 0;
        HavokRayCastInput input;
        input.from = from;
        input.to = *to;
        input.usesFilterInfo = true;
        input.filterInfo = kQueryLayer;
        if (phantom)
            hkpAabbPhantom_CastRayWithCollector(probe->phantom, &input, &collector);
        else
            hkpWorld_CastRay(physics, &input, &collector);
        found = collector.hasHit;
        if (found && hitPoint)
            result = probe->hit.position;
    }
    else
    {
        HavokSphereShape sphere;
        hkpSphereShape_ctor_8292ACF0(&sphere, radius);
        Matrix44 transform{};
        transform.r[0].x = 1.0f;
        transform.r[1].y = 1.0f;
        transform.r[2].z = 1.0f;
        transform.r[3] = from;
        HavokCollidable collidable;
        hkpCollidable_ctor(&collidable, &sphere, &transform, 0);
        HavokCollidable_SetFilterInfo(&collidable, kQueryLayer);
        const Vec4 target = to ? *to : from;
        ProbeCastCollector collector;
        collector.earlyOutDistance = kFarDistance;
        collector.includedFlags = kProbeMaterials;
        collector.excludedFlags = kProbeExcluded;
        collector.probe = probe;
        collector.unk34 = unk;
        collector.direction = Sub(target, from);
        collector.from = from;
        collector.to = target;
        if (to)
        {
            HavokLinearCastInput input;
            input.endPosition = *to;
            input.maxExtraPenetration = kCastTolerance;
            input.startTolerance = kCastTolerance;
            if (phantom)
                hkpAabbPhantom__linearCast(probe->phantom, &collidable, &input, &collector, &collector);
            else
                hkpWorldLinearCaster_dtor(physics, &collidable, &input, &collector, &collector);
        }
        else
        {
            hkpWorld__getClosestPoints(physics, &collidable, &collector);
        }
        found = collector.hasHit;
        if (found && to)
            result = MulAdd(Sub(*to, from), Fsel(-collector.earlyOutDistance, 0.0f, collector.earlyOutDistance), from);
    }

    int32_t front = 0;
    if (found)
    {
        probe->hitPoint = probe->hit.position;
        if (to)
        {
            const Vec4 delta = Sub(*to, from);
            if (Dot3(banjoactorBody_util_82264788(&probe->hit), delta) < 0.0f || Dot3(delta, delta) == 0.0f)
                front = 1;
        }
    }
    if (blockingOnly && found && !front)
        found = 0;
    if (frontHit)
        *frontHit = front;
    if (hitPoint && to)
        *hitPoint = result;
    ResetSkipped(probe);
    return found;
}

// 0x822BEE50. Whether the probe touches something at the point: a sphere there hits something within its radius, or
// what lies between it and castTarget faces away.
bool cameraModeGame_util_822BEE50(PlayerCameraProbe* probe, const Vec4& point)
{
    if (!probe->world || !probe->isEnabled)
        return false;
    if (cameraModeGame_util_822BE988(probe, nullptr, 0, nullptr, nullptr, 0, -1.0f, point) &&
        !(Length3(Sub(probe->hitPoint, point)) > probe->radius))
        return true;
    int32_t frontHit = 0;
    if (!cameraModeGame_util_822BE988(probe, &probe->castTarget, 0, nullptr, &frontHit, 0, -1.0f, point))
        return false;
    return frontHit == 0;
}

// 0x822C10A8. Makes the mode's object from its params unless the current one can stay for them; 1 when made.
int32_t entityMindPlayer_util_helper_822C10A8(PlayerCamera* camera, int32_t mode)
{
    const char* const name = kCameraModeNames[mode];
    CameraObjParams* params = nullptr;
    for (int32_t i = 0; i < camera->modeCount; ++i)
    {
        if (std::strcmp(camera->modeTable[i].name, name) != 0)
            continue;
        params = static_cast<CameraObjParams*>(Asset_AllocCopy(&camera->modeTable[i].paramsId));
        Object* const current = camera->modeObject;
        if (current && params && ObjectTypes_Find(ObjCreateParams_ClassName(params)) == current->type &&
            mode != kCameraModeAction &&
            static_cast<const CameraObjClass*>(current->objectClass)->applyParams(camera, current, params))
        {
            Mem_Free(params);
            return 0;
        }
        break;
    }
    if (camera->modeObject)
    {
        Object_DestroyAndFree(camera->modeObject);
        camera->modeObject = nullptr;
    }
    if (!params)
        return 0;
    params->camera = Caff_Address(camera);
    camera->isBlending = camera->distance != 2 && !camera->viewJumped;
    camera->modeObject = Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr);
    Mem_Free(params);
    return 1;
}

// 0x822C1240. Applies the view to the camera, turned further by its angles, and keeps it as appliedView.
void entityMindPlayer_util_helper_822C1240(PlayerCamera* camera, const PlayerCameraView* view)
{
    camera->camera.position = view->position;
    const Vec4 rotation = Quat_Multiply(view->rotation, Quat_Normalize(Quat_FromEuler(view->extraAngles)));
    Common_util_821B8DF8(&camera->camera, &rotation);
    camera->camera.velocity = view->velocity;
    camera->camera.lookAt = view->lookAt;
    camera->appliedView = *view;
}

// 0x822C1798. Eases modeView from blendStart over the first second of the mode; a position where the
// probe touches something ends the blend.
void entityMindPlayer_util_helper_822C1798(PlayerCamera* camera)
{
    float t = Fsel(camera->modeTime, camera->modeTime, 0.0f);
    t = Fsel(t - 1.0f, 1.0f, t);
    const float s = Math_EaseInOutSine(t);
    const Vec4 position = MulAdd(Sub(camera->modeView.position, camera->blendStart.position), s, camera->blendStart.position);
    if (cameraModeGame_util_822BEE50(&camera->probe, position))
        camera->isBlending = 0;
    camera->modeView.position = position;
    camera->modeView.rotation = Quat_Slerp(camera->blendStart.rotation, camera->modeView.rotation, s);
}

// 0x822C1928. Takes the distance from the user's setting when the target changes between type 385 and others.
void entityMindPlayer_util_helper_822C1928(PlayerCamera* camera, WorldPad* pad)
{
    const bool brawl = camera->target->tag == kBrawlObjectType;
    if ((!camera->targetIsBrawler && brawl) || (!camera->targetIsNotBrawler && !brawl))
    {
        int32_t setting = 0;
        if (pad && pad->kind == kPadKindUser)
            setting = pad->getProfile(pad)->counters[kCameraDistanceCounter];
        uint32_t distance = 16;
        if (setting == 1)
            distance = 8;
        else if (setting == 2)
            distance = 32;
        camera->userDistance = distance;
    }
    camera->targetIsBrawler = brawl;
    camera->targetIsNotBrawler = !brawl;
}

// 0x82528EA8. Records the target with the level script when the camera is the first player's.
void entityMindPlayer_util_helper_82528EA8(PlayerCamera* camera, Entity* target)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay || !g_session.hasFirstPlayer)
        return;
    if (g_viewportCameras[Player_SlotFromController(g_session.players[0])] != &camera->camera)
        return;
    if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, target, 0))
    {
        const uint32_t event[4] = {entry->id};
        script->recorder->vf4(script, kLevelScriptEvent51, event);
    }
}

// 0x82265A00. Whether the camera is under the water, or inside its group's box when the group's entry asks for it.
bool entityMindPlayer_util_helper_82265A00(GameWorld* world, const PlayerCamera* camera)
{
    if (camera->cameraOverWater && camera->cameraWaterHeight > camera->appliedView.position.y)
        return true;
    const EnclosedAreaSegment* const segment = FindSegment(world, &camera->camera);
    const EnclosedArea* const group = segment ? segment->area : nullptr;
    if (!group)
        return false;
    const EnclosedAreaSurface* entry = nullptr;
    auto* const end = InlineArray_End<EnclosedAreaSurface>(world->enclosedAreaSurfaces);
    for (auto* it = InlineArray_Begin<EnclosedAreaSurface>(world->enclosedAreaSurfaces); it < end; ++it)
    {
        if (it->surfaceKind == group->surfaceKind)
        {
            entry = it;
            break;
        }
    }
    // The Xbox reads a missing entry's flag from null.
    if (!entry || !entry->hasWater)
        return false;
    const EnclosedAreaBox* const box = segment->box;
    if (!box)
        return true;
    return !(Dot3(box->facing, camera->camera.position) <= box->planeDistance);
}

// 0x822C0448
bool entityMindPlayer_util_822C0448(PlayerCamera* camera, WorldPad* pad, int32_t mode, GameWorld* world,
                                    Entity* target, Entity* follow, float dt)
{
    if (Entity* const standIn = camera->standInTarget)
    {
        camera->lookPoint = standIn->position;
        target = standIn;
    }
    else if (camera->hadStandIn && Length3(Sub(camera->appliedView.lookAt, target->position)) > kJumpDistance)
    {
        camera->viewJumped = 1;
        camera->modeJumped = 1;
    }
    camera->target = target;
    const Vec4 position = camera->camera.position;
    if (!camera->viewJumped)
    {
        // The Xbox writes through a missing entry at null.
        if (EnclosedAreaSegment* const segment = FindSegment(world, &camera->camera))
        {
            segment->start = segment->end;
            segment->end = position;
        }
    }
    else if (GameWorld* const current = CurrentWorld())
    {
        if (!FindSegment(current, &camera->camera))
        {
            EnclosedAreaSegment segment{};
            segment.owner = &camera->camera;
            segment.end = position;
            segment.start = position;
            *static_cast<EnclosedAreaSegment*>(InlineArray_Push(&current->enclosedAreaSegments)) = segment;
        }
    }

    if (camera->requestedMode > 0 && camera->requestedMode < kCameraModeCount)
        mode = camera->requestedMode;
    if (camera->lastTarget != target)
        entityMindPlayer_util_helper_82528EA8(camera, target);
    if (camera->frameFlags & 0x100)
        camera->requestedDistance = 2;
    if (mode != camera->mode)
    {
        camera->blendStart = camera->appliedView;
        const int32_t made = entityMindPlayer_util_helper_822C10A8(camera, mode);
        camera->stick = PlayerCameraStick{};
        camera->modeTime = 0.0f;
        camera->mode = mode;
        camera->modeJumped = 1;
        camera->isBlending = camera->distance != 2 && made && !camera->viewJumped;
    }

    entityMindPlayer_util_helper_822C1928(camera, pad);
    PlayerCameraStick& stick = camera->stick;
    stick.wasTapped = 0;
    stick.startedLongHold = 0;
    if (pad)
    {
        entityMindPlayer_util_helper(&stick, pad, dt);
        const PadSample& sample = pad->state.samples[pad->state.latestIndex];
        if (stick.isHeld)
        {
            if (sample.released & kStickButton)
            {
                if (!stick.isLongHold)
                    stick.wasTapped = 1;
                stick.heldTime = 0.0f;
                stick.isHeld = 0;
            }
            else
            {
                stick.heldTime += dt;
                if (!stick.isLongHold && stick.heldTime > 0.5f)
                {
                    stick.heldTime = 0.0f;
                    stick.isLongHold = 1;
                    stick.startedLongHold = 1;
                }
            }
        }
        else if (sample.pressed & kStickButton)
        {
            stick.isHeld = 1;
            stick.isLongHold = 0;
        }
    }

    PlayerCameraProbe& probe = camera->probe;
    probe.isUpdatingMode = 1;
    probe.castTarget = camera->lookPoint;
    probe.world = target->world;
    probe.target = target;
    probe.targetPosition = target->position;
    probe.targetVelocity = target->velocity;
    probe.minVolume = 10.0f;     // flt_821089C0
    probe.minSmallVolume = 1.2f; // flt_8210389C
    probe.alsoSkipped = camera->standInTarget ? nullptr : camera->probeSkipped;
    probe.targetIsBrawler = target->tag == kBrawlObjectType;
    probe.followed = follow;
    if (Object* const modeObject = camera->modeObject)
        static_cast<const CameraObjClass*>(modeObject->objectClass)->step(modeObject, camera, pad, dt, world, target);

    PlayerCameraView& view = camera->modeView;
    if (camera->forcesPosition)
        view.position = camera->forcedPosition;
    if (camera->forcesRotation)
        view.rotation = Quat_Normalize(camera->forcedRotation);
    if (camera->forcesLookAt)
    {
        view.lookAt = camera->forcedLookAt;
        if (!camera->forcesRotation)
            cameraModeString_util(&view.position, &view.lookAt, &view.rotation);
    }
    if (camera->forcesVelocity)
        view.velocity = camera->forcedVelocity;
    camera->forcedPositionBefore = camera->forcesPosition;
    if (camera->isBlending && camera->modeTime < 1.0f && !(camera->frameFlags & 0x100) && camera->distance != 2)
        entityMindPlayer_util_helper_822C1798(camera);
    else
        camera->isBlending = 0;
    probe.followed = nullptr;
    probe.isUpdatingMode = 0;
    probe.target = nullptr;
    ResetSkipped(&probe);
    entityMindPlayer_util_helper_822C1240(camera, &view);

    const bool inside = entityMindPlayer_util_helper_82265A00(world, camera);
    if (inside)
    {
        camera->camera.flags |= 0x20;
        if (camera->cameraWaterHitKind)
            camera->camera.flags |= 0x100;
    }
    else
    {
        camera->camera.flags &= ~0x120u;
    }
    camera->cameraWaterHeight = 0.0f;
    camera->viewJumped = 0;
    camera->targetWaterHeight = 0.0f;
    camera->modeJumped = 0;
    camera->frameFlags = 0;
    camera->forcesPosition = 0;
    camera->forcesRotation = 0;
    camera->forcesVelocity = 0;
    camera->hasHeldView = 0;
    camera->hasFramedBox = 0;
    camera->cameraOverWater = 0;
    camera->targetOverWater = 0;
    camera->cameraWaterHitKind = 0;
    camera->targetIsDeep = 0;
    if (pad)
    {
        const PadSample& sample = pad->state.samples[pad->state.latestIndex];
        camera->lastStickX = sample.rightX;
        camera->lastStickY = sample.rightY;
    }
    camera->modeTime += dt;
    camera->lastTarget = target;
    camera->distanceChanged = 0;
    camera->requestedDistance = 1;
    camera->requestedMode = 0;
    camera->hadStandIn = camera->standInTarget != nullptr;
    camera->lastForcedDistance = camera->forcedDistance;
    camera->forcedDistance = 0;
    camera->standInTarget = nullptr;
    camera->takesSeatAngles = 0;
    camera->probeSkipped = nullptr;
    return inside;
}

// 0x82522E48. Without a target, or while a replay object hands the camera's placement, the camera takes cameraPosition
// and cameraRotation; otherwise it follows followedEntity, followedInstead or the picked row's entity.
void WorldHook7_helper_82522E48(LevelScript* script)
{
    PlayerCamera* const camera = script->replayCamera;
    if (!camera)
        return;
    if (script->isInChallenges || script->isInCutscene || !script->followedEntity)
    {
        camera->camera.position = script->cameraPosition;
        camera->appliedView.position = script->cameraPosition;
        Common_util_821B8DF8(&camera->camera, &script->cameraRotation);
        camera->appliedView.rotation = script->cameraRotation;
        return;
    }
    Entity* target = script->followedEntity;
    if (!target->world)
        return;
    if (script->followedInstead)
        target = script->followedInstead;
    const int32_t row = script->pickedRow;
    if (script->showsTwoRows && row != -1 && row >= 0 && row < 8)
    {
        const LevelScriptScoreRow& entry = script->scoreRows[row];
        if (entry.isUsed && entry.entity && entry.entityIsShown)
            target = entry.entity;
    }
    const float height = target->modelScale * target->capsuleHeight * target->scaleZ * 0.5f;
    camera->lookPoint = Vec4{target->position.x, target->position.y + height, target->position.z, target->position.w};
    entityMindPlayer_util_822C0448(camera, script->replayPads, kCameraModeReplay, script->world, target,
                                   script->followedEntity, kReplayStep);
}

// 0x822C0A90
void entityMindPlayer_util_822C0A90(PlayerCamera* camera, const float* angles)
{
    camera->camera.pitch = angles[0];
    camera->camera.yaw = angles[1];
    camera->camera.roll = angles[2];
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    Common_util_821B8DF8(&camera->camera, &rotation);
    camera->appliedView.rotation = rotation;
}

// 0x822BFC38. The probe's skippedEntities capacity is the r5 Camera_Init was given, 0, which it leaves alone. The
// segment's unk04 and unk38 are uninitialised stack on the Xbox.
PlayerCamera* PlayerCamera_Create(const char* name, const AssetId* settings, const Vec4* position, const float* angles)
{
    auto* const camera = static_cast<PlayerCamera*>(Mem_AllocZeroed(sizeof(PlayerCamera)));
    camera->settings = Asset_Get(settings, 0);
    const auto* const asset = static_cast<const PlayerCameraSettings*>(camera->settings);
    camera->modeTable = static_cast<PlayerCameraModeEntry*>(Asset_Get(&asset->modeTableId, 0));
    camera->modeCount = static_cast<int32_t>(Asset_GetSize(camera->modeTable) / sizeof(PlayerCameraModeEntry));
    camera->distanceTable = Asset_Get(&asset->distanceTableId, 0);
    camera->distanceCount = static_cast<int32_t>(Asset_GetSize(camera->distanceTable) >> 4);
    Camera_Init(&camera->camera, name, 0);
    camera->viewJumped = 1;
    camera->probeRadius = asset->probeRadius;
    camera->modeJumped = 1;
    camera->modeTime = 0.0f;
    camera->distanceChanged = 1;
    camera->userDistance = 1;
    camera->distance = 1;
    camera->requestedMode = 0;
    camera->requestedDistance = 1;
    camera->camera.position = *position;
    camera->controlKind = asset->controlKind;
    camera->camera.pitch = angles[0];
    camera->camera.yaw = angles[1];
    camera->camera.roll = angles[2];
    camera->closerCue = asset->cues[0];
    camera->furtherCue = asset->cues[1];
    camera->enterNearCue = asset->cues[2];
    camera->leaveNearCue = asset->cues[3];
    camera->freeViewCue = asset->cues[4];
    camera->endFreeViewCue = asset->cues[5];
    PlayerCameraProbe& probe = camera->probe;
    probe.isUpdatingMode = 0;
    probe.target = nullptr;
    probe.usesPhantom = 1;
    probe.phantom = nullptr;
    probe.isEnabled = 1;
    InlineArray_Init(&probe.skippedEntities, sizeof(Entity*), 0, 0);
    InlineArray_Init(&probe.hits, 32, 0, 0);
    probe.radius = camera->probeRadius;
    camera->allowsDistanceButton = 1;
    camera->camera.position = *position;
    camera->appliedView.position = *position;
    camera->modeView.position = *position;
    entityMindPlayer_util_822C0A90(camera, angles);
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(angles));
    Common_util_821B8DF8(&camera->camera, &rotation);
    camera->cameraWaterHeight = 0.0f;
    camera->frameFlags = 0;
    camera->targetWaterHeight = 0.0f;
    camera->forcesPosition = 0;
    camera->forcesRotation = 0;
    camera->cameraWaterHitKind = 0;
    camera->appliedView.rotation = rotation;
    camera->targetIsDeep = 0;
    camera->forcesVelocity = 0;
    camera->hasHeldView = 0;
    camera->hasFramedBox = 0;
    camera->cameraOverWater = 0;
    camera->targetOverWater = 0;
    if (GameWorld* const world = CurrentWorld())
    {
        EnclosedAreaSegment segment{};
        segment.owner = &camera->camera;
        segment.end = *position;
        segment.start = *position;
        segment.area = nullptr;
        segment.box = nullptr;
        *static_cast<EnclosedAreaSegment*>(InlineArray_Push(&world->enclosedAreaSegments)) = segment;
    }
    return camera;
}

// 0x822C0310. Frees the camera and drops its segment. The Xbox reads the segments through a null world when there
// is none.
void PlayerCamera_Destroy(PlayerCamera** slot)
{
    PlayerCamera* const camera = *slot;
    if (!camera)
        return;
    PlayerCameraProbe& probe = camera->probe;
    if (probe.phantom)
    {
        hkpWorld_RemovePhantom(probe.world->physics.havokWorld, probe.phantom);
        hkReferencedObject_removeReference(probe.phantom);
        probe.phantom = nullptr;
    }
    InlineArray_Free(&probe.skippedEntities);
    InlineArray_Free(&probe.hits);
    if (camera->modeObject)
    {
        Object_DestroyAndFree(camera->modeObject);
        camera->modeObject = nullptr;
    }
    if (camera->modeTable)
    {
        Asset_Release(camera->modeTable);
        camera->modeTable = nullptr;
    }
    if (camera->distanceTable)
    {
        Asset_Release(camera->distanceTable);
        camera->distanceTable = nullptr;
    }
    if (camera->settings)
    {
        Asset_Release(camera->settings);
        camera->settings = nullptr;
    }
    if (GameWorld* const world = CurrentWorld())
    {
        for (auto* segment = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments);
             segment < InlineArray_End<EnclosedAreaSegment>(world->enclosedAreaSegments); ++segment)
        {
            if (segment->owner == &camera->camera)
            {
                InlineArray_Remove_822ED9F0(&world->enclosedAreaSegments, segment);
                break;
            }
        }
    }
    Mem_Free(camera);
    *slot = nullptr;
}
