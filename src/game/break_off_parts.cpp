#include "game/break_off_parts.h"

#include <cstring>

#include "core/thread_context.h"
#include "game/physics_world.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
constexpr int32_t kArrayMemoryClass = 23;
constexpr uint32_t kPropertyBreakable = 8194;

template <typename T>
T* Push(HavokArray* array)
{
    if (array->size == (array->capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(array, sizeof(T));
    return &static_cast<T*>(array->data)[array->size++];
}

template <typename T>
const T& At(const HavokArray& array, int32_t index)
{
    return static_cast<const T*>(array.data)[index];
}
} // namespace

// 0x8233C740
void HavokBreakOffUtil_StopWatching(void* util, void* body)
{
    HavokReferencedObject* const listener = HavokEntity_BreakOffListener(body);
    if (!listener)
        return;
    hkpEntity_RemoveCollisionListener(body, HavokBreakOffListener_CollisionListener(listener));
    HavokEntity_SetBreakOffListener(body, nullptr);
    HavokArray* const listeners = HavokBreakOffUtil_Listeners(util);
    auto** const items = static_cast<HavokReferencedObject**>(listeners->data);
    for (int32_t i = 0; i < listeners->size; ++i)
    {
        if (items[i] != listener)
            continue;
        items[i] = items[--listeners->size];
        break;
    }
    HavokReferencedObject_RemoveReference(listener);
    HavokEntity_CompactCollisionListeners(body);
}

// 0x8233C810
void BreakOffPartsRegistry_AddParts(BreakOffPartsRegistry* parts, void* util, void* body, const HavokArray* bodies,
                                     const HavokArray* impulses, const HavokArray* keys, int32_t* indices,
                                     int32_t indexCount)
{
    const auto bodyKey = reinterpret_cast<uintptr_t>(body);
    bool found;
    if (!*hkMap_hasKey(&found, &parts->breakableOfBody, body))
    {
        if (parts->breakableCount == (parts->breakableCapacity & kHavokArrayCapacityMask))
            hkArrayUtil__reserveMore(&parts->breakables, sizeof(BreakOffBody));
        BreakOffBody* const entry = &parts->breakables[parts->breakableCount++];
        hkMap_ctor(&entry->partOfShapeKey);
        entry->parts = HavokArray{nullptr, 0, kHavokArrayDontDeallocate};
        entry->heldPartIndices = HavokArray{indices, indexCount, indexCount | kHavokArrayDontDeallocate};
        entry->body = body;
        hkMap_insert(&parts->breakableOfBody, bodyKey, parts->breakableCount - 1);
    }
    BreakOffBody* const entry =
        &parts->breakables[hkMap_getWithDefault(&parts->breakableOfBody, bodyKey, -1)];
    for (int32_t i = 0; i < bodies->size; ++i)
    {
        auto* const item = Push<BreakOffPart>(&entry->parts);
        const int32_t index = entry->parts.size - 1;
        const auto& own = At<HavokArray>(*keys, i);
        const int32_t bytes = own.size * static_cast<int32_t>(sizeof(uint32_t));
        item->shapeKeys.data = hkThreadMemory_allocateChunk(t_havokThreadMemory, bytes, kArrayMemoryClass);
        item->shapeKeys.size = own.size;
        item->shapeKeys.capacityAndFlags = own.size;
        std::memcpy(item->shapeKeys.data, own.data, static_cast<size_t>(bytes));
        item->breakImpulse = At<float>(*impulses, i);
        item->body = At<void*>(*bodies, i);
        item->transform = HavokRigidBody_Transform(item->body);
        for (int32_t j = 0; j < item->shapeKeys.size; ++j)
        {
            const uint32_t key = At<uint32_t>(item->shapeKeys, j);
            hkpBreakOffPartsUtil_MarkPieceBreakable(util, body, key, item->breakImpulse);
            hkMap_insert(&entry->partOfShapeKey, key, index);
            if (!HavokEntity_HasProperty(body, kPropertyBreakable))
                hkpWorldObject_AddProperty(body, kPropertyBreakable, 1);
        }
    }
}

// 0x8233D0A0
int32_t BreakOffPartsRegistry_RestoreBody(BreakOffPartsRegistry* parts, void* util, GameWorld* world, void* body)
{
    const int32_t index = hkMap_getWithDefault(&parts->breakableOfBody, reinterpret_cast<uintptr_t>(body), -1);
    if (index == -1)
        return 0;
    const BreakOffBody* const entry = &parts->breakables[index];
    for (int32_t i = 0; i <= entry->partOfShapeKey.hashMod; ++i)
    {
        uintptr_t key;
        intptr_t itemIndex;
        if (!HavokMap_Slot(&entry->partOfShapeKey, i, &key, &itemIndex))
            continue;
        const auto& item = At<BreakOffPart>(entry->parts, static_cast<int32_t>(itemIndex));
        if (!HavokEntity_World(item.body))
            continue;
        WorldPhysics_RemoveBody(&world->physics, world, item.body, 1);
        hkpBreakOffPartsUtil_MarkPieceBreakable(util, body, static_cast<uint32_t>(key), item.breakImpulse);
    }
    return 1;
}
