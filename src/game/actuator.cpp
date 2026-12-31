#include "game/actuator.h"

#include <cmath>
#include <new>

#include "core/frame_timer.h"
#include "core/thread_context.h"
#include "core/vector_constants.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/water_query.h"
#include "game/worlds.h"

float g_maxActuatorTorque = 6.0e8f;   // 0x82D9A16C
float g_maxTurnRate = 26.179939f;     // 0x82D9A170
Vec4 g_axisX{1.0f, 0.0f, 0.0f, 0.0f}; // 0x82E1B960, from unk_821689B0
Vec4 g_axisY{0.0f, 1.0f, 0.0f, 0.0f}; // 0x82E1B970, from unk_82168880
Vec4 g_axisZ{0.0f, 0.0f, 1.0f, 0.0f}; // 0x82E1B980, from unk_821688A0

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kPhantomMemoryClass = 49;
constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox
constexpr uint32_t kHeldFilterInfo = 17;
constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kIdentityRotation{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Mul(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

Vec4 Neg(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

Vec4 Abs(const Vec4& v)
{
    return Vec4{std::fabs(v.x), std::fabs(v.y), std::fabs(v.z), std::fabs(v.w)};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float Dot4(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

// A zero vector stays zero.
Vec4 Normalize4(const Vec4& v)
{
    const float squared = Dot4(v, v);
    return squared == 0.0f ? kZero : Scale(v, 1.0f / std::sqrt(squared));
}

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}

bool Within(const Vec4& v, float bound)
{
    return std::fabs(v.x) <= bound && std::fabs(v.y) <= bound && std::fabs(v.z) <= bound && std::fabs(v.w) <= bound;
}

// The transform's rows 0 to 2 weighted by v's x, y and z.
Vec4 RotateBy(const Matrix44& transform, const Vec4& v)
{
    return Add(Add(Scale(transform.r[1], v.y), Scale(transform.r[0], v.x)), Scale(transform.r[2], v.z));
}

// Inlined: an action still queued for removal just leaves the queue; otherwise it goes into the hkpWorld.
void AddAction(WorldPhysics* block, void* action)
{
    for (void** queued = InlineArray_Begin<void*>(block->actionsToRemove); queued < InlineArray_End<void*>(block->actionsToRemove);
         ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToRemove, queued);
            return;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, action);
}

// The period is at least two steps; inverse and inverseSquared follow it.
void SetPeriod(float& period, float& inverseSquared, float& inverse, float deltaTime)
{
    const float least = deltaTime * 2.0f;
    if (period < least)
        period = least;
    inverse = 1.0f / period;
    inverseSquared = 1.0f / (period * period);
}
} // namespace

// 0x82256130
void HavokRigidBody_ApplyForce(void* body, float deltaTime, const Vec4* force)
{
    hkpEntity_Activate(body);
    HavokMotion_ApplyForce(HavokEntity_Motion(body), deltaTime, force);
}

// 0x82257300
void HavokRigidBody_ApplyTorque(void* body, float deltaTime, const Vec4* torque)
{
    hkpEntity_Activate(body);
    HavokMotion_ApplyTorque(HavokEntity_Motion(body), deltaTime, torque);
}

// 0x82335580
void HavokRigidBody_ApplyAngularImpulse(void* body, const Vec4* impulse)
{
    hkpEntity_Activate(body);
    HavokMotion_ApplyAngularImpulse(HavokEntity_Motion(body), impulse);
}

// 0x823343C8
void Matrix44_GetBoxAabb(const Matrix44* transform, const Vec4* halfExtents, float tolerance, Vec4* out)
{
    const Vec4 a = Abs(Scale(transform->r[0], halfExtents->x));
    const Vec4 b = Abs(Scale(transform->r[1], halfExtents->y));
    const Vec4 c = Abs(Scale(transform->r[2], halfExtents->z));
    const Vec4 extent = Add(Add(a, b), Add(c, Vec4{tolerance, tolerance, tolerance, tolerance}));
    out[1] = Add(extent, transform->r[3]);
    out[0] = Add(Neg(extent), transform->r[3]);
}

// 0x82335100. The turn is target times current's conjugate, current first flipped to target's side.
Vec4 Actuator_GetLimitedTurn(const Vec4& current, const Vec4& target, const HavokStepInfo* step)
{
    constexpr float kSame = 1.0e-5f; // 0x82109B08
    const Vec4 q = Dot4(target, current) >= 0.0f ? current : Neg(current);
    Vec4 turn = kIdentityRotation;
    if (!Within(Sub(target, q), kSame) && !Within(Add(target, q), kSame))
    {
        const Vec4 product{q.w * target.x - q.x * target.w + q.y * target.z - q.z * target.y,
                           q.w * target.y + q.z * target.x - q.x * target.z - q.y * target.w,
                           q.w * target.z + q.x * target.y - q.y * target.x - q.z * target.w,
                           q.x * target.x + q.y * target.y + q.z * target.z + q.w * target.w};
        turn = Normalize4(product);
        if (turn.w < 0.0f)
            turn = Neg(turn);
    }
    turn = Normalize4(turn);

    Vec4 axis = kZero; // v77
    float angle = 0.0f;
    const float length = Length3(turn);
    if (length > 1.0e-5f)
    {
        axis = Scale(turn, 1.0f / length);
        if (turn.w < 0.0f)
            axis = Neg(axis);
        angle = Math_Acos(turn.w) * 2.0f;
    }
    if (angle > 3.1415927f)
        angle = 6.2831855f - angle;
    const float most = step->deltaTime * g_maxTurnRate;
    if (angle >= most)
        angle = most;
    return Scale(axis, angle);
}

// 0x82334458
Actuator::Actuator(void* body) : HavokUnaryAction(body, 0)
{
    linearDamping = 1.0f;
    linearSmoothing = 1.0f;
    linearPeriod = 0.0f;
    inverseLinearPeriod = 0.0f;
    inverseLinearPeriodSquared = 0.0f;
    angularDamping = linearDamping;
    torqueSmoothing = linearSmoothing;
    angularPeriod = linearPeriod;
    inverseAngularPeriodSquared = inverseLinearPeriodSquared;
    inverseAngularPeriod = inverseLinearPeriod;
    isActive = 0;
    matchesTargetVelocity = 0;
    name = "Actuator (disabled)";
    isHeld = 0;
    neverHolds = 0;
    cancelsGravityWhenOff = 0;
    movesAngular = 1;
    movesLinear = 1;
    targetRotation = kIdentityRotation;
    targetPosition = kZero;
    targetVelocity = kZero;
    lastForce = kZero;
    weight = kZero;
    velocity = kZero;
    forceScale = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w}; // v75
    targetAngularVelocity = kZero;
    lastTorque = kZero;
    smoothedTorque = kZero;
    angularVelocity = kZero;

    // unk_82DA49C0, Havok's identity transform.
    const Matrix44 identity{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
    Vec4 aabb[2];
    HavokShape_GetAabb(HavokEntity_Shape(body), &identity, 0.1f, aabb); // flt_820FF3BC
    halfExtents = Vec4{std::fmax(aabb[1].x, -aabb[0].x), std::fmax(aabb[1].y, -aabb[0].y),
                  std::fmax(aabb[1].z, -aabb[0].z), std::fmax(aabb[1].w, -aabb[0].w)};
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    auto* const phantom = new (memory) HavokAabbPhantom(aabb, HavokEntity_FilterInfo(body));
    phantom->memSizeAndFlags = kPhantomSize;
    this->phantom = phantom;
}

// 0x82334610
Actuator::~Actuator()
{
    if (phantom)
    {
        if (void* const world = HavokPhantom_World(phantom))
            hkpWorld_RemovePhantom(world, phantom);
        hkReferencedObject_removeReference(phantom);
    }
    phantom = nullptr;
}

// The deleting form of 0x82334610 frees the chunk by its memSizeAndFlags.
void Actuator::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

void Actuator::Hold()
{
    if (!HavokPhantom_World(phantom))
        hkpWorld_AddPhantom(HavokAction_World(this), phantom);
    isHeld = 1;
    wasPlaced = false;
    savedFilterInfo = HavokEntity_FilterInfo(entity);
    HavokEntity_SetFilterInfo(entity, kHeldFilterInfo);
    hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, entity, 0, 1);
}

void Actuator::Release()
{
    if (void* const world = HavokPhantom_World(phantom))
        hkpWorld_RemovePhantom(world, phantom);
    isHeld = 0;
    HavokEntity_SetFilterInfo(entity, savedFilterInfo);
    hkpWorld_UpdateCollisionFilterOnEntity(t_threadContext.world, entity, 0, 1);
    hkpEntity_Activate(entity);
}

// 0x823346B0
void Actuator::Activate()
{
    cancelsGravityWhenOff = 0;
    isActive = 1;
    // The Xbox's two steps a frame always placed the body before it got here.
    // With one step it would be let go where it is each time, and fall.
    if (isHeld && !wasPlaced)
        UpdatePhantom();
    if (isHeld)
        Release();
    name = "Actuator (active)";
}

// 0x82334750. Wakes the body and springs it from its own velocities to the new targets.
void Actuator_SetTargets(Actuator* actuator, const Vec4& position, const Vec4& rotation)
{
    void* const body = actuator->entity;
    hkpEntity_Activate(body);
    actuator->velocity = HavokRigidBody_LinearVelocity(body);
    actuator->angularVelocity = HavokRigidBody_AngularVelocity(body);
    actuator->matchesTargetVelocity = 0;
    actuator->movesAngular = 1;
    actuator->targetPosition = position;
    actuator->movesLinear = 1;
    actuator->targetRotation = rotation;
    actuator->Activate();
}

// 0x82335348. Moves the phantom's box and the body onto the targets; once nothing overlaps the phantom, the body
// is let go.
bool Actuator::UpdatePhantom()
{
    wasPlaced = true;
    Matrix44 transform{};
    hkRotation_setFromQuaternion(&transform, &targetRotation);
    transform.r[3] = targetPosition;
    Vec4 aabb[2];
    Matrix44_GetBoxAabb(&transform, &halfExtents, 0.001f, aabb); // flt_820FEFEC
    hkpAabbPhantom_SetAabb(phantom, aabb);
    const int32_t overlaps = HavokPhantom_OverlapCount(phantom);
    if (movesLinear && !movesAngular)
    {
        const Vec4 position = targetPosition;
        hkpRigidBody_setPosition(entity, &position);
    }
    else if (!movesLinear && movesAngular)
    {
        hkpRigidBody_setRotation(entity, &targetRotation);
    }
    else
    {
        hkpRigidBody_setTransform(entity, &transform);
    }
    if (g_isOnline && matchesTargetVelocity)
    {
        const Vec4 angular = targetAngularVelocity;
        hkpRigidBody_setAngularVelocity(entity, &angular);
        const Vec4 linear = targetVelocity;
        hkpRigidBody_setLinearVelocity(entity, &linear);
    }
    if (!overlaps)
        Release();
    return overlaps != 0;
}

// 0x82334B40
void Actuator::ApplyLinear(const HavokStepInfo* step)
{
    void* const body = entity;
    const Vec4 position = HavokEntity_Position(body);
    const Vec4 velocity = HavokRigidBody_LinearVelocity(body);
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
    const float damping = inverseLinearPeriod * linearDamping * mass * -1.4142135f; // flt_82109F30
    const Vec4 pull = Scale(Sub(targetPosition, position), inverseLinearPeriodSquared * mass * 2.0f);
    const Vec4 force =
        matchesTargetVelocity ? Add(Scale(Sub(targetVelocity, velocity), -damping), pull) : Add(Scale(velocity, damping), pull);

    const float limit = g_isOnline ? 2000.0f : 5000.0f; // flt_82102C58, flt_82000AE0
    if (!neverHolds && Length3(force) / mass > limit)
    {
        Hold();
        return;
    }
    const Vec4 gravity = Scale(HavokWorld_Gravity(HavokEntity_World(body)), mass);
    const Vec4 applied = Mul(Sub(force, gravity), forceScale);
    HavokRigidBody_ApplyForce(body, step->deltaTime, &applied);
    this->velocity = HavokRigidBody_LinearVelocity(body);
    weight = gravity;
    lastForce = applied;
}

// 0x82334D78. The torque turns the body towards targetRotation through its world inertia, less what it already has.
void Actuator::ApplyAngular(const HavokStepInfo* step)
{
    void* const body = entity;
    const Vec4 rotation = HavokRigidBody_Rotation(body);
    const Vec4 angular = HavokRigidBody_AngularVelocity(body);
    Matrix44 inertia{};
    HavokMotion_GetInertiaWorld(HavokEntity_Motion(body), &inertia);
    const float rate = inverseAngularPeriod * 2.0f;
    const Vec4 turn = Actuator_GetLimitedTurn(Normalize4(rotation), Normalize4(targetRotation), step);
    Vec4 acceleration = Scale(turn, inverseAngularPeriod * rate);
    if (matchesTargetVelocity)
        acceleration = Add(Scale(Sub(targetAngularVelocity, angular), angularDamping * rate), acceleration);
    else
        acceleration = Add(Scale(angular, -(angularDamping * rate * 0.70710677f)), acceleration);

    Vec4 torque;
    hkVector4_setMulMatrix3(&torque, &inertia, &acceleration);
    Vec4 momentum;
    hkVector4_setMulMatrix3(&momentum, &inertia, &angular);
    const Vec4 gyroscopic = Cross(angular, momentum);
    torque = Sub(torque, gyroscopic);
    if (!neverHolds && Length3(torque) > g_maxActuatorTorque)
    {
        Hold();
        return;
    }

    const Vec4 change = Scale(Sub(angular, angularVelocity), step->inverseDeltaTime);
    Vec4 had;
    hkVector4_setMulMatrix3(&had, &inertia, &change);
    const float share = Frame_ShareOver(torqueSmoothing, step->deltaTime, kXboxStepRate);
    Vec4 smoothed = Add(Scale(smoothedTorque, 1.0f - share), Scale(Add(had, gyroscopic), share));
    const float length = Length3(smoothed);
    if (length > g_maxActuatorTorque)
        smoothed = Scale(Scale(smoothed, 1.0f / length), g_maxActuatorTorque);
    const Vec4 applied = Sub(torque, smoothed);
    HavokRigidBody_ApplyTorque(body, step->deltaTime, &applied);
    angularVelocity = HavokRigidBody_AngularVelocity(body);
    smoothedTorque = smoothed;
    lastTorque = applied;
}

// 0x82334888. The Xbox wraps this in the Havok monitor's "TtActuator" timer.
void Actuator::ApplyAction(const HavokStepInfo* step)
{
    void* const body = entity;
    if (!isActive)
    {
        velocity = HavokRigidBody_LinearVelocity(body);
        angularVelocity = HavokRigidBody_AngularVelocity(body);
        weight = kZero;
        smoothedTorque = kZero;
        lastForce = kZero;
        lastTorque = kZero;
        if (cancelsGravityWhenOff)
        {
            const float mass = hkpRigidBody_getMass(HavokEntity_Motion(body));
            const Vec4 force = Scale(HavokWorld_Gravity(HavokEntity_World(body)), -mass);
            HavokRigidBody_ApplyForce(body, step->deltaTime, &force);
        }
        return;
    }

    if (isHeld)
        UpdatePhantom();
    if (movesLinear)
    {
        SetPeriod(linearPeriod, inverseLinearPeriodSquared, inverseLinearPeriod, step->deltaTime);
        ApplyLinear(step);
    }
    else
    {
        velocity = HavokRigidBody_LinearVelocity(body);
        weight = kZero;
        lastForce = kZero;
    }
    if (movesAngular)
    {
        SetPeriod(angularPeriod, inverseAngularPeriodSquared, inverseAngularPeriod, step->deltaTime);
        ApplyAngular(step);
    }
    else
    {
        angularVelocity = HavokRigidBody_AngularVelocity(body);
        smoothedTorque = kZero;
        lastTorque = kZero;
    }
}

HavokActionRigidBodyPhysics::HavokActionRigidBodyPhysics(RigidBodyProbe* probe, void* body) : HavokUnaryAction(nullptr, 0)
{
    this->probe = probe;
    unk20 = 1;
    name = "RigidBodyPhysics (ACTIVE)";
    probeFlags = -1;
    isRunning = 1;
    hkpUnaryAction_SetEntity(this, body);
}

// 0x823390B8
HavokActionRigidBodyPhysics::~HavokActionRigidBodyPhysics()
{
}

// The deleting form of 0x823390B8 frees the chunk by its memSizeAndFlags.
void HavokActionRigidBodyPhysics::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82339128. The Xbox wraps this in the Havok monitor's "TtRigidBodyPhysics" timer. With the lists' dampsSpin set, the
// angular velocity along each body axis is scaled by spinScale's matching component.
void HavokActionRigidBodyPhysics::ApplyAction(const HavokStepInfo* step)
{
    if (!isRunning || !probe->isEnabled)
        return;
    void* const body = entity;
    const float deltaTime = step->deltaTime;
    Matrix44 transform{};
    hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
    const Vec4 gravity = HavokWorld_Gravity(HavokEntity_World(body));
    ProbeForceLists lists{};
    probe->GatherForces(body, &transform, &gravity, deltaTime, static_cast<uint8_t>(probeFlags), &lists);

    for (int32_t i = 1; i < 5; ++i)
    {
        const auto* impulse = static_cast<const ProbeImpulse*>(lists.lists[i].data);
        for (int32_t left = static_cast<int32_t>(lists.lists[i].count); left > 0; --left, ++impulse)
        {
            if (impulse->flags & 2)
            {
                HavokRigidBody_ApplyAngularImpulse(body, &impulse->impulse);
                continue;
            }
            const Vec4 scaled = Scale(impulse->impulse, deltaTime);
            if (impulse->flags & 1)
            {
                hkpRigidBody_applyLinearImpulse(body, &scaled);
            }
            else
            {
                hkpEntity_Activate(body);
                HavokMotion_ApplyPointImpulse(HavokEntity_Motion(body), &scaled, &impulse->point);
            }
        }
    }

    if (lists.dampsSpin)
    {
        const Vec4 angular = HavokRigidBody_AngularVelocity(body);
        const Vec4 x = RotateBy(transform, g_axisX);
        const Vec4 y = RotateBy(transform, g_axisY);
        const Vec4 z = RotateBy(transform, g_axisZ);
        const Vec4 alongY = Scale(Scale(y, Dot3(y, angular)), lists.spinScale.y);
        const Vec4 alongX = Add(Scale(Scale(x, Dot3(x, angular)), lists.spinScale.x), alongY);
        const Vec4 velocity = Add(Scale(Scale(z, Dot3(z, angular)), lists.spinScale.z), alongX);
        hkpRigidBody_setAngularVelocity(body, &velocity);
    }
    probe->OnForcesApplied(body, deltaTime);
}

// 0x822AD790. The Xbox takes the block an entity and an MovingPart both have.
static void StartProbe(RigidBodyProbe* probe, HavokReferencedObject** out, float* size, void* body,
                       GameWorld* world)
{
    constexpr uint8_t kMotionFixed = 7;
    if (!probe || !body || !HavokEntity_World(body) || HavokEntity_MotionType(body) == kMotionFixed)
        return;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokActionRigidBodyPhysics), kActionMemoryClass);
    auto* const action = new (memory) HavokActionRigidBodyPhysics(probe, body);
    action->memSizeAndFlags = sizeof(HavokActionRigidBodyPhysics);
    *out = action;
    if (RigidBodyProbe* const used = action->probe)
        used->ownerWorld = world;
    *size = action->probe ? action->probe->totalVolume : 0.0f;
    AddAction(&world->physics, action);
}

