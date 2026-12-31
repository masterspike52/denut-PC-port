#include <algorithm>
#include <iterator>
#include <optional>
#include <type_traits>

#include "physics/world.h"

#pragma warning(push, 0)
#include <Jolt/Physics/Collision/AABoxCast.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseQuery.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#pragma warning(pop)

// Rays, linear casts and overlap queries, against a world or only what a phantom overlaps.

using physics::AsPhantom;
using physics::AsWorld;
using physics::BodyChain;
using physics::Collidable;
using physics::FromJolt;
using physics::RootOf;
using physics::ShapePath;
using physics::ToJolt;
using physics::World;

namespace
{
constexpr float kLeastRadius = 1e-4f; // Jolt has no sphere of none
constexpr float kCastAccuracy = 1e-5f;

static_assert(sizeof(Collidable) <= sizeof(HavokCollidable));

const Collidable& Root(const HavokCollidable* collidable)
{
    return *reinterpret_cast<const Collidable*>(collidable);
}

JPH::Vec3 One()
{
    return JPH::Vec3::sOne();
}

// The shape a query places. The game makes its spheres on the stack and never destroys them, so their Jolt shape
// is made here for the query alone.
class Probe
{
public:
    explicit Probe(const Collidable& root_) : root(root_), place(ToJolt(*root_.transform))
    {
        if (root.shape->type == kShapeSphere)
        {
            m_sphere.emplace(std::max(root.shape->radius, kLeastRadius));
            m_sphere->SetEmbedded();
            shape = &*m_sphere;
        }
        else
        {
            shape = root.shape->Jolt(true);
        }
        centre = place.PreTranslated(shape->GetCenterOfMass());
    }
    Probe(const Probe&) = delete;
    Probe& operator=(const Probe&) = delete;

    JPH::AABox Box(float tolerance) const
    {
        JPH::AABox box = shape->GetWorldSpaceBounds(centre, One());
        box.ExpandBy(JPH::Vec3::sReplicate(tolerance));
        return box;
    }

    const Collidable& root;
    const JPH::Shape* shape;
    JPH::Mat44 place;
    JPH::Mat44 centre; // of its mass, which Jolt goes by

private:
    std::optional<JPH::SphereShape> m_sphere;
};

struct Target
{
    explicit Target(const Collidable& root_)
        : root(root_), shape(root_.shape->Jolt()), centre(ToJolt(*root_.transform).PreTranslated(shape->GetCenterOfMass()))
    {
    }

    const Collidable& root;
    const JPH::Shape* shape;
    JPH::Mat44 centre;
};

// What a query may be about to hit, and from what fraction of the way.
struct Candidate
{
    const Collidable* root;
    float fraction;
};

template <typename Base>
class Finder final : public Base
{
public:
    explicit Finder(const World& world) : m_bodies(world.Jolt().GetBodyLockInterfaceNoLock()) {}

    void AddHit(const typename Base::ResultType& hit) override
    {
        if constexpr (std::is_same_v<typename Base::ResultType, JPH::BodyID>)
            Add(hit, 0.0f);
        else
            Add(hit.mBodyID, hit.mFraction);
    }

    std::vector<Candidate> found;

private:
    void Add(const JPH::BodyID& id, float fraction)
    {
        const JPH::Body* const jolt = m_bodies.TryGetBody(id);
        if (!jolt)
            return;
        const auto* const body = reinterpret_cast<const physics::RigidBody*>(static_cast<uintptr_t>(jolt->GetUserData()));
        if (body->collidable.shape)
            found.push_back(Candidate{&body->collidable, fraction});
    }

    const JPH::BodyLockInterfaceNoLock& m_bodies;
};

// The nearest first, and the world's phantoms that have a shape.
void Finish(const World& world, std::vector<Candidate>& found)
{
    for (const physics::Phantom* const phantom : world.phantoms)
    {
        if (phantom->collidable.shape)
            found.push_back(Candidate{&phantom->collidable, 0.0f});
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const Candidate& a, const Candidate& b) { return a.fraction < b.fraction; });
}

std::vector<Candidate> OverlapsOf(const physics::Phantom& phantom)
{
    std::vector<Candidate> found;
    for (const HavokCdBody* const other : phantom.overlaps)
    {
        if (other->shape)
            found.push_back(Candidate{RootOf(other), 0.0f});
    }
    return found;
}

std::vector<Candidate> WithinBox(const World& world, const JPH::AABox& box)
{
    Finder<JPH::CollideShapeBodyCollector> finder(world);
    world.Jolt().GetBroadPhaseQuery().CollideAABox(box, finder);
    Finish(world, finder.found);
    return std::move(finder.found);
}

