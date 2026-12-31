#include <algorithm>

#include "physics/world.h"

using physics::AsBody;

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr int32_t kPointerSize = static_cast<int32_t>(sizeof(void*));

HavokAction* AsAction(void* action)
{
    return static_cast<HavokAction*>(action);
}

void Attach(HavokAction* action, void* entity)
{
    AsBody(entity)->actions.push_back(action);
}
} // namespace

HavokReferencedObject* HavokAction::Clone(const HavokArray*, const HavokArray*)
{
    return nullptr;
}

// 0x8296C6F0
HavokUnaryAction::HavokUnaryAction(void* entity, uint32_t userData) : HavokAction(userData), entity(entity)
{
    if (entity)
        hkReferencedObject_addReference(entity);
}

// 0x8296C758
HavokUnaryAction::~HavokUnaryAction()
{
    if (entity)
        hkReferencedObject_removeReference(entity);
}

// 0x8296C650
void HavokUnaryAction::EntityGone(void*)
{
    if (world)
        world->RemoveActionNow(this);
}

HavokArrayAction::HavokArrayAction(uint32_t userData)
    : HavokAction(userData), entities(nullptr), entityCount(0), capacityAndFlags(kHavokArrayDontDeallocate)
{
}

// 0x8296D588
HavokArrayAction::~HavokArrayAction()
{
    for (int32_t i = 0; i < entityCount; ++i)
        hkReferencedObject_removeReference(entities[i]);
    if (capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, entities, (capacityAndFlags & kHavokArrayCapacityMask) * kPointerSize,
                                       kArrayMemoryClass);
}

// 0x8296D380
void HavokArrayAction::EntityGone(void*)
{
    if (world)
        world->RemoveActionNow(this);
}

// 0x8296D618
void hkpArrayAction_AddEntity(HavokArrayAction* action, void* entity)
{
    if (action->entityCount == (action->capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(&action->entities, kPointerSize);
    action->entities[action->entityCount++] = entity;
    hkReferencedObject_addReference(entity);
    if (action->world)
        Attach(action, entity);
}

// 0x8296D3E0
void hkpArrayAction_RemoveEntity(HavokArrayAction* action, void* entity)
{
    void** const end = action->entities + action->entityCount;
    void** const at = std::find(action->entities, end, entity);
    if (at == end)
        return;
    *at = end[-1];
    --action->entityCount;
    if (action->world)
        hkpWorld_DetachActionFromEntity(action->world, action, entity);
    hkReferencedObject_removeReference(entity);
}

// 0x8296C668
void hkpUnaryAction_SetEntity(HavokUnaryAction* action, void* entity)
{
    if (action->entity)
    {
        if (action->world)
            hkpWorld_DetachActionFromEntity(action->world, action, action->entity);
        hkReferencedObject_removeReference(action->entity);
    }
    action->entity = entity;
    hkReferencedObject_addReference(entity);
    if (action->world)
        Attach(action, entity);
}

// 0x829648B8
void hkpWorld_DetachActionFromEntity(void*, void* action, void* entity)
{
    std::erase(AsBody(entity)->actions, AsAction(action));
}

void* HavokAction_World(void* action)
{
    return AsAction(action)->world;
}

void HavokAction_CopyUserData(HavokUnaryAction* to, const HavokUnaryAction* from)
{
    to->userData = from->userData;
}

void HavokAction_Entities(void* action, HavokArray* entities)
{
    const HavokAction* const own = AsAction(action);
    for (int32_t i = 0; i < own->EntityCount(); ++i)
    {
        if (entities->size == (entities->capacityAndFlags & kHavokArrayCapacityMask))
            hkArrayUtil__reserveMore(entities, kPointerSize);
        static_cast<void**>(entities->data)[entities->size++] = own->EntityAt(i);
    }
}

// Neither kind of action has any.
void HavokAction_Phantoms(void*, HavokArray*) {}

HavokReferencedObject* HavokAction_Clone(void* action, const HavokArray* entities, const HavokArray* phantoms)
{
    return AsAction(action)->Clone(entities, phantoms);
}
