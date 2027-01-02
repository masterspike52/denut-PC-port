#include <algorithm>
#include <cmath>
#include <cstring>

#include "physics/world.h"

#pragma warning(push, 0)
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
#pragma warning(pop)

// Jolt's contacts, told to the game's hkpCollisionListeners as Havok's.

namespace
{
constexpr uint8_t kResponseReporting = 2; // felt but not pushed
constexpr uint8_t kResponseNone = 3;
constexpr uint16_t kNoId = 0xFFFF;
constexpr int32_t kAddedType = 1; // the events'
constexpr int32_t kRejected = 1;
constexpr float kRestitutionScale = 128.0f; // a point's properties keep it as a byte
constexpr uint8_t kWakeSteps = 2;           // what a contact that slept may take to be found again
constexpr float kDeepest = 0.75f; // of its radius, what one thing may go into another in a step and still be pushed out

physics::RigidBody* BodyOf(const JPH::Body& body)
{
    return reinterpret_cast<physics::RigidBody*>(static_cast<uintptr_t>(body.GetUserData()));
}

Vec4 Negated(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

// Its normal is toward body A, and w the distance along it.
HavokContactPoint ReadPoint(const JPH::ContactManifold& manifold, int32_t index)
{
    const auto at = static_cast<JPH::uint>(index);
    const JPH::Vec3 on1 = manifold.GetWorldSpaceContactPointOn1(at);
    const JPH::Vec3 on2 = manifold.GetWorldSpaceContactPointOn2(at);
    const float distance = (on2 - on1).Dot(manifold.mWorldSpaceNormal);
    return HavokContactPoint{physics::FromJolt(on2), physics::FromJolt(-manifold.mWorldSpaceNormal, distance)};
}

// The contact a point's properties belong to is kept in the bytes only Havok's solver uses.
void SetOwner(HavokContactPointProperties& properties, physics::Contact* contact)
{
    static_assert(sizeof(contact) <= sizeof(properties.solverData));
    std::memcpy(properties.solverData, &contact, sizeof(contact));
}

physics::Contact* Owner(const HavokContactPointProperties& properties)
{
    physics::Contact* contact;
    std::memcpy(&contact, properties.solverData, sizeof(contact));
    return contact;
}

// How fast body A leaves body B at a point.
float PartingSpeed(const physics::Contact& contact, const HavokContactPoint& point)
{
    const JPH::Vec3 at = physics::ToJolt(point.position);
    return (contact.bodyA->PointVelocity(at) - contact.bodyB->PointVelocity(at)).Dot(physics::ToJolt(point.normal));
}

// Jolt makes contacts a little before the bodies touch.
bool MeetsWithin(const physics::Contact& contact, float time)
{
    return std::any_of(contact.points, contact.points + contact.count, [&contact, time](const HavokContactPoint& point) {
        return point.normal.w + PartingSpeed(contact, point) * time <= 0.0f;
    });
}

float InnerRadius(const JPH::Body& body, const JPH::SubShapeID& part)
{
    JPH::SubShapeID rest;
    const JPH::Shape* const leaf = body.GetShape()->GetLeafShape(part, rest);
    return leaf ? leaf->GetInnerRadius() : 0.0f;
}

// Jolt stops a body for the rest of a step where its way meets another, which Havok doesn't.
// So a load would stop its trailer, and it's only worth it for what would otherwise go right through.
bool WouldMissEachOther(const JPH::Body& body1, const JPH::Body& body2, const JPH::CollideShapeResult& result,
                        float time)
{
    const JPH::Vec3 normal = result.mPenetrationAxis.NormalizedOr(JPH::Vec3::sZero());
    const float way = (body1.GetLinearVelocity() - body2.GetLinearVelocity()).Dot(normal) * time;
    return way > kDeepest * std::max(InnerRadius(body1, result.mSubShapeID1), InnerRadius(body2, result.mSubShapeID2));
}
} // namespace

namespace physics
{
BodyChain::BodyChain(const Collidable& root, const ShapePath& path, bool withCollection) : m_leaf(&root)
{
    int32_t used = 0;
    if (withCollection && path.count > 1 && root.shape->type == kShapeMoppTree)
    {
        m_bodies[used] = HavokCdBody{static_cast<const MoppTreeShape*>(root.shape)->collection, 0, root.transform, m_leaf};
        m_leaf = &m_bodies[used++];
    }
    for (int32_t i = 1; i < path.count; ++i)
    {
        m_bodies[used] = HavokCdBody{path.levels[i].shape, path.levels[i].key, root.transform, m_leaf};
        m_leaf = &m_bodies[used++];
    }
}

// The world's listeners, then body A's and body B's. Any of them may take itself or others off as it's called.
template <typename Call>
void World::ForListeners(const Contact& contact, const Call& call)
{
    const auto each = [&call](const std::vector<HavokCollisionListener*>& listeners, RigidBody* body) {
        for (std::size_t i = 0; i < listeners.size(); ++i)
        {
            if (listeners[i])
                call(listeners[i], body);
        }
    };
    each(m_listeners, nullptr);
    each(contact.bodyA->collisionListeners, contact.bodyA);
    each(contact.bodyB->collisionListeners, contact.bodyB);
}

uint16_t World::NewContactId()
{
    if (!m_freeIds.empty())
    {
        const uint16_t id = m_freeIds.back();
        m_freeIds.pop_back();
        return id;
    }
    return m_nextId < kNoId - 1 ? m_nextId++ : m_nextId;
}

JPH::ValidateResult World::OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg,
                                             const JPH::CollideShapeResult& result)
{
    const RigidBody* const a = BodyOf(body1);
    const RigidBody* const b = BodyOf(body2);
    if (a->responseType == kResponseNone || b->responseType == kResponseNone)
        return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
    if (!m_inPlace && body1.IsDynamic() && body2.IsDynamic() && !WouldMissEachOther(body1, body2, result, stepLength))
        return JPH::ValidateResult::RejectContact;
    const HavokShape* const shapeA = a->collidable.shape;
    const HavokShape* const shapeB = b->collidable.shape;
    if (!shapeA->IsContainer() && !shapeB->IsContainer())
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;

    const auto collide = [this](uint32_t x, uint32_t y) { return physics::Collide(filter, x, y); };
    const ShapePath pathA(shapeA, result.mSubShapeID1, a->IsDynamic());
    const ShapePath pathB(shapeB, result.mSubShapeID2, b->IsDynamic());
    // Two containers' children go by each other's filter info (0x82344570), a lone one's by the other root's.
    const bool both = pathA.count > 1 && pathB.count > 1;
    const int32_t from = both ? 2 : 1;
    const bool accepts = pathA.IsEnabled() && pathB.IsEnabled() &&
                         (!both || collide(pathA.FilterInfo(1), pathB.FilterInfo(1))) &&
                         pathA.Collides(b->collidable.filterInfo, collide, from) &&
                         pathB.Collides(a->collidable.filterInfo, collide, from);
    return accepts ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::RejectContact;
}

void World::OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                           JPH::ContactSettings& settings)
{
    Touch(body1, body2, manifold, settings);
}

