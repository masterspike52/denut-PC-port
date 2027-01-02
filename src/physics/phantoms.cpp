#include <algorithm>
#include <functional>

#include "physics/world.h"

#pragma warning(push, 0)
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseQuery.h>
#pragma warning(pop)

// hkpPhantoms, and which bodies' boxes touch theirs in a world.

namespace
{
constexpr int32_t kPhantomMemory = 0xD0 * 2 + 64; // what the game's chunks for the two kinds hold
constexpr int32_t kShapePhantomMemory = 0x160 * 2 + 64;

using Overlap = const HavokCdBody*;

class BodyFinder final : public JPH::CollideShapeBodyCollector
{
public:
    void AddHit(const JPH::BodyID& id) override { found.push_back(id); }

    std::vector<JPH::BodyID> found;
};
} // namespace

namespace physics
{
// hkpSimpleShapePhantom.
class ShapePhantom final : public Phantom
{
public:
    ShapePhantom(const HavokShape* shape, const Matrix44& transform_, uint32_t filterInfo)
        : Phantom(shape, filterInfo), transform(transform_)
    {
        collidable.transform = &transform;
    }

    uint32_t PhantomType() const override { return 1; }
    HavokReferencedObject* ClonePhantom() const override; // 0x8296CAD0
    void WorldBox(Vec4* aabb) const override { ShapeBox(collidable.shape, transform, 0.0f, aabb); }

    Matrix44 transform; // 0xA0
};
static_assert(sizeof(ShapePhantom) <= kShapePhantomMemory);
static_assert(sizeof(HavokAabbPhantom) <= kPhantomMemory);

Phantom* AsPhantom(void* phantom)
{
    return static_cast<Phantom*>(phantom);
}

// 0x8296BE30. Its listeners are called last to first, and any of them may turn the collidable down.
void Phantom::OverlapAdded(const HavokCdBody* other)
{
    HavokCollidableAddedEvent event{this, other, 0};
    for (std::size_t i = listeners.size(); i-- > 0;)
    {
        if (i < listeners.size() && listeners[i])
            listeners[i]->CollidableAddedCallback(&event);
    }
    if (!event.isRejected)
        overlaps.push_back(other);
}

// 0x8296BEB0
void Phantom::OverlapRemoved(const HavokCdBody* other)
{
    const bool had = std::find(overlaps.begin(), overlaps.end(), other) != overlaps.end();
    HavokCollidableAddedEvent event{this, other, had ? 1 : 0};
    for (std::size_t i = listeners.size(); i-- > 0;)
    {
        if (i < listeners.size() && listeners[i])
            listeners[i]->CollidableRemovedCallback(&event);
    }
    const auto it = std::find(overlaps.begin(), overlaps.end(), other);
    if (it == overlaps.end())
        return;
    *it = overlaps.back();
    overlaps.pop_back();
}

HavokReferencedObject* ShapePhantom::ClonePhantom() const
{
    auto* const copy = new ShapePhantom(collidable.shape, transform, collidable.filterInfo);
    copy->memSizeAndFlags = sizeof(ShapePhantom);
    copy->listeners = listeners;
    copy->properties = properties;
    return copy;
}

JPH::AABox World::PhantomBox(const Phantom& phantom) const
{
    Vec4 aabb[2];
    phantom.WorldBox(aabb);
    JPH::AABox around(ToJolt(aabb[0]), ToJolt(aabb[1]));
    around.ExpandBy(JPH::Vec3::sReplicate(collisionTolerance * 0.5f));
    return around;
}

bool World::Overlaps(const Phantom& phantom, const JPH::AABox& around, const RigidBody& body) const
{
    return body.jolt && body.collidable.shape && around.Overlaps(body.jolt->GetWorldSpaceBounds()) &&
           Collide(filter, phantom.collidable.filterInfo, body.collidable.filterInfo);
}

// Only for two with a shape, like a towbar's magnets. The Xbox tells the boxes of each other too, which nothing needs.
bool World::PhantomsOverlap(const Phantom& phantom, const JPH::AABox& around, const Phantom& other) const
{
    return &phantom != &other && phantom.collidable.shape && other.collidable.shape &&
           Collide(filter, phantom.collidable.filterInfo, other.collidable.filterInfo) && around.Overlaps(PhantomBox(other));
}

// Another phantom hears of this one as well.
void World::SetOverlapOfBoth(Phantom* phantom, WorldObject* object, bool overlaps)
{
    SetOverlap(phantom, object, overlaps);
    if (object->collidable.ownerType == OwnerType::kPhantom)
        SetOverlap(static_cast<Phantom*>(object), phantom, overlaps);
}

// Kept sorted. The list is set before the phantom hears of it, as that may come back here.
void World::SetOverlap(Phantom* phantom, WorldObject* object, bool overlaps)
{
    const Overlap other = &object->collidable;
    std::vector<Overlap>& touching = phantom->touching;
    const auto it = std::lower_bound(touching.begin(), touching.end(), other, std::less<Overlap>());
    const bool had = it != touching.end() && *it == other;
    if (had == overlaps)
        return;
    if (overlaps)
    {
        touching.insert(it, other);
        phantom->OverlapAdded(other);
    }
    else
    {
        touching.erase(it);
        phantom->OverlapRemoved(other);
    }
}

void World::UpdateOverlaps(Phantom* phantom)
{
    if (phantom->world != this)
        return;
    const JPH::AABox around = PhantomBox(*phantom);
    BodyFinder finder;
    if (around.IsValid())
        m_system->GetBroadPhaseQuery().CollideAABox(around, finder);
    std::vector<Overlap> now;
    for (const JPH::BodyID& id : finder.found)
    {
        const JPH::Body* const jolt = m_system->GetBodyLockInterfaceNoLock().TryGetBody(id);
        if (!jolt)
            continue;
        const auto* const body = reinterpret_cast<const RigidBody*>(static_cast<uintptr_t>(jolt->GetUserData()));
        if (Overlaps(*phantom, around, *body))
            now.push_back(&body->collidable);
    }
    for (const Phantom* const other : phantoms)
    {
        if (around.IsValid() && PhantomsOverlap(*phantom, around, *other))
            now.push_back(&other->collidable);
    }
    std::sort(now.begin(), now.end(), std::less<Overlap>());
    if (now == phantom->touching)
        return;

    const std::vector<Overlap> before = phantom->touching;
    Lock();
    for (const Overlap other : before)
    {
        if (!std::binary_search(now.begin(), now.end(), other, std::less<Overlap>()))
            SetOverlapOfBoth(phantom, RootOf(other)->owner, false);
    }
    for (const Overlap other : now)
        SetOverlapOfBoth(phantom, RootOf(other)->owner, true);
    Unlock();
}

void World::BodyMoved(RigidBody* body)
{
    if (body->world != this)
        return;
    Lock();
    for (std::size_t i = 0; i < phantoms.size(); ++i)
        SetOverlap(phantoms[i], body, Overlaps(*phantoms[i], PhantomBox(*phantoms[i]), *body));
    Unlock();
}
} // namespace physics

