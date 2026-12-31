#include "game/physics_system.h"

#include <algorithm>
#include <new>

#include "core/thread_context.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr int32_t kConstraintMemoryClass = 44;
constexpr int32_t kSystemMemoryClass = 47;
constexpr int32_t kInstanceSize = 0x2C; // an hkpConstraintInstance on the Xbox

void**& Items(HavokArray& array)
{
    return reinterpret_cast<void**&>(array.data);
}

void* const* Items(const HavokArray& array)
{
    return static_cast<void* const*>(array.data);
}

void Resize(HavokArray* array, int32_t size)
{
    const int32_t capacity = array->capacityAndFlags & kHavokArrayCapacityMask;
    if (capacity < size)
        hkArrayUtil__reserve(array, std::max(size, capacity * 2), sizeof(void*));
    array->size = size;
}

void Free(HavokArray* array)
{
    if (array->capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(
            t_havokThreadMemory, array->data,
            static_cast<int32_t>(sizeof(void*)) * (array->capacityAndFlags & kHavokArrayCapacityMask),
            kArrayMemoryClass);
}

void DropAll(HavokArray& array)
{
    const int32_t count = array.size;
    for (int32_t i = 0; i < count; ++i)
    {
        void*& item = Items(array)[i];
        if (!item)
            continue;
        HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(item));
        item = nullptr;
    }
}

// What stands in copies where item stands in originals, or null; the Xbox reads before copies for an action's.
void* CopyOf(const HavokArray& originals, const HavokArray& copies, const void* item)
{
    for (int32_t i = 0; i < originals.size; ++i)
    {
        if (Items(originals)[i] == item)
            return Items(copies)[i];
    }
    return nullptr;
}

HavokReferencedObject* CloneConstraint(const HavokPhysicsSystemBase& from, const GamePhysicsSystem& to, void* constraint)
{
    void* const bodyA = CopyOf(from.bodies, to.bodies, HavokConstraint_Entity(constraint, 0));
    void* const bodyB = CopyOf(from.bodies, to.bodies, HavokConstraint_Entity(constraint, 1));
    void* const own = HavokConstraint_Data(constraint);
    HavokReferencedObject* data = hkpConstraintData_Clone(&from, own);
    if (!data)
    {
        data = static_cast<HavokReferencedObject*>(own);
        if (data->memSizeAndFlags)
            ++data->referenceCount;
    }
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kInstanceSize, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kInstanceSize;
    HavokReferencedObject* const instance =
        hkpConstraintInstance_ctor(memory, bodyA, bodyB, data, HavokConstraint_Priority(constraint));
    HavokReferencedObject_RemoveReference(data);
    return instance;
}

HavokReferencedObject* CloneAction(const HavokPhysicsSystemBase& from, const GamePhysicsSystem& to, void* action)
{
    HavokArray entities{nullptr, 0, kHavokArrayDontDeallocate};
    HavokAction_Entities(action, &entities);
    HavokArray entityCopies{nullptr, 0, kHavokArrayDontDeallocate};
    Resize(&entityCopies, entities.size);
    for (int32_t i = 0; i < entities.size; ++i)
        Items(entityCopies)[i] = CopyOf(from.bodies, to.bodies, Items(entities)[i]);

    HavokArray phantoms{nullptr, 0, kHavokArrayDontDeallocate};
    HavokAction_Phantoms(action, &phantoms);
    HavokArray phantomCopies{nullptr, 0, kHavokArrayDontDeallocate};
    Resize(&phantomCopies, phantoms.size);
    for (int32_t i = 0; i < phantoms.size; ++i)
        Items(phantomCopies)[i] = CopyOf(from.phantoms, to.phantoms, Items(phantoms)[i]);

    HavokReferencedObject* const clone = HavokAction_Clone(action, &entityCopies, &phantomCopies);
    Free(&phantomCopies);
    Free(&phantoms);
    Free(&entityCopies);
    Free(&entities);
    return clone;
}
} // namespace

// 0x82351590
GamePhysicsSystem::~GamePhysicsSystem()
{
    DropAll(constraints);
    DropAll(actions);
    DropAll(bodies);
    DropAll(phantoms);
}