bool RootsCollide(const World& world, const Collidable& a, const Collidable& b)
{
    return &a != &b && physics::Collide(world.filter, a.filterInfo, b.filterInfo);
}

bool ChildrenCollide(const World& world, const ShapePath& path, uint32_t otherInfo)
{
    return path.IsEnabled() && path.Collides(otherInfo, [&world](uint32_t a, uint32_t b) {
        return physics::Collide(world.filter, a, b);
    });
}

// Calls with the two bodies the ids lead to, unless either is off or they don't collide.
template <typename Call>
void WithLeaves(const World& world, const Probe& probe, const JPH::SubShapeID& probeId, const Target& target,
                const JPH::SubShapeID& targetId, const Call& call)
{
    const ShapePath probePath(probe.root.shape, probeId, true);
    const ShapePath targetPath(target.root.shape, targetId, false);
    if (!ChildrenCollide(world, probePath, target.root.filterInfo) ||
        !ChildrenCollide(world, targetPath, probe.root.filterInfo))
        return;
    const BodyChain probeChain(probe.root, probePath);
    const BodyChain targetChain(target.root, targetPath);
    call(probeChain.Leaf(), targetChain.Leaf());
}

// From the target to the probe.
JPH::Vec3 NormalOf(const JPH::CollideShapeResult& hit)
{
    return (-hit.mPenetrationAxis).NormalizedOr(JPH::Vec3::sAxisY());
}

// Has Jolt look no further than the game's collector still takes.
template <typename Collector>
void LimitTo(Collector& collector, float fraction)
{
    if (fraction <= 0.0f)
        collector.ForceEarlyOut();
    else if (fraction < collector.GetEarlyOutFraction())
        collector.UpdateEarlyOutFraction(fraction);
}

class RayCollector final : public JPH::CastRayCollector
{
public:
    RayCollector(const World& world, const HavokRayCastInput& input, const Target& target, const JPH::RayCast& ray,
                 HavokRayHitCollector& collector)
        : m_world(world), m_input(input), m_target(target), m_ray(ray), m_collector(collector)
    {
        LimitTo(*this, collector.earlyOutFraction);
    }

    void AddHit(const JPH::RayCastResult& hit) override
    {
        const ShapePath path(m_target.root.shape, hit.mSubShapeID2, false);
        if (m_input.usesFilterInfo ? !ChildrenCollide(m_world, path, m_input.filterInfo) : !path.IsEnabled())
            return;
        // Triangles are hit from both sides, and the normal is always the side's that was.
        JPH::Vec3 normal = m_target.shape->GetSurfaceNormal(hit.mSubShapeID2, m_ray.GetPointOnRay(hit.mFraction));
        if (normal.Dot(m_ray.mDirection) > 0.0f)
            normal = -normal;
        const BodyChain chain(m_target.root, path, true);
        const HavokRayHit out{FromJolt(m_target.centre.Multiply3x3(normal)), hit.mFraction};
        m_collector.AddRayHit(chain.Leaf(), &out);
        LimitTo(*this, m_collector.earlyOutFraction);
    }

private:
    const World& m_world;
    const HavokRayCastInput& m_input;
    const Target& m_target;
    const JPH::RayCast& m_ray; // in the target's space
    HavokRayHitCollector& m_collector;
};

void CastRay(const World& world, const std::vector<Candidate>& candidates, const HavokRayCastInput& input,
             bool filterRoots, HavokRayHitCollector& collector)
{
    JPH::RayCastSettings settings;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mTreatConvexAsSolid = false;
    const JPH::RayCast ray(ToJolt(input.from), ToJolt(input.to) - ToJolt(input.from));
    for (const Candidate& candidate : candidates)
    {
        if (collector.earlyOutFraction <= 0.0f || candidate.fraction > collector.earlyOutFraction)
            return;
        if (filterRoots && !physics::Collide(world.filter, input.filterInfo, candidate.root->filterInfo))
            continue;
        const Target target(*candidate.root);
        const JPH::RayCast local = ray.Transformed(target.centre.InversedRotationTranslation());
        RayCollector hits(world, input, target, local, collector);
        target.shape->CastRay(local, settings, JPH::SubShapeIDCreator(), hits);
    }
}

JPH::CollideShapeSettings OverlapSettings(float separation)
{
    JPH::CollideShapeSettings settings;
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideWithAll;
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mMaxSeparationDistance = separation;
    return settings;
}

