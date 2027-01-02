#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <unordered_map>

#include "physics/bodies.h"
#include "physics/shapes.h"

#pragma warning(push, 0)
#include <Jolt/Core/JobSystem.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#pragma warning(pop)

namespace physics
{
class BreakOffUtil;

// hkpGroupFilter: 32 layers' masks, then sub systems within a system group.
struct GroupFilter final : HavokObject
{
    GroupFilter();
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}
    bool Collide(uint32_t a, uint32_t b) const;

    int32_t nextSystemGroup = 0;
    uint32_t masks[32];
};

// Whether two filter infos collide, true without a filter.
bool Collide(const GroupFilter* filter, uint32_t a, uint32_t b);

// What a hit's body looks like to the game: its leaf's HavokCdBody, whose parents lead up to the root.
class BodyChain
{
public:
    // Only a ray's hit has the collection under a tree as a body of its own.
    BodyChain(const Collidable& root, const ShapePath& path, bool withCollection = false);
    BodyChain(const BodyChain&) = delete;
    BodyChain& operator=(const BodyChain&) = delete;
    const HavokCdBody* Leaf() const { return m_leaf; }

private:
    HavokCdBody m_bodies[ShapePath::kMaxLevels + 1];
    const HavokCdBody* m_leaf;
};

// One Jolt manifold's points as the game's contact listeners know them.
struct Contact
{
    static constexpr int32_t kMaxPoints = 4;

    RigidBody* bodyA = nullptr;
    RigidBody* bodyB = nullptr;
    uint32_t keyA = kNoKey;
    uint32_t keyB = kNoKey;
    int32_t count = 0;
    HavokContactPoint points[kMaxPoints];
    HavokContactPointProperties properties[kMaxPoints];
    uint16_t ids[kMaxPoints]; // 0xFFFF for a rejected point
    bool limitOnB[kMaxPoints]; // whether body B's part is what breaks at the point's highest impulse
    float inverseMassScaleA = 1.0f;
    float inverseMassScaleB = 1.0f;
    uint16_t stepsToProcess = 0;
    uint8_t asleep = 0; // from 1 since both bodies fell asleep, counting the steps one has been awake again
    bool isLanding = true; // until the bodies have met, as only that bounces
};

// A contact point that hit a part harder than it holds.
struct Breach
{
    RigidBody* body; // the part's
    RigidBody* other;
    uint32_t key;
    HavokContactPoint point;
    HavokContactPointProperties properties;
};

struct SubShapePairHash
{
    std::size_t operator()(const JPH::SubShapeIDPair& pair) const { return static_cast<std::size_t>(pair.GetHash()); }
};

// hkpWorld over a Jolt physics system.
class World final : public HavokObject, private JPH::ContactListener
{
public:
    explicit World(const HavokWorldCinfo& info);
    ~World() override;
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    // While the world is locked these wait for its unlocking, as Havok's own queue does.
    void AddEntity(RigidBody* body, bool activate);
    bool RemoveEntity(RigidBody* body); // false when it waits
    void AddPhantom(Phantom* phantom);
    void RemovePhantom(Phantom* phantom);
    void AddConstraint(ConstraintInstance* constraint);
    bool RemoveConstraint(ConstraintInstance* constraint); // likewise
    void AddAction(HavokAction* action);
    void RemoveAction(HavokAction* action);
    void RemoveActionNow(HavokAction* action);

    bool IsLocked() const { return m_locked > 0; }
    bool IsUpdating() const { return m_updating; } // in Jolt's own step
    void Queue(HavokReferencedObject* object, std::function<void()> operation); // holds a reference on the object
    void Lock() { ++m_locked; }
    void Unlock();

    void BeginFrame(float frameTime) { m_frameEnd = m_time + frameTime; }
    void AdvanceTime();
    bool IsFrameDone() const { return m_time == m_frameEnd; }
    double Time() const { return m_time; }
    void Step(float length);

    void SetGravity(const Vec4& value);
    void SetFilter(GroupFilter* value);
    void SetBorder(HavokBroadPhaseBorder* value);
    void AddListener(HavokCollisionListener* listener);
    void RemoveListener(HavokCollisionListener* listener);

    void FilterChanged(RigidBody* body);
    void BodyMoved(RigidBody* body); // other than by a step
    void PhantomMoved(Phantom* phantom) { UpdateOverlaps(phantom); }