// 0x82351720 is the deleting destructor, which frees the chunk by its memSizeAndFlags.
void GamePhysicsSystem::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kSystemMemoryClass);
}

// 0x82351910
HavokReferencedObject* PhysicsSystem_Clone(HavokReferencedObject* system)
{
    const auto& from = *static_cast<const HavokPhysicsSystemBase*>(system);
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(GamePhysicsSystem), kSystemMemoryClass);
    auto* const to = new (memory) GamePhysicsSystem;
    to->memSizeAndFlags = sizeof(GamePhysicsSystem);
    to->name = from.name;
    to->userData = from.userData;
    to->isActive = from.isActive;
    Resize(&to->bodies, from.bodies.size);
    Resize(&to->phantoms, from.phantoms.size);
    Resize(&to->constraints, from.constraints.size);
    Resize(&to->actions, from.actions.size);
    for (int32_t i = 0; i < from.bodies.size; ++i)
        Items(to->bodies)[i] = HavokEntity_Clone(Items(from.bodies)[i]);
    for (int32_t i = 0; i < from.phantoms.size; ++i)
        Items(to->phantoms)[i] = HavokPhantom_Clone(Items(from.phantoms)[i]);
    for (int32_t i = 0; i < from.constraints.size; ++i)
        Items(to->constraints)[i] = CloneConstraint(from, *to, Items(from.constraints)[i]);
    for (int32_t i = 0; i < from.actions.size; ++i)
    {
        void* const action = Items(from.actions)[i];
        Items(to->actions)[i] = action ? CloneAction(from, *to, action) : nullptr;
    }
    return to;
}

// 0x823525E0
void ConstraintData_ApplyTransform(void* system, void* data, void* bodyB, const Matrix44* transform)
{
    enum
    {
        kBallAndSocket = 0,
        kHinge = 1,
        kLimitedHinge = 2,
        kPrismatic = 6,
        kRagdoll = 7,
        kStiffSpring = 8,
        kWheel = 9,
        kBreakable = 12,
        kMalleable = 13,
        kPointToPlane = 14,
    };
    const int32_t type = HavokConstraintData_Type(data);
    if (type == kBreakable)
    {
        ConstraintData_ApplyTransform(system, HavokBreakableData_Inner(data), bodyB, transform);
        return;
    }
    if (type == kMalleable)
    {
        ConstraintData_ApplyTransform(system, hkpMalleableConstraintData_GetInnerData(data), bodyB, transform);
        return;
    }
    if (bodyB)
        return;

    auto* const object = static_cast<HavokReferencedObject*>(data);
    if (type == kBallAndSocket || type == kStiffSpring)
    {
        Vec4 pivotA;
        Vec4 pivotB;
        HavokConstraintData_Pivots(data, &pivotA, &pivotB);
        hkVector4_setTransformedPos(&pivotB, transform, &pivotB);
        if (type == kBallAndSocket)
            hkpBallAndSocketConstraintData_SetInBodySpace(object, &pivotA, &pivotB);
        else
            HavokStiffSpring_SetPivotB(data, &pivotB);
        return;
    }
    if (type != kHinge && type != kLimitedHinge && type != kPrismatic && type != kRagdoll && type != kWheel &&
        type != kPointToPlane)
        return;

    const Matrix44 frameA = HavokConstraintData_FrameA(data);
    const Matrix44 frameB = HavokConstraintData_FrameB(data);
    Vec4 pivotB;
    hkVector4_setTransformedPos(&pivotB, transform, &frameB.r[3]);
    Vec4 axisB;
    Vec4 perpB;
    switch (type)
    {
    case kHinge:
        hkVector4_setRotatedDir(&axisB, transform, &frameB.r[0]);
        hkpHingeConstraintData_SetInBodySpace(data, &frameA.r[3], &pivotB, &frameA.r[0], &axisB);
        break;
    case kLimitedHinge:
        hkVector4_setRotatedDir(&axisB, transform, &frameB.r[0]);
        hkVector4_setRotatedDir(&perpB, transform, &frameB.r[1]);
        hkpLimitedHingeConstraintData_SetInBodySpace(object, &frameA.r[3], &pivotB, &frameA.r[0], &axisB, &frameA.r[1],
                                                     &perpB);
        break;
    case kPrismatic:
        hkVector4_setRotatedDir(&axisB, transform, &frameB.r[0]);
        hkVector4_setRotatedDir(&perpB, transform, &frameB.r[1]);
        hkpPrismaticConstraintData_SetInBodySpace(object, &frameA.r[3], &pivotB, &frameA.r[0], &axisB, &frameA.r[1],
                                             &perpB);
        break;
    case kRagdoll:
        hkVector4_setRotatedDir(&perpB, transform, &frameB.r[1]);
        hkVector4_setRotatedDir(&axisB, transform, &frameB.r[0]);
        hkpRagdollConstraintData_SetInBodySpace(object, &frameA.r[3], &pivotB, &frameA.r[1], &perpB, &frameA.r[0],
                                                &axisB);
        break;
    case kWheel:
    {
        Vec4 axleA;
        Vec4 axleB;
        Vec4 steeringB;
        HavokWheel_Axes(data, &axleA, &axleB, &steeringB);
        hkVector4_setRotatedDir(&axisB, transform, &frameB.r[0]);
        hkVector4_setRotatedDir(&axleB, transform, &axleB);
        hkVector4_setRotatedDir(&steeringB, transform, &steeringB);
        hkpWheelConstraintData_SetInBodySpace(data, &frameA.r[3], &pivotB, &axleA, &axleB, &axisB, &steeringB);
        break;
    }
    case kPointToPlane:
        hkVector4_setRotatedDir(&axisB, transform, &frameB.r[HavokPointToPlane_Axis(data)]);
        hkpPointToPlaneConstraintData_SetInBodySpace(data, &frameA.r[3], &pivotB, &axisB);
        break;
    default:
        break;
    }
}

