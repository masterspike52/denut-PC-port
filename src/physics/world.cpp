#include "physics/world.h"

#include <algorithm>
#include <cfloat>
#include <cstring>

#include "physics/break_off.h"
#include "physics/constraints.h"

#pragma warning(push, 0)
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/PhysicsSettings.h>
#pragma warning(pop)

namespace
{
constexpr int32_t kWorldMemory = 0x310 * 2 + 64;  // what the game's chunks for a world and a filter hold
constexpr int32_t kFilterMemory = 0x100 * 2 + 64;
constexpr JPH::uint kMaxBodies = 10240;
constexpr JPH::uint kMaxBodyPairs = 65536;
constexpr JPH::uint kMaxContacts = 20480;
constexpr JPH::uint kTemporaryMemory = 32 * 1024 * 1024;
constexpr JPH::BroadPhaseLayer kFixedBroadPhaseLayer(0);
constexpr JPH::BroadPhaseLayer kMovingBroadPhaseLayer(1);
constexpr JPH::uint kBroadPhaseLayers = 2;
constexpr int32_t kRebuildAfter = 256; // bodies added before the broadphase is worth making anew
constexpr double kTimeTolerance = 1e-7; // what rounding a frame's steps can leave
constexpr float kWakeDistance = 0.1f; // round a body that's removed

static_assert(sizeof(physics::World) <= kWorldMemory);
static_assert(sizeof(physics::GroupFilter) <= kFilterMemory);

bool IsFixedLayer(JPH::ObjectLayer layer)
{
    return (layer & physics::kFixedLayerBit) != 0;
}

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface
{
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return kBroadPhaseLayers; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
    {
        return IsFixedLayer(layer) ? kFixedBroadPhaseLayer : kMovingBroadPhaseLayer;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
    {
        return layer == kFixedBroadPhaseLayer ? "fixed" : "moving";
    }
#endif
};

class LayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override
    {
        return !IsFixedLayer(layer) || broadPhaseLayer != kFixedBroadPhaseLayer;
    }
};

// By the world's own filter, whichever that is by then.
class PairFilter final : public JPH::ObjectLayerPairFilter
{
public:
    explicit PairFilter(const physics::World* world) : m_world(world) {}
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
    {
        if (IsFixedLayer(a) && IsFixedLayer(b))
            return false;
        return physics::Collide(m_world->filter, a & ~physics::kFixedLayerBit, b & ~physics::kFixedLayerBit);
    }

private:
    const physics::World* m_world;
};

// What a new world has until the game gives it its own. Jolt has no use for either.
class DefaultToiResourceMgr final : public HavokToiResourceMgr
{
public:
    static void* operator new(std::size_t size) { return physics::Allocate(size); }
    static void operator delete(void* p) { physics::Free(p); }
    void CalcStatistics(HavokStatisticsCollector*) override {}
    int32_t BeginToiAndSetupResources(const void*, const void*, HavokToiResources*) override { return 0; }
    int32_t Vf4() override { return 0; }
    int32_t Vf5() override { return 0; }
    void EndToi(const void*, const void*, const HavokToiResources*) override {}
};

// The cinfo's words the game itself doesn't touch, by their Xbox offsets.
template <typename T>
void SetAt(HavokWorldCinfo* info, std::size_t offset, T value)
{
    std::memcpy(reinterpret_cast<uint8_t*>(info) + offset, &value, sizeof(value));
}

template <typename T>
T GetAt(const HavokWorldCinfo& info, std::size_t offset)
{
    T value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(&info) + offset, sizeof(value));
    return value;
}

template <typename T>
bool Contains(const std::vector<T*>& items, const T* item)
{
    return std::find(items.begin(), items.end(), item) != items.end();
}

template <typename T>
void Drop(std::vector<T*>& items, const T* item)
{
    const auto it = std::find(items.begin(), items.end(), item);
    if (it == items.end())
        return;
    *it = items.back();
    items.pop_back();
}
} // namespace

