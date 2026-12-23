#include "game/rope_physics.h"

#include <algorithm>
#include <cmath>
#include <new>

#include "core/memory.h"
#include "game/actuator.h"
#include "game/havok_constraints.h"
#include "game/rope.h"

namespace
{
constexpr int32_t kChainMemoryClass = 67;
constexpr int32_t kConstraintMemoryClass = 44;
constexpr float kSpringTolerance = 1.1920929e-7f; // flt_82109800
constexpr uint32_t kSegmentLayer = 13;
constexpr uint32_t kEndSegmentLayer = 14;

// The rope's tunables, 0x82D9E718 to 0x82D9E770.
constexpr float kSegmentRestitution = 0.1f;        // flt_82D9E718
constexpr float kSegmentMaxLinearVelocity = 200.0f; // flt_82D9E71C
constexpr float kSegmentMaxAngularVelocity = 1.0f; // flt_82D9E720
constexpr float kSegmentFriction = 0.5f;           // flt_82D9E724
constexpr float kSpringToleranceScale = 0.5f;      // flt_82D9E72C
constexpr float kLimitsUnk7 = 0.9f;                // flt_82D9E738
constexpr int8_t kSegmentQuality = 5;              // 4 when dword_82D9E770, 1 here, is 0

void* AllocHavok(int32_t size, int32_t memoryClass)
{
    return hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass);
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object = static_cast<HavokReferencedObject*>(AllocHavok(size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

HavokReferencedObject* NewPositionMotor()
{
    constexpr int32_t kMotorSize = 0x24;
    return hkpPositionConstraintMotor_ctor(AllocHavokObject(kMotorSize, kConstraintMemoryClass), 0.0f);
}

// Grows the array by one, moving every element back one; the first is left as it was.
template <typename T>
T* InsertFront(HavokArray* array)
{
    const int32_t capacity = array->capacityAndFlags & kHavokArrayCapacityMask;
    const int32_t count = array->size;
    if (capacity < count + 1)
        hkArrayUtil__reserve(array, std::max(2 * capacity, count + 1), static_cast<int32_t>(sizeof(T)));
    T* const data = static_cast<T*>(array->data);
    for (int32_t i = count - 1; i >= 0; --i)
        data[i + 1] = data[i];
    array->size = count + 1;
    return data;
}

template <typename T>
void RemoveFront(HavokArray* array)
{
    T* const data = static_cast<T*>(array->data);
    --array->size;
    for (int32_t i = 0; i < array->size; ++i)
        data[i] = data[i + 1];
}

// A segment's filter info: its own and the next one's subsystem in the rope's group.
uint32_t SegmentFilter(int32_t index, int32_t group, uint32_t layer)
{
    const uint32_t next = static_cast<uint32_t>((index + 1) % 32) | static_cast<uint32_t>(group) << 6;
    return (next << 6 | static_cast<uint32_t>(index % 32)) << 6 | layer;
}

void SetSegmentMass(HavokRigidBodyCinfo* info, const HavokMassProperties& mass)
{
    info->centerOfMass = mass.centerOfMass;
    info->mass = mass.mass;
    for (int i = 0; i < 3; ++i)
        info->inertiaTensor[i] = mass.inertiaTensor[i];
}

Vec4 AlongX(float x)
{
    return Vec4{x, 0.0f, 0.0f, 0.0f};
}
}

// ---- The chain ----

RopeChainInstance::RopeChainInstance(HavokReferencedObject* data) : HavokConstraintChainInstance(data)
{
}

// 0x823417B8 frees the chunk by its memSizeAndFlags.
void RopeChainInstance::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kConstraintMemoryClass);
}

