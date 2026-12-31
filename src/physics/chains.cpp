#include <algorithm>
#include <iterator>
#include <new>
#include <utility>
#include <vector>

#include "physics/constraints.h"
#include "physics/world.h"

namespace
{
using namespace physics;

void Reference(HavokReferencedObject* object)
{
    if (object)
        hkReferencedObject_addReference(object);
}

void Release(void* object)
{
    if (object)
        hkReferencedObject_removeReference(object);
}

template <typename T>
T* Items(const HavokArray& array)
{
    return static_cast<T*>(array.data);
}

void FreeArray(HavokArray* array)
{
    if (array->capacityAndFlags >= 0 && array->data)
        physics::Free(array->data);
    *array = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
}

template <typename T>
void Append(HavokArray* array, const T& item)
{
    if (array->size == (array->capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(array, static_cast<int32_t>(sizeof(T)));
    Items<T>(*array)[array->size++] = item;
}

// What a world holds for the game's chain: a joint for each link, between a body and the next.
class Chain final : public ConstraintInstance
{
public:
    explicit Chain(HavokConstraintChainInstance* owner)
        : ConstraintInstance(nullptr, nullptr, owner->chainData, 1), m_owner(owner)
    {
        memSizeAndFlags = sizeof(Chain);
    }

    // The game only changes a chain out of the world, so the bodies stay those it came in with.
    int32_t BodyCount() const override
    {
        if (world)
            return static_cast<int32_t>(m_bodies.size());
        return m_owner ? m_owner->entities.size : 0;
    }
    RigidBody* BodyAt(int32_t index) const override
    {
        if (index < 0 || index >= BodyCount())
            return nullptr;
        return world ? m_bodies[static_cast<std::size_t>(index)] : AsBody(Items<void*>(m_owner->entities)[index]);
    }
    HavokReferencedObject* Handle() override { return m_owner; }

    void Attach(World& into) override
    {
        if (world || !m_owner)
            return;
        m_bodies.clear();
        for (int32_t i = 0; i < m_owner->entities.size; ++i)
        {
            m_bodies.push_back(AsBody(Items<void*>(m_owner->entities)[i]));
            Reference(m_bodies.back());
        }
        Reference(m_owner);
        ConstraintInstance::Attach(into);
    }

    void Detach(World& from) override
    {
        if (!world)
            return;
        m_links.clear();
        const std::vector<RigidBody*> held = m_bodies;
        for (RigidBody* const body : held)
        {
            std::erase(body->constraints, this);
            body->Activate();
        }
        ConstraintInstance::Detach(from);
        m_bodies.clear();
        for (RigidBody* const body : held)
            Release(body);
        Release(m_owner); // may be its last
    }

    void Rebuild() override
    {
        for (Link& link : m_links)
            if (link.joint)
                link.joint->Invalidate();
    }

    void BeforeStep(float length) override
    {
        if (!world || !m_owner || m_bodies.size() < 2 || !(length > 0.0f))
            return;
        const auto* const chain = dynamic_cast<const ChainData*>(data);
        if (!chain)
            return;
        const auto count = std::min(static_cast<std::size_t>(std::max(chain->links.size, 0)), m_bodies.size() - 1);
        m_links.resize(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            if (m_bodies[i]->jolt && m_bodies[i + 1]->jolt)
                Update(*chain, i, length);
        }
    }

    void AfterStep(float) override {}
    void OwnerGone() { m_owner = nullptr; }

private:
    struct Link
    {
        std::unique_ptr<Joint> joint;
        JPH::Quat rest = JPH::Quat::sIdentity(); // a powered link's first target, which one of its frames keeps
    };

    void Update(const ChainData& chain, std::size_t index, float length)
    {
        switch (chain.type)
        {
        case kConstraintBallSocketChain:
        {
            const HavokBallSocketLink& from = Items<HavokBallSocketLink>(chain.links)[index];
            BallSocketData link;
            link.pivotA = from.pivotA;
            link.pivotB = from.pivotB;
            Update(link, index, length);
            break;
        }
        case kConstraintStiffSpringChain:
        {
            const StiffSpringLink& from = Items<StiffSpringLink>(chain.links)[index];
            StiffSpringData link;
            link.pivotA = from.pivotA;
            link.pivotB = from.pivotB;
            link.length = from.length;
            Update(link, index, length);
            break;
        }
        case kConstraintPoweredChain:
            UpdatePowered(Items<HavokPoweredLink>(chain.links)[index], index, length);
            break;
        default:
            break;
        }
    }

    // 0x82972888. Havok drives A turned by the target onto B turned by the other rotation, or with switchesTarget
    // B turned by the target onto A turned by the other; a ragdoll without limits does the same.
    void UpdatePowered(const HavokPoweredLink& from, std::size_t index, float length)
    {
        const JPH::Quat target = ToJoltQuat(from.targetA);
        const JPH::Quat other = ToJoltQuat(from.targetB);
        JPH::Quat& rest = m_links[index].rest;
        if (!m_links[index].joint)
            rest = target;

        const bool switched = from.switchesTarget != 0;
        RagdollData link;
        link.frameA = FromJolt(JPH::Mat44::sRotationTranslation(switched ? other : rest, ToJolt(from.pivotA)));
        link.frameB = FromJolt(JPH::Mat44::sRotationTranslation(switched ? rest : other, ToJolt(from.pivotB)));
        const JPH::Quat frameAInB = switched ? target : other * target.Conjugated() * rest;
        std::copy_n(FromJolt(JPH::Mat44::sRotation(frameAInB)).r, 3, link.target);
        link.angles.twist.enabled = false;
        link.angles.cone.enabled = false;
        link.angles.planes.enabled = false;
        link.frictionEnabled = false;
        link.motorsEnabled = true;
        for (int32_t i = 0; i < 3; ++i)
        {
            link.motors[i] = static_cast<ConstraintMotor*>(from.motors[i]);
            Reference(link.motors[i]); // the data's own, dropped with it
        }
        Update(link, index, length);
    }

    void Update(const ConstraintData& link, std::size_t index, float length)
    {
        // Havok solves a whole chain at once; Jolt goes link by link, and needs more turns the longer it is.
        constexpr uint32_t kTurnsPerLink = 2;
        constexpr uint32_t kMostTurns = 60;
        std::unique_ptr<Joint>& joint = m_links[index].joint;
        if (!joint)
        {
            joint = MakeJoint(*world, *m_bodies[index], *m_bodies[index + 1], link);
            const uint32_t turns = std::min(static_cast<uint32_t>(m_links.size()) * kTurnsPerLink, kMostTurns);
            joint->velocitySteps = std::max(turns, uint32_t{world->Jolt().GetPhysicsSettings().mNumVelocitySteps});
        }
        joint->SetInverseMassFactors(hasMassFactors ? massFactors[0] : 1.0f, hasMassFactors ? massFactors[1] : 1.0f);
        joint->Update(link, length);
    }

    HavokConstraintChainInstance* m_owner; // null once it's gone; with a reference while in a world
    std::vector<RigidBody*> m_bodies;      // while in a world, with a reference each
    std::vector<Link> m_links;
};

PoweredChainMapper& AsMapper(void* mapper)
{
    return *static_cast<PoweredChainMapper*>(static_cast<HavokReferencedObject*>(mapper));
}

// The links of the mapper's chains that the one of its own drives.
template <typename Call>
void ForTargets(void* mapper, uint32_t link, const Call& call)
{
    const PoweredChainMapper& own = AsMapper(mapper);
    const PoweredChainMapper::Link& from = Items<PoweredChainMapper::Link>(own.links)[link];
    for (int32_t i = 0; i < from.numTargets; ++i)
    {
        const PoweredChainMapper::Target& target = Items<PoweredChainMapper::Target>(own.targets)[from.firstTarget + i];
        call(Items<HavokPoweredLink>(target.chainData->links)[target.infoIndex]);
    }
}
} // namespace

namespace physics
{
ConstraintInstance* NewChain(HavokConstraintChainInstance* owner)
{
    return new Chain(owner);
}

void ForgetChain(ConstraintInstance* chain)
{
    static_cast<Chain*>(chain)->OwnerGone();
}

ChainData::~ChainData()
{
    FreeArray(&links);
}

// A link the game put in front starts as a copy of the next one, without references of its own on the motors.
PoweredChainData::~PoweredChainData()
{
    const HavokPoweredLink* const items = Items<HavokPoweredLink>(links);
    for (int32_t i = 0; i < links.size; ++i)
    {
        if (i + 1 < links.size && std::equal(std::begin(items[i].motors), std::end(items[i].motors), items[i + 1].motors))
            continue;
        for (HavokReferencedObject* const motor : items[i].motors)
            Release(motor);
    }
}

// 0x829DD570
PoweredChainMapper::~PoweredChainMapper()
{
    for (int32_t i = 0; i < links.size; ++i)
        Release(Items<Link>(links)[i].limitConstraint);
    for (int32_t i = 0; i < chains.size; ++i)
        Release(Items<HavokConstraintChainInstance*>(chains)[i]);
    FreeArray(&links);
    FreeArray(&targets);
    FreeArray(&chains);
}
} // namespace physics

// ---- The chain's instance ----

// 0x82971450
HavokConstraintChainInstance::HavokConstraintChainInstance(HavokReferencedObject* data)
    : instance(nullptr), chainData(data), firstEntity(nullptr), secondEntity(nullptr), entities{nullptr, 0, kHavokArrayDontDeallocate}
{
    referenceCount = 1;
    Reference(data);
    instance = NewChain(this);
}

// 0x829715B8
HavokConstraintChainInstance::~HavokConstraintChainInstance()
{
    ForgetChain(instance);
    Release(instance);
    for (int32_t i = 0; i < entities.size; ++i)
        Release(Items<void*>(entities)[i]);
    FreeArray(&entities);
    Release(firstEntity);
    Release(secondEntity);
    Release(chainData);
}

// 0x82971510
void hkpConstraintChainInstance_addEntity(HavokConstraintChainInstance* chain, void* entity)
{
    if (chain->entities.size < 2)
    {
        void** const slot = !chain->firstEntity ? &chain->firstEntity : !chain->secondEntity ? &chain->secondEntity : nullptr;
        if (slot)
        {
            *slot = entity;
            hkReferencedObject_addReference(entity);
        }
    }
    Append<void*>(&chain->entities, entity);
    hkReferencedObject_addReference(entity);
}

// ---- The chains' data ----

// 0x82971780
HavokReferencedObject* hkpBallSocketChainData_ctor(void* data)
{
    return new (data) BallSocketChainData();
}

// 0x82971D18
HavokReferencedObject* hkpStiffSpringChainData_ctor(void* data)
{
    return new (data) StiffSpringChainData();
}

// 0x82972538
HavokReferencedObject* hkpPoweredChainData_ctor(void* data)
{
    return new (data) PoweredChainData();
}

// 0x829718F0
void hkpBallSocketChainData_AddPivots(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB)
{
    Append(&static_cast<ChainData*>(data)->links, HavokBallSocketLink{*pivotA, *pivotB});
}

// 0x82971E98
void hkpStiffSpringChainData_AddPivotsAndLength(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                                float length)
{
    Append(&static_cast<ChainData*>(data)->links, StiffSpringLink{*pivotA, *pivotB, length});
}

// 0x82972738
void hkpPoweredChainData_AddPivotsAndMotors(HavokReferencedObject* data, const Vec4* pivotA, const Vec4* pivotB,
                                            const Vec4* target, HavokReferencedObject* motorX,
                                            HavokReferencedObject* motorY, HavokReferencedObject* motorZ)
{
    HavokPoweredLink link{};
    link.pivotA = *pivotA;
    link.pivotB = *pivotB;
    link.targetA = *target;
    link.targetB = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // unk_82DA49B0
    link.motors[0] = motorX;
    link.motors[1] = motorY;
    link.motors[2] = motorZ;
    for (HavokReferencedObject* const motor : link.motors)
        Reference(motor);
    Append(&static_cast<ChainData*>(data)->links, link);
}

HavokArray* HavokBallSocketChain_Links(HavokReferencedObject* data)
{
    return &static_cast<ChainData*>(data)->links;
}

HavokArray* HavokPoweredChain_Links(HavokReferencedObject* data)
{
    return &static_cast<ChainData*>(data)->links;
}

void HavokChainData_SetTauAndDamping(HavokReferencedObject* data, float tau, float damping)
{
    auto* const own = static_cast<ChainData*>(data);
    own->tau = tau;
    own->damping = damping;
}

void HavokBallSocketChain_SetMaxErrorDistance(HavokReferencedObject* data, float maxErrorDistance)
{
    static_cast<BallSocketChainData*>(data)->maxErrorDistance = maxErrorDistance;
}

void HavokStiffSpringChain_SetCfm(HavokReferencedObject* data, float cfm)
{
    static_cast<StiffSpringChainData*>(data)->cfm = cfm;
}

void HavokPoweredChain_SetCfmScales(HavokReferencedObject* data, float angularCfmScale, float linearCfmScale)
{
    auto* const own = static_cast<PoweredChainData*>(data);
    own->cfmAngMul = angularCfmScale;
    own->cfmLinMul = linearCfmScale;
}

// ---- The powered chains' mapper ----

const HavokArray* hkpPoweredChainMapper_Chains(const void* mapper)
{
    return &AsMapper(const_cast<void*>(mapper)).chains;
}

// 0x829DC628
void hkpPoweredChainMapper_AddConstraintsToWorld(void* world, void* chain)
{
    const PoweredChainMapper& own = AsMapper(chain);
    for (int32_t i = 0; i < own.chains.size; ++i)
        hkpWorld_AddConstraint(world, Items<HavokConstraintChainInstance*>(own.chains)[i]);
    for (int32_t i = 0; i < own.links.size; ++i)
    {
        if (HavokReferencedObject* const limits = Items<PoweredChainMapper::Link>(own.links)[i].limitConstraint)
            hkpWorld_AddConstraint(world, limits);
    }
}

// 0x829DC6C0
void hkpPoweredChainMapper_RemoveConstraintsFromWorld(void* world, void* chain)
{
    const PoweredChainMapper& own = AsMapper(chain);
    int32_t result;
    for (int32_t i = 0; i < own.chains.size; ++i)
        hkpWorld_RemoveConstraint(&result, world, Items<HavokConstraintChainInstance*>(own.chains)[i]);
    for (int32_t i = 0; i < own.links.size; ++i)
    {
        if (HavokReferencedObject* const limits = Items<PoweredChainMapper::Link>(own.links)[i].limitConstraint)
            hkpWorld_RemoveConstraint(&result, world, limits);
    }
}

// 0x829DC878
void hkpPoweredChainMapper_SetTargetRotation(void* chain, uint32_t link, const Vec4* rotation)
{
    ForTargets(chain, link, [rotation](HavokPoweredLink& target) { target.targetA = *rotation; });
}

// 0x829DD710. The chains that drive the link share the forces.
void hkpPoweredChainMapper_SetForceLimits(void* chain, uint32_t link, int32_t axis, float minForce, float maxForce)
{
    int32_t count = 0;
    ForTargets(chain, link, [axis, &count](const HavokPoweredLink& target) { count += target.motors[axis] ? 1 : 0; });
    if (!count)
        return;
    const float share = 1.0f / static_cast<float>(count);
    ForTargets(chain, link, [axis, share, minForce, maxForce](const HavokPoweredLink& target) {
        if (auto* const motor = static_cast<ConstraintMotor*>(target.motors[axis]))
        {
            motor->minForce = minForce * share;
            motor->maxForce = maxForce * share;
        }
    });
}