namespace physics
{
GroupFilter::GroupFilter()
{
    referenceCount = 1;
    std::fill(std::begin(masks), std::end(masks), 0xFFFFFFFFu);
}

bool GroupFilter::Collide(uint32_t a, uint32_t b) const
{
    constexpr uint32_t kGroup = 0xFFFF0000u;
    constexpr uint32_t kGrouped = 0xFFFC0000u;
    constexpr uint32_t kLayer = 0x3Fu;
    constexpr uint32_t kSubSystem = 0xFC0u; // 6 bits, and above them the one it doesn't collide with
    if (((a ^ b) & kGroup) != 0 || (a & kGrouped) == 0)
    {
        const uint32_t layerA = a & kLayer;
        const uint32_t layerB = b & kLayer;
        return layerA < 32 && layerB < 32 && ((masks[layerA] >> layerB) & 1) != 0;
    }
    return (((b >> 6) ^ a) & kSubSystem) != 0 && (((a >> 6) ^ b) & kSubSystem) != 0;
}

bool Collide(const GroupFilter* filter, uint32_t a, uint32_t b)
{
    return !filter || filter->Collide(a, b);
}

// 0x82961F50
World::World(const HavokWorldCinfo& info)
    : gravity(info.gravity), box{info.boxMin, info.boxMax}, collisionTolerance(info.collisionTolerance), castTolerance(info.castTolerance),
      m_layers(std::make_unique<BroadPhaseLayers>()), m_layerFilter(std::make_unique<LayerFilter>()),
      m_pairFilter(std::make_unique<PairFilter>(this)),
      m_temporary(std::make_unique<JPH::TempAllocatorImplWithMallocFallback>(kTemporaryMemory)),
      m_jobs(std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs)),
      m_system(std::make_unique<JPH::PhysicsSystem>())
{
    referenceCount = 1;
    m_system->Init(kMaxBodies, 0, kMaxBodyPairs, kMaxContacts, *m_layers, *m_layerFilter, *m_pairFilter);
    m_system->SetGravity(ToJolt(gravity));
    m_system->SetContactListener(this);

    // Jolt's iterations do less than Havok's.
    const int32_t iterations = GetAt<int32_t>(info, 0x7C);
    JPH::PhysicsSettings settings;
    settings.mNumVelocitySteps = static_cast<JPH::uint>(std::clamp(iterations * 2 + 2, 2, 20));
    settings.mAllowSleeping = info.enableDeactivation && info.enableSimulationIslands;
    m_system->SetPhysicsSettings(settings);

    // Havok's triangles are solid from both sides.
    m_system->SetSimCollideBodyVsBody([this](const JPH::Body& body1, const JPH::Body& body2, JPH::Mat44Arg transform1,
                                             JPH::Mat44Arg transform2, JPH::CollideShapeSettings& collide,
                                             JPH::CollideShapeCollector& collector,
                                             const JPH::ShapeFilter& shapeFilter) {
        collide.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
        m_inPlace = true;
        JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(body1, body2, transform1, transform2, collide, collector,
                                                         shapeFilter);
        m_inPlace = false;
    });

    toiResourceMgr = new DefaultToiResourceMgr;
    toiResourceMgr->memSizeAndFlags = sizeof(DefaultToiResourceMgr);
    toiResourceMgr->referenceCount = 1;

    HavokRigidBodyCinfo fixed;
    hkpRigidBodyCinfo_ctor(&fixed);
    fixed.motionType = kMotionFixed;
    fixedBody = new RigidBody(fixed);
    fixedBody->memSizeAndFlags = sizeof(RigidBody);
    AddEntity(fixedBody, false);
}