// 0x823420C0
void ConstraintChainInstance_InsertEntityAtFront(RopeChainInstance* chain, void* entity)
{
    *InsertFront<void*>(&chain->entities) = entity;
    hkReferencedObject_addReference(entity);
    if (chain->entities.size > 2)
        hkReferencedObject_removeReference(chain->secondEntity);
    if (chain->entities.size > 1)
        chain->secondEntity = chain->firstEntity;
    chain->firstEntity = entity;
    hkReferencedObject_addReference(entity);
}

// 0x823421A0
void ConstraintChainInstance_RemoveFrontEntity(RopeChainInstance* chain)
{
    void* const* const entities = static_cast<void**>(chain->entities.data);
    hkReferencedObject_removeReference(entities[0]);
    hkReferencedObject_removeReference(entities[0]);
    RemoveFront<void*>(&chain->entities);
    chain->firstEntity = nullptr;
    if (chain->entities.size <= 0)
        return;
    chain->firstEntity = chain->secondEntity;
    if (chain->entities.size <= 1)
    {
        chain->secondEntity = nullptr;
        return;
    }
    chain->secondEntity = entities[1];
    hkReferencedObject_addReference(chain->secondEntity);
}

// 0x82341828
RopeChain::RopeChain(RopeChainType type, float tau, float damping, float maxError) : type(type), bodyCount(0)
{
    referenceCount = 1;
    RopeChain_CreateChainData(this);
    void* const memory = AllocHavok(static_cast<int32_t>(sizeof(RopeChainInstance)), kConstraintMemoryClass);
    instance = new (memory) RopeChainInstance(chainData);
    instance->memSizeAndFlags = static_cast<uint16_t>(sizeof(RopeChainInstance));
    switch (this->type)
    {
    case RopeChainType::BallSocket:
        HavokChainData_SetTauAndDamping(chainData, tau, damping);
        HavokBallSocketChain_SetMaxErrorDistance(chainData, maxError);
        break;
    case RopeChainType::StiffSpring:
        HavokChainData_SetTauAndDamping(chainData, tau, damping);
        HavokStiffSpringChain_SetCfm(chainData, kSpringTolerance);
        break;
    case RopeChainType::Powered:
        HavokChainData_SetTauAndDamping(chainData, tau, damping);
        HavokPoweredChain_SetCfmScales(chainData, 1.5f, 1.0f);
        break;
    }
}

// 0x82341958
RopeChain::~RopeChain()
{
    HavokReferencedObject_RemoveReference(instance);
    HavokReferencedObject_RemoveReference(chainData);
    instance = nullptr;
    chainData = nullptr;
}

void RopeChain::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kChainMemoryClass);
}

// 0x82342008
void RopeChain_CreateChainData(RopeChain* chain)
{
    constexpr int32_t kBallSocketSize = 0x34;
    constexpr int32_t kStiffSpringSize = 0x30;
    constexpr int32_t kPoweredSize = 0x40;
    switch (chain->type)
    {
    case RopeChainType::BallSocket:
        chain->chainData = hkpBallSocketChainData_ctor(AllocHavokObject(kBallSocketSize, kConstraintMemoryClass));
        break;
    case RopeChainType::StiffSpring:
        chain->chainData = hkpStiffSpringChainData_ctor(AllocHavokObject(kStiffSpringSize, kConstraintMemoryClass));
        break;
    case RopeChainType::Powered:
        chain->chainData = hkpPoweredChainData_ctor(AllocHavokObject(kPoweredSize, kConstraintMemoryClass));
        break;
    }
}