void Entity_StartProbe(Entity* entity, void* body)
{
    StartProbe(entity->probe, &entity->probeAction, &entity->totalVolume, body,
               reinterpret_cast<GameWorld*>(entity->world));
}

void Entity_StartProbe(MovingPart* entry, void* body)
{
    StartProbe(entry->probe.probe, &entry->probe.probeAction, &entry->totalVolume, body, entry->entity->world);
}

// 0x821C1CC8
void HavokRigidBody_GetShapeBox(void* body, Vec4* min, Vec4* max)
{
    // unk_82DA49C0, Havok's identity transform.
    const Matrix44 identity{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
    Vec4 aabb[2];
    HavokShape_GetAabb(HavokEntity_Shape(body), &identity, 0.0f, aabb);
    *min = Vec4{aabb[0].x, aabb[0].y, aabb[0].z, 0.0f};
    *max = Vec4{aabb[1].x, aabb[1].y, aabb[1].z, 0.0f};
}

// 0x822AD410. A SphereBodyProbe sphere when the box's x is within 1 of its y and z, else a BoxBodyProbe box, each
// sized from the body's inertia and given its density; dragLevel picks the faces' drag.
static void MakeProbe(RigidBodyProbe** probe, void* body, bool unk, uint32_t dragLevel)
{
    static const float kDrag[7] = {0.0f, 0.16f, 0.33f, 0.5f, 0.66f, 0.83f, 1.0f}; // flt_82D9CF70
    void* const motion = HavokEntity_Motion(body);
    if (hkpRigidBody_getMass(motion) == 0.0f)
        return;
    Matrix44 inertia{};
    HavokMotion_GetInertiaLocal(motion, &inertia);
    Vec4 min;
    Vec4 max;
    HavokRigidBody_GetShapeBox(body, &min, &max);
    const Vec4 size = Sub(max, min);
    const Vec4 centre = Scale(Add(max, min), 0.5f);
    int32_t level = static_cast<int32_t>(dragLevel) < 0 ? 0 : static_cast<int32_t>(dragLevel);
    if (level >= 6)
        level = 6;

    ProbeFaceParams faces[6];
    for (ProbeFaceParams& face : faces)
    {
        face.flags = 0;
        face.unk04 = 0.0f;
        face.areaScale = 1.0f;
        face.dragCoefficient = kDrag[level];
        face.airLift = kZero; // v77
        face.waterLift = kZero;
    }

    const float x = size.x;
    const float y = size.y;
    const float z = size.z;
    Vec4 extents;
    float volume;
    if (x < y - 1.0f || x > y + 1.0f || x < z - 1.0f || x > z + 1.0f)
    {
        *probe = new BoxBodyProbe();
        const float twelfth = hkpRigidBody_getMass(motion) * 0.083333336f;
        extents = Vec4{inertia.r[0].x / ((z * z + y * y) * twelfth) * x,
                       inertia.r[1].y / ((z * z + x * x) * twelfth) * y,
                       inertia.r[2].z / ((y * y + x * x) * twelfth) * z, 0.0f};
        volume = extents.z * extents.y * extents.x;
    }
    else
    {
        *probe = new SphereBodyProbe();
        const float radius = (z + x + y) * 0.5f * 0.33333334f;
        const float mass = hkpRigidBody_getMass(motion);
        const float inverse = 1.0f / (mass * radius * radius * 0.4f);
        const float scale =
            (inverse * inertia.r[2].z + (inverse * inertia.r[0].x + inverse * inertia.r[1].y)) * 0.33333334f * radius;
        extents = Vec4{scale, scale, scale, scale};
        volume = scale * scale * scale * 12.566371f * 0.33333334f;
    }

    const float density = hkpRigidBody_getMass(motion) / volume;
    Matrix44 rotation{};
    hkRotation_setFromQuaternion(&rotation, &kIdentityRotation);
    (*probe)->AddSizedShape(0, 0, &rotation, density, 0.0f, 1.0f, unk ? 1u : 0u, faces, extents, centre);
    (*probe)->LinkFaces(); // The Xbox passes 1; both classes just return 1.
}

void Entity_MakeProbe(Entity* entity, void* body, bool unk, uint32_t dragLevel)
{
    MakeProbe(&entity->probe, body, unk, dragLevel);
}

void Entity_MakeProbe(MovingPart* entry, void* body, bool unk, uint32_t dragLevel)
{
    MakeProbe(&entry->probe.probe, body, unk, dragLevel);
}

// 0x822ACEB0
void Entity_SetProbeVolumeShare(Entity* entity, float scale)
{
    auto* const action = static_cast<HavokActionRigidBodyPhysics*>(entity->probeAction);
    if (!action)
    {
        entity->probeVolumeShare = scale;
        entity->probeShareVolume = 0.0f;
        return;
    }
    if (RigidBodyProbe* const probe = action->probe)
    {
        const float positive = scale >= 0.0f ? scale : 0.0f;
        const float clamped = positive - 0.9f >= 0.0f ? 0.9f : positive; // flt_820FF150
        probe->unk104 = clamped * probe->totalVolume;
    }
    float value = 0.0f;
    if (RigidBodyProbe* const probe = action->probe)
    {
        entity->probeVolumeShare = probe->totalVolume <= 0.0f ? 0.0f : probe->unk104 / probe->totalVolume;
        value = probe->unk104;
    }
    entity->probeShareVolume = value;
}