// The game may be gone from what listens by now, so nothing is told of anything.
World::~World()
{
    m_listeners.clear();
    m_contacts.clear();
    m_queue.clear();
    for (BreakOffUtil* const util : std::vector(breakOffUtils))
        util->WorldGone();
    breakOffUtils.clear();
    while (!constraints.empty())
        RemoveConstraint(constraints.back());
    while (!actions.empty())
        RemoveActionNow(actions.back());
    for (Phantom* const phantom : phantoms)
        phantom->touching.clear();
    while (!phantoms.empty())
        RemovePhantom(phantoms.back());
    while (!bodies.empty())
        RemoveEntity(bodies.back());
    HavokReferencedObject_RemoveReference(fixedBody);
    if (border)
        HavokReferencedObject_RemoveReference(border);
    if (filter)
        HavokReferencedObject_RemoveReference(filter);
    if (toiResourceMgr)
        HavokReferencedObject_RemoveReference(toiResourceMgr);
}

void World::Queue(HavokReferencedObject* object, std::function<void()> operation)
{
    hkReferencedObject_addReference(object);
    m_queue.push_back([object, operation = std::move(operation)] {
        operation();
        hkReferencedObject_removeReference(object);
    });
}

// What waited goes in the order it came, along with what that brings on.
void World::Unlock()
{
    if (--m_locked > 0 || m_running)
        return;
    m_running = true;
    while (!m_queue.empty())
    {
        const std::function<void()> operation = std::move(m_queue.front());
        m_queue.pop_front();
        operation();
    }
    m_running = false;
}

// 0x8295F708
void World::AddEntity(RigidBody* body, bool activate)
{
    if (IsLocked())
    {
        Queue(body, [this, body, activate] { AddEntity(body, activate); });
        return;
    }
    if (body->world)
        return;
    hkReferencedObject_addReference(body);
    body->world = this;
    body->outsideWorld = false;
    bodies.push_back(body);
    body->CreateJoltBody(this, activate);
    ++m_added;
    BodyMoved(body);
}

// 0x8295F8A8
bool World::RemoveEntity(RigidBody* body)
{
    if (IsLocked())
    {
        Queue(body, [this, body] { RemoveEntity(body); });
        return false;
    }
    if (body->world != this)
        return true;
    for (HavokAction* const action : std::vector(body->actions))
    {
        if (Contains(actions, action))
            action->EntityGone(body);
    }
    body->actions.clear();
    while (!body->constraints.empty())
        RemoveConstraint(body->constraints.back());

    Lock();
    RemoveContactsOf(body);
    for (std::size_t i = 0; i < phantoms.size(); ++i)
        SetOverlap(phantoms[i], body, false);
    if (body->breakOffListener)
        static_cast<BreakOffListener*>(body->breakOffListener)->util->EntityRemoved(body);

    JPH::AABox around;
    if (body->jolt && body->collidable.shape)
        around = body->jolt->GetWorldSpaceBounds();
    body->DestroyJoltBody();
    if (around.IsValid())
    {
        around.ExpandBy(JPH::Vec3::sReplicate(kWakeDistance));
        m_system->GetBodyInterface().ActivateBodiesInAABox(around, {}, {});
    }
    body->world = nullptr;
    Drop(bodies, body);
    hkReferencedObject_removeReference(body);
    Unlock();
    return true;
}

// 0x82965DD0. One without a second body is held to the world's own fixed one.
void World::AddConstraint(ConstraintInstance* constraint)
{
    if (IsLocked())
    {
        Queue(constraint->Handle(), [this, constraint] { AddConstraint(constraint); });
        return;
    }
    if (constraint->world)
        return;
    hkReferencedObject_addReference(constraint);
    for (int32_t i = 0; i < 2 && i < constraint->BodyCount(); ++i)
    {
        if (constraint->BodyAt(i))
            continue;
        constraint->bodies[i] = fixedBody;
        hkReferencedObject_addReference(fixedBody);
    }
    constraints.push_back(constraint);
    constraint->Attach(*this);
}

// 0x82965F90. What it held may fall now.
bool World::RemoveConstraint(ConstraintInstance* constraint)
{
    if (IsLocked())
    {
        Queue(constraint->Handle(), [this, constraint] { RemoveConstraint(constraint); });
        return false;
    }
    if (constraint->world != this)
        return true;
    constraint->Detach(*this);
    Drop(constraints, constraint);
    hkReferencedObject_removeReference(constraint);
    return true;
}