// 0x82341A48. The first body makes no link; a stiff spring link can't be put in front.
void RopeChain_AddBody(RopeChain* chain, void* body, const Vec4* pivotA, const Vec4* pivotB, int32_t atEnd)
{
    const bool end = atEnd == 1;
    if (chain->bodyCount > 0 && end)
    {
        switch (chain->type)
        {
        case RopeChainType::BallSocket:
            hkpBallSocketChainData_AddPivots(chain->chainData, pivotA, pivotB);
            break;
        case RopeChainType::StiffSpring:
            hkpStiffSpringChainData_AddPivotsAndLength(chain->chainData, pivotA, pivotB, chain->springLength);
            break;
        case RopeChainType::Powered:
        {
            const Vec4 target{0.0f, 0.0f, 0.0f, 1.0f}; // unk_82DA49B0
            HavokReferencedObject* const motorX = NewPositionMotor();
            HavokReferencedObject* const motorY = NewPositionMotor();
            HavokReferencedObject* const motorZ = NewPositionMotor();
            hkpPoweredChainData_AddPivotsAndMotors(chain->chainData, pivotA, pivotB, &target, motorX, motorY, motorZ);
            break;
        }
        }
    }
    else if (chain->bodyCount > 0 && chain->type == RopeChainType::BallSocket)
    {
        auto* const link = InsertFront<HavokBallSocketLink>(HavokBallSocketChain_Links(chain->chainData));
        link->pivotA = *pivotA;
        link->pivotB = *pivotB;
    }
    else if (chain->bodyCount > 0 && chain->type == RopeChainType::Powered)
    {
        auto* const link = InsertFront<HavokPoweredLink>(HavokPoweredChain_Links(chain->chainData));
        link->pivotA = *pivotA;
        link->pivotB = *pivotB;
    }

    if (end)
        hkpConstraintChainInstance_addEntity(chain->instance, body);
    else
        ConstraintChainInstance_InsertEntityAtFront(chain->instance, body);
    ++chain->bodyCount;
}

// 0x82341D48
void RopeChain_RemoveBody(RopeChain* chain, int32_t atEnd)
{
    if (atEnd)
    {
        HavokArray& entities = chain->instance->entities;
        hkReferencedObject_removeReference(static_cast<void**>(entities.data)[entities.size - 1]);
        --entities.size;
    }
    else
    {
        ConstraintChainInstance_RemoveFrontEntity(chain->instance);
    }

    if (chain->bodyCount > 1)
    {
        if (chain->type == RopeChainType::BallSocket)
        {
            HavokArray* const links = HavokBallSocketChain_Links(chain->chainData);
            if (atEnd)
                --links->size;
            else
                RemoveFront<HavokBallSocketLink>(links);
        }
        else if (chain->type == RopeChainType::Powered)
        {
            HavokArray* const links = HavokPoweredChain_Links(chain->chainData);
            if (atEnd)
                --links->size;
            else
                RemoveFront<HavokPoweredLink>(links);
        }
    }
    --chain->bodyCount;
}

// ---- The bodies ----

// 0x82350508. A sphere when the segment is as long as it is thick, a capsule along x otherwise.
HavokReferencedObject* Rope_CreateSegmentShape(float length, float radius, float mass, HavokMassProperties* out)
{
    constexpr float kSphereTolerance = 0.01f; // flt_821051C0
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kSphereSize = 0x20;
    constexpr int32_t kCapsuleSize = 0x40;
    if (std::fabs(length - radius * 2.0f) < kSphereTolerance)
    {
        HavokReferencedObject* const memory = AllocHavokObject(kSphereSize, kShapeMemoryClass);
        hkpSphereShape_ctor_8292ACF0(reinterpret_cast<HavokSphereShape*>(memory), radius);
        Common_util_829D40F0(radius, mass, out);
        return memory;
    }
    const Vec4 vertexA = AlongX(length * 0.5f - radius);
    const Vec4 vertexB = AlongX(radius - length * 0.5f);
    HavokReferencedObject* const memory = AllocHavokObject(kCapsuleSize, kShapeMemoryClass);
    HavokReferencedObject* const shape = hkpCapsuleShape_ctor(memory, vertexA, vertexB, radius);
    Rope_util_829D67F8(&vertexA, &vertexB, radius, mass, out);
    return shape;
}