template <typename OnHit>
class OverlapCollector final : public JPH::CollideShapeCollector
{
public:
    explicit OverlapCollector(const OnHit& onHit) : m_onHit(onHit) {}

    void AddHit(const JPH::CollideShapeResult& hit) override
    {
        if (!m_onHit(hit))
            ForceEarlyOut();
    }

private:
    const OnHit& m_onHit;
};

// Calls with every pair of the two shapes' parts no further apart than that, until the call gives false.
template <typename OnHit>
void Collide(const Probe& probe, const Target& target, float separation, const OnHit& onHit)
{
    OverlapCollector<OnHit> collector(onHit);
    JPH::CollisionDispatch::sCollideShapeVsShape(probe.shape, target.shape, One(), One(), probe.centre, target.centre,
                                                 JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(),
                                                 OverlapSettings(separation), collector);
}

void ClosestPoints(const World& world, const Probe& probe, const Target& target, HavokCdPointCollector& collector)
{
    Collide(probe, target, world.collisionTolerance, [&](const JPH::CollideShapeResult& hit) {
        WithLeaves(world, probe, hit.mSubShapeID1, target, hit.mSubShapeID2,
                   [&](const HavokCdBody* own, const HavokCdBody* other) {
                       const HavokCdPoint point{FromJolt(hit.mContactPointOn2),
                                                FromJolt(NormalOf(hit), -hit.mPenetrationDepth), own, other};
                       collector.AddCdPoint(&point);
                   });
        return true;
    });
}

void Penetrations(const World& world, const Probe& probe, const std::vector<Candidate>& candidates,
                  HavokCdBodyPairCollector& collector)
{
    for (const Candidate& candidate : candidates)
    {
        if (collector.endsEarly)
            return;
        if (!RootsCollide(world, probe.root, *candidate.root))
            continue;
        const Target target(*candidate.root);
        Collide(probe, target, 0.0f, [&](const JPH::CollideShapeResult& hit) {
            if (hit.mPenetrationDepth > 0.0f)
            {
                WithLeaves(world, probe, hit.mSubShapeID1, target, hit.mSubShapeID2,
                           [&](const HavokCdBody* own, const HavokCdBody* other) { collector.AddCdBodyPair(own, other); });
            }
            return collector.endsEarly == 0;
        });
    }
}

struct LeafPair
{
    JPH::SubShapeID own;
    JPH::SubShapeID other;
};

class CastCollector final : public JPH::CastShapeCollector
{
public:
    CastCollector(const World& world, const Probe& probe, const Target& target, const std::vector<LeafPair>& near_,
                  HavokCdPointCollector& collector)
        : m_world(world), m_probe(probe), m_target(target), m_near(near_), m_collector(collector)
    {
        LimitTo(*this, collector.earlyOutDistance);
    }

    void AddHit(const JPH::ShapeCastResult& hit) override
    {
        const bool wasNear = std::any_of(m_near.begin(), m_near.end(), [&hit](const LeafPair& pair) {
            return pair.own == hit.mSubShapeID1 && pair.other == hit.mSubShapeID2;
        });
        if (wasNear)
            return;
        WithLeaves(m_world, m_probe, hit.mSubShapeID1, m_target, hit.mSubShapeID2,
                   [&](const HavokCdBody* own, const HavokCdBody* other) {
                       const HavokCdPoint point{FromJolt(hit.mContactPointOn2), FromJolt(NormalOf(hit), hit.mFraction),
                                                own, other};
                       m_collector.AddCdPoint(&point);
                   });
        LimitTo(*this, m_collector.earlyOutDistance);
    }

private:
    const World& m_world;
    const Probe& m_probe;
    const Target& m_target;
    const std::vector<LeafPair>& m_near; // what's settled without the cast
    HavokCdPointCollector& m_collector;
};