// 0x82964470
void World::AddAction(HavokAction* action)
{
    if (IsLocked())
    {
        Queue(action, [this, action] { AddAction(action); });
        return;
    }
    if (action->world)
        return;
    hkReferencedObject_addReference(action);
    action->world = this;
    actions.push_back(action);
    for (int32_t i = 0; i < action->EntityCount(); ++i)
        AsBody(action->EntityAt(i))->actions.push_back(action);
}

// 0x82966080
void World::RemoveAction(HavokAction* action)
{
    if (IsLocked())
        Queue(action, [this, action] { RemoveActionNow(action); });
    else
        RemoveActionNow(action);
}

// 0x82964660. The order of the rest stays, as they may be being applied.
void World::RemoveActionNow(HavokAction* action)
{
    if (action->world != this)
        return;
    for (int32_t i = 0; i < action->EntityCount(); ++i)
        std::erase(AsBody(action->EntityAt(i))->actions, action);
    action->world = nullptr;
    std::erase(actions, action);
    hkReferencedObject_removeReference(action);
}

// 0x82960EA8
void World::AddPhantom(Phantom* phantom)
{
    if (IsLocked())
    {
        Queue(phantom, [this, phantom] { AddPhantom(phantom); });
        return;
    }
    if (phantom->world)
        return;
    hkReferencedObject_addReference(phantom);
    phantom->world = this;
    phantoms.push_back(phantom);
    UpdateOverlaps(phantom);
}

// 0x8295F9D8
void World::RemovePhantom(Phantom* phantom)
{
    if (IsLocked())
    {
        Queue(phantom, [this, phantom] { RemovePhantom(phantom); });
        return;
    }
    if (phantom->world != this)
        return;
    Lock();
    while (!phantom->touching.empty())
    {
        const HavokCdBody* const other = phantom->touching.back();
        phantom->touching.pop_back();
        phantom->OverlapRemoved(other);
    }
    phantom->world = nullptr;
    Drop(phantoms, phantom);
    for (std::size_t i = 0; i < phantoms.size(); ++i)
        SetOverlap(phantoms[i], phantom, false);
    hkReferencedObject_removeReference(phantom);
    Unlock();
}

void World::SetGravity(const Vec4& value)
{
    gravity = value;
    m_system->SetGravity(ToJolt(value));
}

// 0x82966BD8
void World::SetFilter(GroupFilter* value)
{
    if (value)
        hkReferencedObject_addReference(value);
    if (filter)
        hkReferencedObject_removeReference(filter);
    filter = value;
    for (RigidBody* const body : bodies)
    {
        if (body->jolt)
            m_system->GetBodyInterface().InvalidateContactCache(body->jolt->GetID());
    }
    for (std::size_t i = 0; i < phantoms.size(); ++i)
        UpdateOverlaps(phantoms[i]);
}

// 0x8295F340
void World::SetBorder(HavokBroadPhaseBorder* value)
{
    if (value)
        hkReferencedObject_addReference(value);
    if (border)
    {
        border->OnBeforeRelease();
        hkReferencedObject_removeReference(border);
    }
    border = value;
}

void World::AddListener(HavokCollisionListener* listener)
{
    const auto free = std::find(m_listeners.begin(), m_listeners.end(), nullptr);
    if (free != m_listeners.end())
        *free = listener;
    else
        m_listeners.push_back(listener);
}

void World::RemoveListener(HavokCollisionListener* listener)
{
    std::replace(m_listeners.begin(), m_listeners.end(), listener, static_cast<HavokCollisionListener*>(nullptr));
}

void World::FilterChanged(RigidBody* body)
{
    if (m_updating)
    {
        Queue(body, [this, body] { FilterChanged(body); });
        return;
    }
    if (body->world != this)
        return;
    if (body->jolt)
        m_system->GetBodyInterface().InvalidateContactCache(body->jolt->GetID());
    BodyMoved(body);
}