// 0x82350668
void Rope_CreateConstraintChain(PhysicsRope* rope, const PhysicsRopeParams* params)
{
    void* const memory = AllocHavok(static_cast<int32_t>(sizeof(RopeChain)), kChainMemoryClass);
    rope->chain = new (memory) RopeChain(params->chainType, params->chainTau, params->chainDamping, params->chainMaxError);
    rope->chain->memSizeAndFlags = static_cast<uint16_t>(sizeof(RopeChain));

    for (int32_t i = rope->firstActive; i < rope->endActive; ++i)
    {
        const Vec4* pivotA = &rope->pivotAhead;
        const Vec4* pivotB = &rope->pivotBehind;
        if (i == 0)
        {
            pivotA = &rope->firstPivotAhead;
            pivotB = &rope->firstPivotBehind;
        }
        else if (i == rope->segmentCount - 1)
        {
            pivotB = &rope->lastPivotBehind;
        }
        else if (i == 1)
        {
            pivotA = &rope->firstPivotAhead;
        }
        RopeChain_AddBody(rope->chain, rope->bodies[i], pivotA, pivotB, 1);
    }

    RopeChain* const chain = rope->chain;
    const float tau = 1.0f / std::sqrt(static_cast<float>(rope->segmentCount - 1));
    switch (chain->type)
    {
    case RopeChainType::BallSocket:
        HavokBallSocketChain_SetMaxErrorDistance(chain->chainData, params->chainMaxError);
        HavokChainData_SetTauAndDamping(chain->chainData, tau, params->chainDamping);
        break;
    case RopeChainType::StiffSpring:
        HavokStiffSpringChain_SetCfm(chain->chainData, kSpringToleranceScale * kSpringTolerance);
        HavokChainData_SetTauAndDamping(chain->chainData, tau, params->chainDamping);
        break;
    case RopeChainType::Powered:
        HavokChainData_SetTauAndDamping(chain->chainData, tau, params->chainDamping);
        HavokPoweredChain_SetCfmScales(chain->chainData, 1.5f, 1.0f);
        break;
    }
}