// 0x82352B88. The Xbox also checks the rotation of an aabb phantom's transform, to no effect.
void Phantom_ApplyTransform(void* phantom, const Matrix44* transform)
{
    const uint32_t type = HavokPhantom_Type(phantom);
    if (type == 0)
    {
        Vec4 aabb[2];
        HavokPhantom_Aabb(phantom, aabb);
        for (Vec4& corner : aabb)
            corner = Vec4{corner.x + transform->r[3].x, corner.y + transform->r[3].y, corner.z + transform->r[3].z,
                          corner.w + transform->r[3].w};
        hkpAabbPhantom_SetAabb(static_cast<HavokAabbPhantom*>(phantom), aabb);
    }
    else if (type < 3)
    {
        const Matrix44 own = HavokPhantom_Transform(phantom);
        Matrix44 moved;
        hkTransform_setMul(&moved, &own, transform);
        hkpShapePhantom_setTransform(phantom, &moved);
    }
    else
    {
        g_havokError->Message(1, 101098872, "Don't know how to transform this phantom",
                            "D:\\Work\\Banjo\\DLC\\Ghoulies\\game\\havok\\havok_system.cpp", 1099);
    }
}

// 0x82352D30
void PhysicsSystem_ApplyTransform(HavokReferencedObject* system, const Matrix44* transform)
{
    auto* const own = static_cast<HavokPhysicsSystemBase*>(system);
    for (int32_t i = 0; i < own->bodies.size; ++i)
    {
        void* const body = Items(own->bodies)[i];
        const Matrix44 at = HavokRigidBody_Transform(body);
        Matrix44 moved;
        hkTransform_setMul(&moved, transform, &at);
        hkpRigidBody_setTransform(body, &moved);
    }
    for (int32_t i = 0; i < own->constraints.size; ++i)
    {
        void* const constraint = Items(own->constraints)[i];
        ConstraintData_ApplyTransform(own, HavokConstraint_Data(constraint),
                                                 HavokConstraint_Entity(constraint, 1), transform);
    }
    for (int32_t i = 0; i < own->phantoms.size; ++i)
        Phantom_ApplyTransform(Items(own->phantoms)[i], transform);
}