// The frame's last step ends with it but for rounding, which mustn't add up over the frames.
void World::AdvanceTime()
{
    if (m_stepped + kTimeTolerance >= m_frameEnd)
        m_stepped = m_frameEnd;
    m_time = m_stepped;
}

// Only those with a body that's awake, as Havok goes by its active islands.
void World::ApplyActions(const HavokStepInfo& step)
{
    for (std::size_t i = 0; i < actions.size(); ++i)
    {
        HavokAction* const action = actions[i];
        bool active = false;
        for (int32_t j = 0; j < action->EntityCount() && !active; ++j)
            active = AsBody(action->EntityAt(j))->IsActive();
        if (active)
            action->ApplyAction(&step);
    }
}

// The Xbox's borders are thin phantoms on the box's sides, so a body is told of once as it gets there.
void World::CheckBorder()
{
    if (!border)
        return;
    const JPH::AABox inside(ToJolt(box[0]), ToJolt(box[1]));
    for (std::size_t i = 0; i < bodies.size(); ++i)
    {
        RigidBody* const body = bodies[i];
        if (!body->IsActive() || !body->collidable.shape)
            continue;
        const bool outside = !inside.Contains(body->jolt->GetWorldSpaceBounds());
        if (outside && !body->outsideWorld)
            border->MaxPositionExceeded(body);
        body->outsideWorld = outside;
    }
}

void World::Step(float length)
{
    Lock();
    if (m_added >= kRebuildAfter)
    {
        m_system->OptimizeBroadPhase();
        m_added = 0;
    }
    for (RigidBody* const body : bodies)
        body->FollowShape();

    const auto before = static_cast<float>(m_stepped);
    ApplyActions(HavokStepInfo{before, before + length, length, 1.0f / length});
    for (std::size_t i = 0; i < constraints.size(); ++i)
        constraints[i]->BeforeStep(length);

    m_updating = true;
    m_system->Update(length, 1, m_temporary.get(), m_jobs.get());
    m_updating = false;

    for (RigidBody* const body : bodies)
        body->ReadBack(before, length);
    m_stepped += length;
    for (std::size_t i = 0; i < constraints.size(); ++i)
        constraints[i]->AfterStep(length);
    DropWokenContacts();
    if (!m_breaches.empty())
    {
        const std::vector<Breach> breaches = std::move(m_breaches);
        m_breaches.clear();
        for (std::size_t i = 0; i < breakOffUtils.size(); ++i)
            breakOffUtils[i]->LimitsBreached(breaches);
    }
    CheckBorder();
    for (std::size_t i = 0; i < phantoms.size(); ++i)
        UpdateOverlaps(phantoms[i]);
    Unlock();
}
} // namespace physics

using physics::AsBody;
using physics::AsConstraint;
using physics::AsWorld;

// 0x829776F0
void hkpWorldCinfo_ctor(HavokWorldCinfo* info)
{
    constexpr float kHalfSize = 500.0f;
    *info = HavokWorldCinfo{};
    info->gravity = Vec4{0.0f, -9.8f, 0.0f, 0.0f};
    SetAt(info, 0x20, 1024);
    SetAt(info, 0x24, FLT_MAX);
    info->boxMin = Vec4{-kHalfSize, -kHalfSize, -kHalfSize, 0.0f};
    info->boxMax = Vec4{kHalfSize, kHalfSize, kHalfSize, 0.0f};
    info->collisionTolerance = 0.1f;
    info->maxLinearVelocity = 200.0f;
    SetAt(info, 0x60, 250);
    info->minStepTime = 1.0f / 30.0f;
    SetAt(info, 0x70, uint8_t{2});
    SetAt(info, 0x74, 0.6f);
    SetAt(info, 0x78, 1.0f);
    SetAt(info, 0x7C, 4);
    SetAt(info, 0x80, 1);
    SetAt(info, 0x88, 0.524f);
    SetAt(info, 0x8C, 0.698f);
    info->castTolerance = 0.01f;
    info->castMaxIterations = 20;
    info->activateOnTransformChange = 1;
    SetAt(info, 0xA8, 0.02f);
    info->toiResponseRotateNormal = 0.2f;
    SetAt(info, 0xB0, 4);
    SetAt(info, 0xB4, uint8_t{1});
    SetAt(info, 0xB8, 1);
    info->enableDeactivation = 1;
    info->simulationType = 2;
    info->enableSimulationIslands = 1;
    info->minDesiredIslandSize = 64;
    info->processActionsInSingleThread = 1;
    SetAt(info, 0xC8, 1e-4f);
}