// 0x8234F5C0. The segments' capsules lie along the rope: its rotation after a quarter turn back about y.
PhysicsRope* Rope_Build(PhysicsRope* rope, Rope* owner, const PhysicsRopeParams* params)
{
    constexpr int32_t kBodySize = 0x200;
    constexpr int32_t kBodyMemoryClass = 45;
    constexpr float kQuarterTurn = -1.5707964f; // flt_821098CC
    HavokRigidBodyCinfo info;
    hkpRigidBodyCinfo_ctor(&info);
    HavokMassProperties segmentMass{};
    HavokMassProperties firstMass{};
    HavokMassProperties lastMass{};
    rope->rope = owner;
    rope->addBody = Rope_GetClass_callback_callback_824F79B0;
    rope->removeBody = Rope_GetClass_callback_callback_824F7B68;
    rope->bodyAfter = nullptr;
    rope->bodyBefore = nullptr;

    if (params->usesSegmentCount)
        rope->segmentCount = params->segmentCount;
    else
        rope->ropeLength = params->ropeLength;
    rope->segmentRadius = params->segmentRadius;
    rope->firstRadius = params->firstRadius;
    rope->lastRadius = params->lastRadius;
    rope->firstPivotLength = params->firstPivotLength;
    rope->lastPivotLength = params->lastPivotLength;
    rope->inertiaScale = params->inertiaScale;
    rope->segmentLength = params->segmentLength == 0.0f ? rope->segmentRadius * 2.0f : params->segmentLength;
    rope->firstLength = params->firstLength == 0.0f ? params->firstRadius * 2.0f : params->firstLength;
    rope->lastLength = params->lastLength == 0.0f ? params->lastRadius * 2.0f : params->lastLength;
    if (params->usesSegmentCount)
    {
        const int32_t links = std::max(rope->segmentCount - 1, 0);
        rope->ropeLength = static_cast<float>(links) * rope->segmentLength + rope->lastLength + rope->firstLength;
    }
    else
    {
        const float middle = rope->ropeLength - rope->firstLength - rope->lastLength;
        rope->segmentCount = static_cast<int32_t>(std::ceil(middle / rope->segmentLength)) + 2;
    }

    rope->bodies = static_cast<HavokReferencedObject**>(Mem_Alloc(static_cast<uint32_t>(sizeof(void*)) * rope->segmentCount));
    rope->limits = nullptr;
    HavokReferencedObject* const segmentShape =
        Rope_CreateSegmentShape(rope->segmentLength, rope->segmentRadius, params->segmentMass, &segmentMass);
    HavokReferencedObject* const firstShape =
        Rope_CreateSegmentShape(rope->firstLength, rope->firstRadius, params->firstMass, &firstMass);
    HavokReferencedObject* const lastShape =
        Rope_CreateSegmentShape(rope->lastLength, rope->lastRadius, params->lastMass, &lastMass);

    info.materialAndLimits[0] = params->linearDamping;
    info.materialAndLimits[1] = params->angularDamping;
    info.materialAndLimits[2] = kSegmentFriction;
    info.materialAndLimits[3] = kSegmentRestitution;
    info.materialAndLimits[4] = kSegmentMaxLinearVelocity;
    info.materialAndLimits[5] = kSegmentMaxAngularVelocity;
    info.deactivationTypes[0] = 2;
    info.quality = kSegmentQuality;
    info.unkB5 = 2;

    const float count = static_cast<float>(rope->segmentCount);
    const Vec4 step{(params->endPosition.x - params->startPosition.x) / count, (params->endPosition.y - params->startPosition.y) / count,
                    (params->endPosition.z - params->startPosition.z) / count, 0.0f};
    Vec4 position{params->startPosition.x + step.x * 0.5f, params->startPosition.y + step.y * 0.5f, params->startPosition.z + step.z * 0.5f,
                  params->startPosition.w};
    Vec4 turn;
    hkQuaternion_setAxisAngle(&turn, &g_axisY, kQuarterTurn);
    const Vec4 rotation = Quat_Multiply(params->rotation, turn);
    rope->firstActive = params->limitsActiveCount ? rope->segmentCount - params->activeCount : 0;
    rope->endActive = params->limitsLastActive ? params->lastActive + 1 : rope->segmentCount;
    rope->collisionGroup = params->collisionGroup;

    for (int32_t i = 0; i < rope->segmentCount; ++i)
    {
        info.position = position;
        if (i == 0)
        {
            info.shape = firstShape;
            SetSegmentMass(&info, firstMass);
        }
        else if (i == rope->segmentCount - 1)
        {
            info.shape = lastShape;
            SetSegmentMass(&info, lastMass);
        }
        else
        {
            info.shape = segmentShape;
            SetSegmentMass(&info, segmentMass);
        }
        info.collisionFilterInfo = SegmentFilter(i, rope->collisionGroup, kSegmentLayer);
        // The second test reads activeCount too, not lastActive, as on the Xbox.
        const bool outside =
            (params->limitsActiveCount && i < rope->segmentCount - params->activeCount) || (params->limitsLastActive && i >= params->activeCount);
        info.rotation = rotation;
        const Vec4 scale{rope->inertiaScale, rope->inertiaScale, rope->inertiaScale, rope->inertiaScale};
        hkMatrix3_mulColumnsComponentwise(info.inertiaTensor, &scale);
        rope->bodies[i] = hkpRigidBody_ctorWithCinfo(AllocHavokObject(kBodySize, kBodyMemoryClass), &info);
        HavokEntity_SetUserData(rope->bodies[i], owner);
        if (!outside)
        {
            position.x += step.x;
            position.y += step.y;
            position.z += step.z;
        }
    }
    HavokReferencedObject_RemoveReference(segmentShape);
    HavokReferencedObject_RemoveReference(firstShape);
    HavokReferencedObject_RemoveReference(lastShape);

    // With dword_82D9E734, 0 here, set, pivotAhead and pivotBehind are zero and the rest is left.
    rope->pivotAhead = AlongX(rope->segmentLength * 0.5f);
    rope->pivotBehind = AlongX(-(rope->segmentLength * 0.5f));
    rope->firstPivotAhead = AlongX(rope->firstPivotLength * 0.5f);
    rope->firstPivotBehind = AlongX(-(rope->firstPivotLength * 0.5f));
    rope->lastPivotAhead = AlongX(rope->lastPivotLength * 0.5f);
    rope->lastPivotBehind = AlongX(-(rope->lastPivotLength * 0.5f));
    Rope_CreateConstraintChain(rope, params);

    if (params->limitsTurn)
    {
        const Vec4 kTwist{1.0f, 0.0f, 0.0f, 0.0f};
        const int32_t links = rope->segmentCount - 1;
        rope->limits = static_cast<HavokReferencedObject**>(Mem_Alloc(static_cast<uint32_t>(sizeof(void*)) * links));
        for (int32_t i = 0; i < links; ++i)
        {
            const Vec4* planeA = &g_axisZ;
            const Vec4* planeB = &g_axisZ;
            if (params->alternatesPlanes)
            {
                planeA = i % 2 ? &g_axisZ : &g_axisY;
                planeB = i % 2 ? &g_axisY : &g_axisZ;
            }
            rope->limits[i] = Constraint_CreateRagdollLimits(rope->bodies[i], rope->bodies[i + 1], kTwist, kTwist, *planeA,
                                                            *planeB, -params->coneLimit, params->coneLimit, -params->planeLimit,
                                                            params->planeLimit, -params->twistLimit, params->twistLimit, kLimitsUnk7);
        }
    }
    rope->unk104 = 0;
    return rope;
}