// 0x8295ACE8. What's near at the start goes to the start's collector, and hits at once only if the cast goes into it.
void LinearCast(const World& world, const Probe& probe, const std::vector<Candidate>& candidates,
                const HavokLinearCastInput& input, HavokCdPointCollector& collector, HavokCdPointCollector* start)
{
    const JPH::Vec3 path = ToJolt(input.endPosition) - probe.place.GetTranslation();
    const JPH::ShapeCast cast(probe.shape, One(), probe.centre, path);
    JPH::ShapeCastSettings settings;
    settings.mActiveEdgeMode = JPH::EActiveEdgeMode::CollideWithAll;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    // Without these some normals are far off, and a wheel's suspension pushes along its cast's.
    settings.mUseShrunkenShapeAndConvexRadius = true;
    settings.mCollisionTolerance = kCastAccuracy;
    std::vector<LeafPair> nearPairs;
    for (const Candidate& candidate : candidates)
    {
        if (candidate.fraction > 0.0f && candidate.fraction > collector.earlyOutDistance)
            return;
        if (!RootsCollide(world, probe.root, *candidate.root))
            continue;
        const Target target(*candidate.root);
        nearPairs.clear();
        Collide(probe, target, std::max(input.startTolerance, world.castTolerance), [&](const JPH::CollideShapeResult& hit) {
            const JPH::Vec3 normal = NormalOf(hit);
            const float distance = -hit.mPenetrationDepth;
            const float along = normal.Dot(path);
            const bool isNear = distance <= world.castTolerance;
            if (isNear)
                nearPairs.push_back(LeafPair{hit.mSubShapeID1, hit.mSubShapeID2});
            WithLeaves(world, probe, hit.mSubShapeID1, target, hit.mSubShapeID2,
                       [&](const HavokCdBody* own, const HavokCdBody* other) {
                           HavokCdPoint point{FromJolt(hit.mContactPointOn2), FromJolt(normal, distance), own, other};
                           if (start && distance < input.startTolerance)
                               start->AddCdPoint(&point);
                           if (!isNear || distance + along > 0.0f || input.maxExtraPenetration + along >= 0.0f)
                               return;
                           if (distance > 0.0f && distance > -along * collector.earlyOutDistance)
                               return;
                           point.normal.w = 0.0f;
                           collector.AddCdPoint(&point);
                       });
            return true;
        });
        if (path.LengthSq() == 0.0f || collector.earlyOutDistance <= 0.0f)
            continue;
        CastCollector hits(world, probe, target, nearPairs, collector);
        JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(cast, settings, target.shape, One(), JPH::ShapeFilter(),
                                                            target.centre, JPH::SubShapeIDCreator(),
                                                            JPH::SubShapeIDCreator(), hits);
    }
}
} // namespace

// 0x8295F3F8
void hkpWorld_CastRay(void* world, const HavokRayCastInput* input, HavokRayHitCollector* collector)
{
    const World& own = *AsWorld(world);
    Finder<JPH::RayCastBodyCollector> finder(own);
    const JPH::RayCast ray(ToJolt(input->from), ToJolt(input->to) - ToJolt(input->from));
    own.Jolt().GetBroadPhaseQuery().CastRay(ray, finder);
    Finish(own, finder.found);
    CastRay(own, finder.found, *input, input->usesFilterInfo, *collector);
}

// 0x8296BA88. What it overlaps has already passed the phantom's own filter info, and isn't put to the ray's.
void hkpAabbPhantom_CastRayWithCollector(void* phantom, const HavokRayCastInput* input,
                                         HavokRayHitCollector* collector)
{
    const physics::Phantom& own = *AsPhantom(phantom);
    if (own.world)
        CastRay(*own.world, OverlapsOf(own), *input, false, *collector);
}

// 0x82963190
void hkpWorld_LinearCast(void* world, const HavokCollidable* collidable, const HavokLinearCastInput* input,
                               HavokCdPointCollector* collector, HavokCdPointCollector* start)
{
    const World& own = *AsWorld(world);
    const Probe probe(Root(collidable));
    const JPH::AABoxCast box{probe.Box(std::max(input->startTolerance, own.castTolerance)),
                             ToJolt(input->endPosition) - probe.place.GetTranslation()};
    Finder<JPH::CastShapeBodyCollector> finder(own);
    own.Jolt().GetBroadPhaseQuery().CastAABox(box, finder);
    Finish(own, finder.found);
    LinearCast(own, probe, finder.found, *input, *collector, start);
}

// 0x8296C088
void hkpAabbPhantom__linearCast(void* phantom, const HavokCollidable* collidable, const HavokLinearCastInput* input,
                                HavokCdPointCollector* collector, HavokCdPointCollector* start)
{
    const physics::Phantom& own = *AsPhantom(phantom);
    if (own.world)
        LinearCast(*own.world, Probe(Root(collidable)), OverlapsOf(own), *input, *collector, start);
}

// 0x82964C28
void hkpWorld__getPenetrations(void* world, const HavokCollidable* collidable, HavokCdBodyPairCollector* collector)
{
    const World& own = *AsWorld(world);
    const Probe probe(Root(collidable));
    Penetrations(own, probe, WithinBox(own, probe.Box(0.0f)), *collector);
}

