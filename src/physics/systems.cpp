#include <algorithm>
#include <new>

#include "libraries/havok.h"

// hkpPhysicsSystem: the bodies, constraints, actions and phantoms that go into a world together.

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr int32_t kPointerSize = static_cast<int32_t>(sizeof(void*));

static_assert(sizeof(HavokPhysicsSystemBase) <= sizeof(HavokPhysicsSystem));

void** Items(const HavokArray& array)
{
    return static_cast<void**>(array.data);
}

void RemoveReferences(const HavokArray& array)
{
    for (int32_t i = 0; i < array.size; ++i)
    {
        if (void* const object = Items(array)[i])
            hkReferencedObject_removeReference(object);
    }
}

void Free(const HavokArray& array)
{
    if (array.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, array.data,
                                       (array.capacityAndFlags & kHavokArrayCapacityMask) * kPointerSize,
                                       kArrayMemoryClass);
}

// One the game derives its own from is given as the struct callers keep on the stack, and is the same object.
HavokPhysicsSystemBase* AsSystem(HavokPhysicsSystem* system)
{
    return reinterpret_cast<HavokPhysicsSystemBase*>(system);
}

void** Give(const HavokArray& array, int32_t* count)
{
    *count = array.size;
    return Items(array);
}
} // namespace

// 0x82967B80
HavokPhysicsSystemBase::HavokPhysicsSystemBase()
    : bodies{nullptr, 0, kHavokArrayDontDeallocate}, constraints{nullptr, 0, kHavokArrayDontDeallocate},
      actions{nullptr, 0, kHavokArrayDontDeallocate}, phantoms{nullptr, 0, kHavokArrayDontDeallocate}, name(nullptr),
      userData(nullptr), isActive(true)
{
    referenceCount = 1;
}

// 0x82967BE0
HavokPhysicsSystemBase::~HavokPhysicsSystemBase()
{
    RemoveReferences(bodies);
    RemoveReferences(phantoms);
    RemoveReferences(constraints);
    RemoveReferences(actions);
    Free(phantoms);
    Free(actions);
    Free(constraints);
    Free(bodies);
}

void hkpPhysicsSystem_ctor_82967B80(HavokPhysicsSystem* system)
{
    new (system->storage) HavokPhysicsSystemBase;
}

void hkpPhysicsSystem_dtor(HavokPhysicsSystem* system)
{
    AsSystem(system)->~HavokPhysicsSystemBase();
}

// 0x829680E0
void hkpBreakOffPartsUtil_util_829680E0(HavokPhysicsSystem* system, void* body)
{
    if (!body)
        return;
    hkReferencedObject_addReference(body);
    HavokArray& bodies = AsSystem(system)->bodies;
    if (bodies.size == (bodies.capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(&bodies, kPointerSize);
    Items(bodies)[bodies.size++] = body;
}

void** HavokPhysicsSystem_Bodies(HavokReferencedObject* system, int32_t* count)
{
    return Give(static_cast<HavokPhysicsSystemBase*>(system)->bodies, count);
}

void** HavokPhysicsSystem_Constraints(HavokReferencedObject* system, int32_t* count)
{
    return Give(static_cast<HavokPhysicsSystemBase*>(system)->constraints, count);
}

void** HavokPhysicsSystem_Actions(HavokReferencedObject* system, int32_t* count)
{
    return Give(static_cast<HavokPhysicsSystemBase*>(system)->actions, count);
}

void** HavokPhysicsSystem_Phantoms(HavokReferencedObject* system, int32_t* count)
{
    return Give(static_cast<HavokPhysicsSystemBase*>(system)->phantoms, count);
}

void* const* HavokPhysicsSystem_RigidBodies(const HavokPhysicsSystem* system, int32_t* count)
{
    return Give(AsSystem(const_cast<HavokPhysicsSystem*>(system))->bodies, count);
}

// 0x82966790. Each batch goes in one by one instead when it has a null, which is skipped.
void hkpWorld_AddPhysicsSystem(void* world, HavokPhysicsSystem* system)
{
    const HavokPhysicsSystemBase& own = *AsSystem(system);
    const auto isFull = [](const HavokArray& array) {
        return std::none_of(Items(array), Items(array) + array.size, [](const void* object) { return !object; });
    };

    const int32_t activation = own.isActive ? 1 : 0;
    if (own.bodies.size > 0 && isFull(own.bodies))
    {
        hkpWorld_AddEntityBatch(world, Items(own.bodies), own.bodies.size, activation);
    }
    else
    {
        for (int32_t i = 0; i < own.bodies.size; ++i)
        {
            if (void* const body = Items(own.bodies)[i])
                hkpWorld_AddEntity(world, body, activation);
        }
    }

    if (own.phantoms.size > 0 && isFull(own.phantoms))
    {
        hkpWorld_AddPhantomBatch(world, Items(own.phantoms), own.phantoms.size);
    }
    else
    {
        for (int32_t i = 0; i < own.phantoms.size; ++i)
        {
            if (void* const phantom = Items(own.phantoms)[i])
                hkpWorld_AddPhantom(world, phantom);
        }
    }

    for (int32_t i = 0; i < own.actions.size; ++i)
    {
        if (void* const action = Items(own.actions)[i])
            hkpWorld_AddAction(world, action);
    }
    for (int32_t i = 0; i < own.constraints.size; ++i)
    {
        void* const constraint = Items(own.constraints)[i];
        if (constraint && (HavokConstraint_Entity(constraint, 0) || HavokConstraint_Entity(constraint, 1)))
            hkpWorld_AddConstraint(world, constraint);
    }
}