// 0x8234FEE8
void Rope_AddToWorld(PhysicsRope* rope, void* world)
{
    const int32_t count = rope->endActive - rope->firstActive;
    for (int32_t i = rope->firstActive; i < rope->endActive; ++i)
        if (rope->addBody)
            rope->addBody(rope->rope, rope->bodies[i], i);
    if (count > 1)
        hkpWorld_AddConstraint(world, rope->chain->instance);
    if (rope->limits)
        for (int32_t i = rope->firstActive; i < rope->endActive - 1; ++i)
            hkpWorld_AddConstraint(world, rope->limits[i]);
}

// 0x8234FFC0. The limits go up to the last but one, unlike the ones Rope_AddToWorld adds.
void Rope_RemoveFromWorld(PhysicsRope* rope, void* world, int32_t removeBodies)
{
    int32_t result;
    if (rope->limits)
        for (int32_t i = rope->firstActive; i < rope->endActive - 2; ++i)
            hkpWorld_RemoveConstraint(&result, world, rope->limits[i]);
    if (rope->endActive - rope->firstActive > 1)
        hkpWorld_RemoveConstraint(&result, world, rope->chain->instance);
    if (removeBodies)
    {
        for (int32_t i = rope->firstActive; i < rope->endActive; ++i)
            if (rope->removeBody)
                rope->removeBody(rope->rope, rope->bodies[i]);
        return;
    }
    for (int32_t i = 0; i < rope->segmentCount; ++i)
        rope->bodies[i] = nullptr;
    rope->segmentCount = 0;
}