// 0x82977598
void hkpWorldCinfo_SetupSolverType(HavokWorldCinfo* info, int32_t type)
{
    constexpr int32_t kIterations[] = {2, 4, 8};
    constexpr float kTau[] = {0.3f, 0.6f, 0.9f};
    constexpr float kDamping[] = {0.9f, 1.0f, 1.1f};
    if (type < 1 || type > 9)
        return;
    SetAt(info, 0x7C, kIterations[(type - 1) / 3]);
    SetAt(info, 0x74, kTau[(type - 1) % 3]);
    SetAt(info, 0x78, kDamping[(type - 1) % 3]);
}

void* hkpWorld_ctorWithCinfo(void* world, const HavokWorldCinfo* info, int32_t)
{
    return new (world) physics::World(*info);
}

// 0x829338E0. Jolt has its own.
void hkpAgentRegisterUtil_registerAllAgents(void*) {}

void* HavokWorld_CollisionDispatcher(void* world)
{
    return world;
}

HavokToiResourceMgr** HavokWorld_ToiResourceMgr(void* world)
{
    return &AsWorld(world)->toiResourceMgr;
}

void* HavokWorld_FixedBody(void* world)
{
    return AsWorld(world)->fixedBody;
}

Vec4 HavokWorld_Gravity(const void* world)
{
    return static_cast<const physics::World*>(world)->gravity;
}

const Vec4* HavokWorld_BroadPhaseBox(const void* world)
{
    return static_cast<const physics::World*>(world)->box;
}

// Nothing to set off: it's what Havok keeps its broadphase tidy with.
void HavokWorld_TidyBroadPhase(void*) {}

// 0x8297D8D0. Jolt makes its islands anew each step.
void hkpWorld_SplitAllMarkedIslands(void*) {}

// 0x8295F148
void hkpWorld_SetGravity(void* world, const Vec4* gravity)
{
    AsWorld(world)->SetGravity(*gravity);
}

// 0x8295F158
float hkpWorld_GetCurrentTime(void* world)
{
    return world ? static_cast<float>(AsWorld(world)->Time()) : 0.0f;
}

// 0x8295F1A8
void hkpWorld_SetFrameTimeMarker(void* world, float frameTime)
{
    AsWorld(world)->BeginFrame(frameTime);
}

// 0x8295FFA8
void hkpWorld_AdvanceTime(void* world)
{
    AsWorld(world)->AdvanceTime();
}

// 0x8295F1B0
bool hkpWorld_IsSimulationAtMarker(void* world)
{
    return AsWorld(world)->IsFrameDone();
}

// 0x8295F1C0
void hkpWorld_SetStepLength(void* world, float step)
{
    AsWorld(world)->stepLength = step;
}

// 0x8295F1C8. The main thread, which passes 0, does the step alone.
void hkpWorld_StepProcessMt(void* world, const int32_t* threadIndex)
{
    if (*threadIndex == 0)
        AsWorld(world)->Step(AsWorld(world)->stepLength);
}

// 0x829600A0
void hkpWorld_FinishMtStep(void* world)
{
    AsWorld(world)->AdvanceTime();
}

void hkpWorld_SetBroadPhaseBorder(void* world, HavokBroadPhaseBorder* border)
{
    AsWorld(world)->SetBorder(border);
}

// 0x82961430
void hkpWorld_AddCollisionListener(void* world, HavokCollisionListener* listener)
{
    AsWorld(world)->AddListener(listener);
}