void World::OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                               JPH::ContactSettings& settings)
{
    Touch(body1, body2, manifold, settings);
}

// Jolt drops the contacts of bodies that fall asleep, which Havok keeps.
void World::OnContactRemoved(const JPH::SubShapeIDPair& pair)
{
    const auto it = m_contacts.find(pair);
    if (it == m_contacts.end())
        return;
    Contact& contact = it->second;
    if (!contact.bodyA->IsActive() && !contact.bodyB->IsActive())
    {
        contact.asleep = 1;
        return;
    }
    while (contact.count > 0)
        RemovePoint(contact, --contact.count);
    m_contacts.erase(it);
}

void World::DropWokenContacts()
{
    for (auto it = m_contacts.begin(); it != m_contacts.end();)
    {
        Contact& contact = it->second;
        if (!contact.asleep || (!contact.bodyA->IsActive() && !contact.bodyB->IsActive()) ||
            contact.asleep++ < kWakeSteps)
        {
            ++it;
            continue;
        }
        while (contact.count > 0)
            RemovePoint(contact, --contact.count);
        it = m_contacts.erase(it);
    }
}

void World::RemoveContactsOf(const RigidBody* body)
{
    // Taken out first, as what a listener does may come back here.
    std::vector<ContactMap::node_type> gone;
    for (auto it = m_contacts.begin(); it != m_contacts.end();)
    {
        const auto next = std::next(it);
        if (it->second.bodyA == body || it->second.bodyB == body)
            gone.push_back(m_contacts.extract(it));
        it = next;
    }
    for (ContactMap::node_type& node : gone)
    {
        Contact& contact = node.mapped();
        while (contact.count > 0)
            RemovePoint(contact, --contact.count);
    }
}

