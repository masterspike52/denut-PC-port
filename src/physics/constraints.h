#pragma once

#include <memory>

#include "physics/bodies.h"
#include "physics/constraint_data.h"

#pragma warning(push, 0)
#include <Jolt/Physics/Constraints/TwoBodyConstraint.h>
#pragma warning(pop)

namespace physics
{
// One Jolt constraint between two bodies in a world, following a constraint data's values from step to step.
// Jolt's first body is the constraint's second, so its angles and positions are A's against B, as the data's are.
class Joint
{
public:
    Joint(World& world, RigidBody& a, RigidBody& b) : m_world(world), m_a(a), m_b(b) {}
    virtual ~Joint();
    Joint(const Joint&) = delete;
    Joint& operator=(const Joint&) = delete;

    // Before a step; the data has to be of the type the joint was made for.
    virtual void Update(const HavokConstraintData& data, float length) = 0;
    // After it: fills the results and gives the sum of its impulses' squares.
    virtual float Results(float* results) = 0;

    void Invalidate() { m_stale = true; } // the next Update makes the Jolt constraint anew
    void SetInverseMassFactors(float a, float b);
    void SetEnabled(bool enabled);
    bool WasActive() const { return m_wasActive; } // in the last step
    void NoteActive();
    bool Joins(const RigidBody* a, const RigidBody* b) const { return &m_a == a && &m_b == b; }

    uint32_t velocitySteps = 0; // the solver's least iterations with it, 0 for the world's own
    float strength = 1.0f;      // a malleable data's over this one, which softens a ball and socket only

protected:
    // Puts the constraint into the world in place of the last one.
    void Put(const JPH::TwoBodyConstraintSettings& settings);
    bool IsStale() const { return m_stale; }
    JPH::TwoBodyConstraint* Inner() const { return m_inner; }

    World& m_world;
    RigidBody& m_a;
    RigidBody& m_b;

private:
    void Remove();

    JPH::Ref<JPH::TwoBodyConstraint> m_inner;
    JPH::Ref<JPH::TwoBodyConstraint> m_added; // the inner one, or what scales the bodies' masses around it
    float m_factorA = 1.0f;
    float m_factorB = 1.0f;
    bool m_enabled = true;
    bool m_stale = true;
    bool m_wasActive = false;
};

// The joint for a data that isn't a breakable, a malleable or a chain's; null for those.
std::unique_ptr<Joint> MakeJoint(World& world, RigidBody& a, RigidBody& b, const HavokConstraintData& data);

// hkpConstraintInstance, and the base of what stands for a chain of them.
class ConstraintInstance : public HavokObject
{
public:
    ConstraintInstance(RigidBody* bodyA, RigidBody* bodyB, HavokReferencedObject* data, uint8_t priority);
    ~ConstraintInstance() override;
    ConstraintInstance(const ConstraintInstance&) = delete;
    ConstraintInstance& operator=(const ConstraintInstance&) = delete;
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    // Every body it holds; a pair's second may be null until a world stands its fixed body in.
    virtual int32_t BodyCount() const { return 2; }
    virtual RigidBody* BodyAt(int32_t index) const { return bodies[index]; }
    // What the game knows it by.
    virtual HavokReferencedObject* Handle() { return this; }

    // Called by the world with all its bodies in it. These also keep the bodies' lists of constraints and wake them;
    // the Jolt constraints are made in the first BeforeStep and go in Detach.
    virtual void Attach(World& world);
    virtual void Detach(World& world);
    // A body's mass centre or what the solver scales its mass by changed. The data's own changes need no call.
    virtual void Rebuild();
    virtual void BeforeStep(float length);
    virtual void AfterStep(float length); // checks a breakable's force; the world is locked, as this may leave it

    float* Results() { return m_live ? m_live->results : nullptr; } // null out of a world
    int8_t Broken() const { return m_live ? m_live->broken : int8_t{0}; }
    void SetBroken(int8_t value);

    RigidBody* bodies[2]; // with a reference each
    HavokReferencedObject* data;
    uint8_t priority;
    uint8_t wantsRuntime = 0; // 0x1D
    const char* name = nullptr;
    uint32_t userData = 0; // 0x24
    float massFactors[2] = {1.0f, 1.0f}; // of the bodies' inverse masses and inertias
    bool hasMassFactors = false;
    World* world = nullptr;

private:
    // What it has only while in a world, the solver's runtime on the Xbox.
    struct Live
    {
        float results[kRuntimeFloats] = {};
        int8_t broken = 0;
        std::unique_ptr<Joint> joint;
        Vec4 velocitiesBefore[2][2]; // each body's linear and angular ones before the step
    };

    std::unique_ptr<Live> m_live;
};

// The instance behind a handle of the game's, which may be an HavokConstraintChainInstance.
ConstraintInstance* AsConstraint(void* constraint);
const ConstraintInstance* AsConstraint(const void* constraint);
// What stands in worlds for the game's chain, with one reference.
ConstraintInstance* NewChain(HavokConstraintChainInstance* owner);
void ForgetChain(ConstraintInstance* chain); // its owner is going
} // namespace physics