    JPH::PhysicsSystem& Jolt() { return *m_system; }
    const JPH::PhysicsSystem& Jolt() const { return *m_system; }

    Vec4 gravity;                   // 0x10
    Vec4 box[2];                    // 0x2D0
    RigidBody* fixedBody = nullptr; // 0x24
    GroupFilter* filter = nullptr;
    HavokToiResourceMgr* toiResourceMgr = nullptr;
    HavokBroadPhaseBorder* border = nullptr;
    float collisionTolerance;
    float castTolerance; // how near a linear cast has to come to hit
    float stepLength = 1.0f / 60.0f;
    std::vector<RigidBody*> bodies;
    std::vector<Phantom*> phantoms;
    std::vector<ConstraintInstance*> constraints;
    std::vector<HavokAction*> actions;
    std::vector<BreakOffUtil*> breakOffUtils;

private:
    using ContactMap = std::unordered_map<JPH::SubShapeIDPair, Contact, SubShapePairHash>;

    JPH::ValidateResult OnContactValidate(const JPH::Body& body1, const JPH::Body& body2, JPH::RVec3Arg baseOffset,
                                          const JPH::CollideShapeResult& result) override;
    void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                        JPH::ContactSettings& settings) override;
    void OnContactPersisted(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
                            JPH::ContactSettings& settings) override;
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override;

    template <typename Call>
    void ForListeners(const Contact& contact, const Call& call);
    void Touch(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold,
               JPH::ContactSettings& settings);
    void OfferPoint(Contact& contact, int32_t index, const HavokCdBody* leafA, const HavokCdBody* leafB);
    void RemovePoint(Contact& contact, int32_t index);
    void ProcessContact(Contact& contact);
    void Settle(Contact& contact, const JPH::Body& body1, const JPH::Body& body2,
                const JPH::ContactManifold& manifold, JPH::ContactSettings& settings);
    void LimitImpulses(Contact& contact, const JPH::Body& body1, const JPH::Body& body2,
                       const JPH::ContactManifold& manifold, JPH::ContactSettings& settings);
    void RemoveContactsOf(const RigidBody* body);
    void DropWokenContacts();
    uint16_t NewContactId();

    void ApplyActions(const HavokStepInfo& step);
    void CheckBorder();
    void UpdateOverlaps(Phantom* phantom);
    bool Overlaps(const Phantom& phantom, const JPH::AABox& box, const RigidBody& body) const;
    bool PhantomsOverlap(const Phantom& phantom, const JPH::AABox& box, const Phantom& other) const;
    JPH::AABox PhantomBox(const Phantom& phantom) const;
    void SetOverlap(Phantom* phantom, WorldObject* object, bool overlaps);
    void SetOverlapOfBoth(Phantom* phantom, WorldObject* object, bool overlaps);

    std::unique_ptr<JPH::BroadPhaseLayerInterface> m_layers;
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilter> m_layerFilter;
    std::unique_ptr<JPH::ObjectLayerPairFilter> m_pairFilter;
    std::unique_ptr<JPH::TempAllocator> m_temporary;
    std::unique_ptr<JPH::JobSystem> m_jobs;
    std::unique_ptr<JPH::PhysicsSystem> m_system;

    std::vector<HavokCollisionListener*> m_listeners; // null once removed, until its slot is used again
    ContactMap m_contacts;
    std::vector<Breach> m_breaches; // this step's
    std::vector<uint16_t> m_freeIds;
    uint16_t m_nextId = 0;

    double m_time = 0.0;     // what the game sees, up to the frame's end
    double m_stepped = 0.0;  // what the steps have reached
    double m_frameEnd = 0.0;
    std::deque<std::function<void()>> m_queue;
    int32_t m_locked = 0;
    bool m_running = false; // the queue is being run
    bool m_updating = false;
    bool m_inPlace = false; // bodies are being collided where they are, not along their way
    int32_t m_added = 0; // since the broadphase was last rebuilt
};

inline World* AsWorld(void* world)
{
    return static_cast<World*>(world);
}

// Havok's contact constraint stands in for the game as the Contact itself.
inline Contact* AsContact(void* constraint)
{
    return static_cast<Contact*>(constraint);
}
} // namespace physics