void World::Touch(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                  JPH::ContactSettings& settings)
{
    const JPH::SubShapeIDPair pair(body1.GetID(), manifold.mSubShapeID1, body2.GetID(), manifold.mSubShapeID2);
    const auto [it, isNew] = m_contacts.try_emplace(pair);
    Contact& contact = it->second;
    if (isNew)
    {
        contact.bodyA = BodyOf(body1);
        contact.bodyB = BodyOf(body2);
    }
    contact.asleep = 0;

    const int32_t before = contact.count;
    const int32_t count =
        std::min(static_cast<int32_t>(manifold.mRelativeContactPointsOn1.size()), Contact::kMaxPoints);
    for (int32_t i = before - 1; i >= count; --i)
        RemovePoint(contact, i);
    contact.count = count;
    bool offers = count > before;
    for (int32_t i = 0; i < count; ++i)
    {
        contact.points[i] = ReadPoint(manifold, i);
        offers |= i < before && contact.ids[i] == kNoId;
    }

    if (offers)
    {
        const Collidable& rootA = contact.bodyA->collidable;
        const Collidable& rootB = contact.bodyB->collidable;
        const ShapePath pathA(rootA.shape, manifold.mSubShapeID1, contact.bodyA->IsDynamic());
        const ShapePath pathB(rootB.shape, manifold.mSubShapeID2, contact.bodyB->IsDynamic());
        const BodyChain chainA(rootA, pathA);
        const BodyChain chainB(rootB, pathB);
        contact.keyA = pathA.LeafKey();
        contact.keyB = pathB.LeafKey();
        for (int32_t i = 0; i < count; ++i)
        {
            if (i >= before || contact.ids[i] == kNoId)
                OfferPoint(contact, i, chainA.Leaf(), chainB.Leaf());
        }
    }
    ProcessContact(contact);
    Settle(contact, body1, body2, manifold, settings);
}

void World::OfferPoint(Contact& contact, int32_t index, const HavokCdBody* leafA, const HavokCdBody* leafB)
{
    const RigidBody* const a = contact.bodyA;
    const RigidBody* const b = contact.bodyB;
    const HavokContactPoint& point = contact.points[index];
    HavokContactPointProperties& properties = contact.properties[index];
    properties = HavokContactPointProperties{};
    SetOwner(properties, &contact);
    const float friction = std::sqrt(std::max(a->friction * b->friction, 0.0f));
    hkUFloat8_assignFloat(&properties.friction, &friction);
    const float restitution = std::sqrt(std::max(a->restitution * b->restitution, 0.0f)) * kRestitutionScale;
    properties.restitution = static_cast<uint8_t>(std::min(restitution, 255.0f));
    contact.ids[index] = NewContactId();
    contact.limitOnB[index] = false;

    const float parting = PartingSpeed(contact, point);
    HavokContactPointAddedEvent added{};
    added.bodyA = leafA;
    added.bodyB = leafB;
    added.type = kAddedType;
    added.contactPoint = &point;
    added.properties = &properties;
    added.separatingSpeed = parting;
    added.constraint = &contact;
    ForListeners(contact, [&added](HavokCollisionListener* listener, RigidBody* body) {
        added.callbackBody = body;
        listener->contactPointAddedCallback(&added);
    });
    if (added.isRejected == kRejected)
    {
        m_freeIds.push_back(contact.ids[index]);
        contact.ids[index] = kNoId;
        return;
    }

    HavokContactPointConfirmedEvent confirmed{};
    confirmed.bodyA = &a->collidable;
    confirmed.bodyB = &b->collidable;
    confirmed.contactPoint = &point;
    confirmed.properties = &properties;
    confirmed.separatingSpeed = parting;
    confirmed.type = kAddedType;
    ForListeners(contact, [&confirmed](HavokCollisionListener* listener, RigidBody* body) {
        confirmed.callbackBody = body;
        listener->contactPointConfirmedCallback(&confirmed);
    });
    contact.stepsToProcess = 0;
}

void World::RemovePoint(Contact& contact, int32_t index)
{
    const uint16_t id = contact.ids[index];
    if (id == kNoId)
        return;
    HavokContactPointRemovedEvent removed{id, &contact.properties[index], contact.bodyA, contact.bodyB, nullptr};
    ForListeners(contact, [&removed](HavokCollisionListener* listener, RigidBody* body) {
        removed.callbackBody = body;
        listener->contactPointRemovedCallback(&removed);
    });
    m_freeIds.push_back(id);
}