// 0x82964A08
void hkpWorld__getClosestPoints(void* world, const HavokCollidable* collidable, HavokCdPointCollector* collector)
{
    const World& own = *AsWorld(world);
    const Probe probe(Root(collidable));
    for (const Candidate& candidate : WithinBox(own, probe.Box(own.collisionTolerance)))
    {
        if (RootsCollide(own, probe.root, *candidate.root))
            ClosestPoints(own, probe, Target(*candidate.root), *collector);
    }
}

void HavokWorld_GetClosestPoints(void* world, const HavokCollidable* collidable, void* entity,
                                 HavokCdPointCollector* collector)
{
    const Collidable& other = physics::AsBody(entity)->collidable;
    if (other.shape)
        ClosestPoints(*AsWorld(world), Probe(Root(collidable)), Target(other), *collector);
}

void HavokPhantom_GetPenetrations(void* phantom, HavokCdBodyPairCollector* collector)
{
    const physics::Phantom& own = *AsPhantom(phantom);
    if (own.world && own.collidable.shape)
        Penetrations(*own.world, Probe(own.collidable), OverlapsOf(own), *collector);
}

void HavokPhantom_GetPenetrationsWithInput(void* phantom, HavokCdBodyPairCollector* collector, const void*)
{
    HavokPhantom_GetPenetrations(phantom, collector);
}

// 0x8292E308
void HavokClosestRayHitCollector::AddRayHit(const HavokCdBody* body, const HavokRayHit* hit)
{
    constexpr int32_t kMostKeys = static_cast<int32_t>(sizeof(shapeKeys) / sizeof(shapeKeys[0])) - 1;
    if (!(hit->hitFraction < fraction))
        return;
    normal = hit->normal;
    fraction = hit->hitFraction;
    int32_t depth = 0;
    for (const HavokCdBody* at = body; at->parent; at = at->parent)
        ++depth;
    shapeKeys[std::min(depth, kMostKeys)] = physics::kNoKey;
    for (const HavokCdBody* at = body; at->parent; at = at->parent)
    {
        if (--depth < kMostKeys)
            shapeKeys[depth] = at->key;
    }
    rootCollidable = RootOf(body);
    earlyOutFraction = hit->hitFraction;
}

void HavokClosestCdPointCollector::AddCdPoint(const HavokCdPoint* point)
{
    if (!(point->normal.w < earlyOutDistance))
        return;
    earlyOutDistance = point->normal.w;
    position = point->position;
    normal = point->normal;
    castRoot = RootOf(point->castBody);
    castShapeKey = point->castBody->key;
    hitRoot = RootOf(point->hitBody);
    hitShapeKey = point->hitBody->key;
}

// 0x822BE908
void hkpCollidable_ctor(HavokCollidable* collidable, const void* shape, const Matrix44* transform, int32_t ownerType)
{
    auto* const own = new (static_cast<void*>(collidable)) Collidable{};
    own->shape = physics::AsShape(shape);
    own->key = physics::kNoKey;
    own->transform = transform;
    own->ownerType = static_cast<physics::OwnerType>(ownerType);
}

// 0x822AB450
void hkpCollidable_Ctor(HavokCollidable* collidable, const void* shape, const Matrix44* transform)
{
    hkpCollidable_ctor(collidable, shape, transform, 0);
}

void HavokCollidable_SetFilterInfo(HavokCollidable* collidable, uint32_t info)
{
    reinterpret_cast<Collidable*>(collidable)->filterInfo = info;
}

Matrix44* HavokCollidable_Transform(HavokCollidable* collidable)
{
    return const_cast<Matrix44*>(Root(collidable).transform);
}

const void* HavokCdBody_Shape(const HavokCdBody* body)
{
    return body ? body->shape : nullptr;
}

uint32_t HavokCdBody_ShapeKey(const HavokCdBody* body)
{
    return body->key;
}

const HavokCdBody* HavokCdBody_Parent(const HavokCdBody* body)
{
    return body->parent;
}

void* HavokCollidable_Owner(const HavokCdBody* root)
{
    return RootOf(root)->owner;
}

void* HavokCollidable_Entity(const HavokCdBody* root)
{
    const Collidable* const own = RootOf(root);
    return own->ownerType == physics::OwnerType::kEntity ? own->owner : nullptr;
}

void* HavokCollidable_Phantom(const HavokCdBody* root)
{
    const Collidable* const own = RootOf(root);
    return own->ownerType == physics::OwnerType::kPhantom ? own->owner : nullptr;
}

const HavokCdBody* HavokWorldObject_Collidable(const void* object)
{
    return &static_cast<const physics::WorldObject*>(object)->collidable;
}