// 0x8295FDD8
void hkpWorld_RemoveCollisionListener(void* world, HavokCollisionListener* listener)
{
    AsWorld(world)->RemoveListener(listener);
}

void hkpWorld_AddEntity(void* world, void* entity, int32_t activation)
{
    AsWorld(world)->AddEntity(AsBody(entity), activation == 1);
}

// 0x82965288
void hkpWorld_AddEntityBatch(void* world, void** entities, int32_t count, int32_t activation)
{
    for (int32_t i = 0; i < count; ++i)
        hkpWorld_AddEntity(world, entities[i], activation);
}

void hkpWorld_RemoveEntity(int32_t* result, void* world, void* entity)
{
    *result = AsWorld(world)->RemoveEntity(AsBody(entity)) ? 1 : 0;
}

// 0x829659A0
void hkpWorld_RemoveEntityBatch(void* world, void** entities, int32_t count)
{
    for (int32_t i = 0; i < count; ++i)
        AsWorld(world)->RemoveEntity(AsBody(entities[i]));
}

void hkpWorld_AddConstraint(void* world, void* constraint)
{
    AsWorld(world)->AddConstraint(AsConstraint(constraint));
}

void hkpWorld_RemoveConstraint(int32_t* result, void* world, void* constraint)
{
    *result = AsWorld(world)->RemoveConstraint(AsConstraint(constraint)) ? 1 : 0;
}

void hkpWorld_AddAction(void* world, void* action)
{
    AsWorld(world)->AddAction(static_cast<HavokAction*>(action));
}

void hkpWorld_RemoveAction(void* world, void* action)
{
    AsWorld(world)->RemoveAction(static_cast<HavokAction*>(action));
}

void hkpWorld_RemoveActionImmediately(void* world, void* action)
{
    AsWorld(world)->RemoveActionNow(static_cast<HavokAction*>(action));
}

void hkpWorld_AddPhantom(void* world, void* phantom)
{
    AsWorld(world)->AddPhantom(physics::AsPhantom(phantom));
}

// 0x829660D8
void hkpWorld_AddPhantomBatch(void* world, void** phantoms, int32_t count)
{
    for (int32_t i = 0; i < count; ++i)
        hkpWorld_AddPhantom(world, phantoms[i]);
}

void hkpWorld_RemovePhantom(void* world, void* phantom)
{
    AsWorld(world)->RemovePhantom(physics::AsPhantom(phantom));
}

// 0x82966488
void hkpWorld_RemovePhantomBatch(void* world, void** phantoms, int32_t count)
{
    for (int32_t i = 0; i < count; ++i)
        hkpWorld_RemovePhantom(world, phantoms[i]);
}

void* HavokGroupFilter_ctor(void* filter)
{
    return new (filter) physics::GroupFilter;
}

uint32_t* HavokGroupFilter_Masks(void* filter)
{
    return static_cast<physics::GroupFilter*>(filter)->masks;
}

int32_t HavokGroupFilter_NewSystemGroup(void* filter)
{
    return ++static_cast<physics::GroupFilter*>(filter)->nextSystemGroup;
}

void hkpWorld_SetCollisionFilter(void* world, void* filter, bool, int32_t, int32_t)
{
    AsWorld(world)->SetFilter(static_cast<physics::GroupFilter*>(filter));
}

// 0x82963F80
void hkpWorld_UpdateCollisionFilterOnEntity(void* world, void* entity, int32_t, int32_t)
{
    physics::World* const own = AsWorld(world);
    physics::RigidBody* const body = AsBody(entity);
    if (own->IsLocked())
        own->Queue(body, [own, body] { own->FilterChanged(body); });
    else
        own->FilterChanged(body);
}

// 0x82979898
HavokBroadPhaseBorder::HavokBroadPhaseBorder(void* world, int32_t) : watchedWorld(AsWorld(world))
{
    referenceCount = 1;
}

// 0x82979690
HavokBroadPhaseBorder::~HavokBroadPhaseBorder() = default;