// Its points as they now are, every so many steps as the bodies ask.
void World::ProcessContact(Contact& contact)
{
    static HavokProcessedContacts processed;
    static HavokContactProcessEvent event;

    if (contact.stepsToProcess)
    {
        --contact.stepsToProcess;
        return;
    }
    int32_t count = 0;
    for (int32_t i = 0; i < contact.count; ++i)
    {
        if (contact.ids[i] == kNoId)
            continue;
        processed.points[count].contactPoint = contact.points[i];
        event.pointProperties[count++] = &contact.properties[i];
    }
    if (count == 0)
        return;
    contact.stepsToProcess = std::min(contact.bodyA->contactCallbackDelay, contact.bodyB->contactCallbackDelay);
    processed.pointsEnd = processed.points + count;
    processed.constraintOwner = nullptr;
    event.collidableA = &contact.bodyA->collidable;
    event.collidableB = &contact.bodyB->collidable;
    event.contacts = &processed;
    event.contactConstraint = &contact;
    ForListeners(contact, [](HavokCollisionListener* listener, RigidBody* body) {
        event.callbackBody = body;
        listener->contactProcessCallback(&event);
    });
}

// What the listeners made of the contact, for Jolt to solve it by. One manifold has one friction and restitution.
void World::Settle(Contact& contact, const JPH::Body& body1, const JPH::Body& body2,
                   const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
{
    const HavokContactPointProperties* first = nullptr;
    for (int32_t i = 0; i < contact.count && !first; ++i)
    {
        if (contact.ids[i] != kNoId)
            first = &contact.properties[i];
    }
    if (!first || contact.bodyA->responseType == kResponseReporting ||
        contact.bodyB->responseType == kResponseReporting)
    {
        settings.mIsSensor = true;
        return;
    }
    settings.mCombinedFriction = HavokUFloat8_Value(first->friction);
    // Havok bounces a contact once, as it's made. What already lies on something is carried by it, however it's shaken.
    settings.mCombinedRestitution =
        contact.isLanding ? static_cast<float>(first->restitution) / kRestitutionScale : 0.0f;
    contact.isLanding = contact.isLanding && !MeetsWithin(contact, stepLength);
    settings.mInvMassScale1 = settings.mInvInertiaScale1 = contact.inverseMassScaleA;
    settings.mInvMassScale2 = settings.mInvInertiaScale2 = contact.inverseMassScaleB;
    LimitImpulses(contact, body1, body2, manifold, settings);
}

// A part gives no more push than it breaks off at. Jolt can't limit a contact, so the pushes are given here instead.
void World::LimitImpulses(Contact& contact, const JPH::Body& body1, const JPH::Body& body2,
                          const JPH::ContactManifold& manifold, JPH::ContactSettings& settings)
{
    const auto isLimited = [&contact](int32_t i) { return contact.ids[i] != kNoId && contact.properties[i].maxImpulse; };
    bool limited = false;
    for (int32_t i = 0; i < contact.count; ++i)
        limited |= isLimited(i);
    if (!limited)
        return;

    JPH::CollisionEstimationResult estimate;
    JPH::EstimateCollisionResponse(body1, body2, manifold, estimate, settings);
    const auto impulseAt = [&estimate](int32_t i) { return estimate.mContactImpulse[static_cast<JPH::uint>(i)]; };
    const auto limitAt = [&contact](int32_t i) { return HavokUFloat8_Value(contact.properties[i].maxImpulse); };
    bool breached = false;
    for (int32_t i = 0; i < contact.count; ++i)
    {
        if (!isLimited(i) || impulseAt(i) < limitAt(i))
            continue;
        breached = true;
        const bool onB = contact.limitOnB[i];
        m_breaches.push_back(Breach{onB ? contact.bodyB : contact.bodyA, onB ? contact.bodyA : contact.bodyB,
                                    onB ? contact.keyB : contact.keyA, contact.points[i], contact.properties[i]});
    }
    if (!breached)
        return;
    settings.mIsSensor = true;
    for (int32_t i = 0; i < contact.count; ++i)
    {
        if (contact.ids[i] == kNoId)
            continue;
        const float impulse = isLimited(i) ? std::min(impulseAt(i), limitAt(i)) : impulseAt(i);
        const Vec4 push = FromJolt(ToJolt(contact.points[i].normal) * impulse);
        contact.bodyA->Activate();
        contact.bodyA->ApplyPointImpulse(push, contact.points[i].position);
        contact.bodyB->Activate();
        contact.bodyB->ApplyPointImpulse(Negated(push), contact.points[i].position);
    }
}
} // namespace physics

// 0x82968AD8
void* HavokContact_GetConstraint(const HavokContactPointConfirmedEvent* event)
{
    return Owner(*event->properties);
}

uint32_t HavokContact_ShapeKey(void* constraint, const HavokContactPointProperties*, const void* body)
{
    const physics::Contact* const contact = physics::AsContact(constraint);
    return contact->bodyA == body ? contact->keyA : contact->keyB;
}