// 0x823500E8
void vehicleBlockStickyBall_shared_helper(PhysicsRope* rope, void* world)
{
    int32_t result;
    if (rope->endActive - rope->firstActive > 1)
        hkpWorld_RemoveConstraint(&result, world, rope->chain->instance);
    if (rope->firstActive + 1 < rope->segmentCount)
    {
        HavokEntity_SetFilterInfo(rope->bodies[rope->firstActive + 1], kSegmentLayer);
        hkpWorld_UpdateCollisionFilterOnEntity(world, rope->bodies[rope->firstActive + 1], 0, 1);
    }

    const int32_t added = rope->firstActive - 1;
    HavokEntity_SetFilterInfo(rope->bodies[added], kEndSegmentLayer);
    if (rope->addBody)
        rope->addBody(rope->rope, rope->bodies[added], added);
    const Vec4* pivotA = &rope->pivotAhead;
    const Vec4* pivotB = &rope->pivotBehind;
    if (added == 0)
    {
        pivotA = &rope->firstPivotAhead;
        pivotB = &rope->firstPivotBehind;
    }
    else if (added == rope->segmentCount - 1)
    {
        pivotB = &rope->lastPivotBehind;
    }
    else if (added == 1)
    {
        pivotA = &rope->firstPivotAhead;
    }
    else if (added == rope->segmentCount - 2)
    {
        pivotA = &rope->lastPivotAhead;
    }
    RopeChain_AddBody(rope->chain, rope->bodies[added], pivotA, pivotB, 0);

    if (rope->endActive - added > 1)
        hkpWorld_AddConstraint(world, rope->chain->instance);
    if (rope->limits)
        for (int32_t i = added; i < std::min(rope->firstActive, rope->segmentCount - 2); ++i)
            hkpWorld_AddConstraint(world, rope->limits[i]);
    rope->firstActive = added;
}

// 0x82350368
void Rope_RemoveSegmentsFromStart(PhysicsRope* rope, void* world, int32_t count)
{
    int32_t result;
    if (rope->endActive - rope->firstActive > 1)
        hkpWorld_RemoveConstraint(&result, world, rope->chain->instance);
    const int32_t first = rope->firstActive + count;
    for (int32_t i = rope->firstActive; i < first; ++i)
    {
        if (rope->limits && i < rope->segmentCount - 2)
            hkpWorld_RemoveConstraint(&result, world, rope->limits[i]);
        if (rope->removeBody)
            rope->removeBody(rope->rope, rope->bodies[i]);
        RopeChain_RemoveBody(rope->chain, 0);
    }
    rope->firstActive = first;
    for (int32_t i = first; i < rope->endActive; ++i)
    {
        const bool lastOfMany = i >= rope->endActive - 1 && rope->firstActive <= rope->endActive - 3;
        HavokEntity_SetFilterInfo(rope->bodies[i],
                                  SegmentFilter(i, rope->collisionGroup, lastOfMany ? kSegmentLayer : kEndSegmentLayer));
        hkpWorld_UpdateCollisionFilterOnEntity(world, rope->bodies[i], 1, 0);
    }
    if (rope->endActive - rope->firstActive > 1)
        hkpWorld_AddConstraint(world, rope->chain->instance);
}

// 0x823A95E8. Only for a body with property 0x2009 and a mesh shape (type 10), or one under a tree (type 11).
uint32_t Rope_GetClass_callback_callback_helper_823A95E8(void* body, uint32_t object)
{
    constexpr uint32_t kNoKey = 0xFFFFFFFF;
    constexpr uint32_t kPropertyShapeTable = 0x2009;
    constexpr int32_t kShapeMesh = 10;
    constexpr int32_t kShapeTree = 11;
    if (!body || !HavokEntity_HasProperty(body, kPropertyShapeTable) || !object)
        return kNoKey;
    const void* mesh = HavokEntity_Shape(body);
    const int32_t type = HavokShape_Type(mesh);
    if (type == kShapeTree)
        mesh = HavokShape_MoppCollection(mesh);
    else if (type != kShapeMesh)
        return kNoKey;
    const uint32_t* const table = HavokShape_ObjectTable(mesh);
    uint32_t key = HavokShape_FirstKey(mesh);
    while (key != kNoKey && table[key] != object)
        key = HavokShape_NextKey(mesh, key);
    return key;
}