using physics::AsPhantom;

// 0x8296C348
HavokAabbPhantom::HavokAabbPhantom(const Vec4* aabb, uint32_t collisionFilterInfo)
    : Phantom(nullptr, collisionFilterInfo), box{aabb[0], aabb[1]}
{
}

void HavokAabbPhantom::AddOverlappingCollidable(const HavokCdBody* collidable_)
{
    Phantom::OverlapAdded(collidable_);
}

void HavokAabbPhantom::RemoveOverlappingCollidable(const HavokCdBody* collidable_)
{
    Phantom::OverlapRemoved(collidable_);
}

void HavokAabbPhantom::WorldBox(Vec4* aabb) const
{
    aabb[0] = box[0];
    aabb[1] = box[1];
}

HavokReferencedObject* HavokAabbPhantom::ClonePhantom() const
{
    auto* const copy = new HavokAabbPhantom(box, collidable.filterInfo);
    copy->memSizeAndFlags = sizeof(HavokAabbPhantom);
    copy->listeners = listeners;
    copy->properties = properties;
    return copy;
}

HavokReferencedObject* hkpAabbPhantom_ctor(void* phantom, const Vec4* aabb, uint32_t collisionFilterInfo)
{
    return new (phantom) HavokAabbPhantom(aabb, collisionFilterInfo);
}

// 0x8296BA68
void hkpAabbPhantom_SetAabb(HavokAabbPhantom* phantom, const Vec4* aabb)
{
    phantom->box[0] = aabb[0];
    phantom->box[1] = aabb[1];
    if (phantom->world)
        phantom->world->PhantomMoved(phantom);
}

// 0x8296CA08
HavokReferencedObject* hkpSimpleShapePhantom_ctor(void* phantom, const void* shape, const Matrix44* transform,
                                                  uint32_t collisionFilterInfo)
{
    return new (phantom) physics::ShapePhantom(physics::AsShape(shape), *transform, collisionFilterInfo);
}

// 0x829784F8
void hkpShapePhantom_setTransform(void* phantom, const Matrix44* transform)
{
    auto* const own = static_cast<physics::ShapePhantom*>(AsPhantom(phantom));
    own->transform = *transform;
    if (own->world)
        own->world->PhantomMoved(own);
}

// 0x82970E18
void hkpPhantom_addPhantomOverlapListener(HavokAabbPhantom* phantom, HavokPhantomOverlapListener* listener)
{
    std::vector<HavokPhantomOverlapListener*>& listeners = phantom->listeners;
    const auto free = std::find(listeners.begin(), listeners.end(), nullptr);
    if (free != listeners.end())
        *free = listener;
    else
        listeners.push_back(listener);
}

// 0x82970D30
void hkpPhantom_removePhantomOverlapListener(HavokAabbPhantom* phantom, HavokPhantomOverlapListener* listener)
{
    std::replace(phantom->listeners.begin(), phantom->listeners.end(), listener,
                 static_cast<HavokPhantomOverlapListener*>(nullptr));
}

uint32_t HavokPhantom_Type(const void* phantom)
{
    return static_cast<const physics::Phantom*>(phantom)->PhantomType();
}

HavokReferencedObject* HavokPhantom_Clone(const void* phantom)
{
    return static_cast<const physics::Phantom*>(phantom)->ClonePhantom();
}

void HavokPhantom_Aabb(const void* phantom, Vec4* aabb)
{
    static_cast<const physics::Phantom*>(phantom)->WorldBox(aabb);
}

Matrix44 HavokPhantom_Transform(const void* phantom)
{
    return *static_cast<const physics::Phantom*>(phantom)->collidable.transform;
}

void* HavokPhantom_World(void* phantom)
{
    return AsPhantom(phantom)->world;
}

int32_t HavokPhantom_OverlapCount(void* phantom)
{
    return static_cast<int32_t>(AsPhantom(phantom)->overlaps.size());
}

const HavokCdBody* HavokPhantom_OverlapCollidable(void* phantom, int32_t index)
{
    return AsPhantom(phantom)->overlaps[static_cast<std::size_t>(index)];
}

void* HavokPhantom_OverlapUserData(void* phantom, int32_t index)
{
    const physics::Collidable* const other = physics::RootOf(HavokPhantom_OverlapCollidable(phantom, index));
    return other->ownerType == physics::OwnerType::kEntity ? other->owner->userData : nullptr;
}
