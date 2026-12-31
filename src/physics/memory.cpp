#include <algorithm>
#include <bit>
#include <cstring>
#include <mutex>
#include <set>

#include "core/memory.h"
#include "libraries/havok.h"
#include "physics/jolt.h"

#pragma warning(push, 0)
#include <Jolt/Core/Factory.h>
#include <Jolt/RegisterTypes.h>
#pragma warning(pop)

namespace
{
constexpr int32_t kAlignment = 16;
constexpr int32_t kArrayMemoryClass = 23;
constexpr uintptr_t kFreeKey = ~static_cast<uintptr_t>(0);

struct MapElement
{
    uintptr_t key;
    intptr_t value;
};

// hkThreadMemory: the thread's stack; chunks go straight to the game's allocator.
class ThreadMemory final : public HavokThreadMemory
{
public:
    explicit ThreadMemory(HavokMemory* memory) { sharedMemory = memory; }
    virtual ~ThreadMemory() = default;
    void vf0() override {}
    void vf1() override {}
    void SetStackArea(void* stack, int32_t size) override
    {
        m_base = static_cast<uint8_t*>(stack);
        m_top = m_base;
        m_end = m_base + size;
    }
    void ReleaseCachedMemory() override {}
    void Destroy(int32_t flags) override
    {
        if (flags & 1)
            delete this;
    }

    void* Push(int32_t size)
    {
        if (m_end - m_top < size)
            return physics::Allocate(static_cast<std::size_t>(size));
        uint8_t* const p = m_top;
        m_top += size;
        return p;
    }

    void Pop(void* p)
    {
        auto* const at = static_cast<uint8_t*>(p);
        if (at >= m_base && at < m_end)
            m_top = at;
        else
            physics::Free(p);
    }

private:
    uint8_t* m_base = nullptr;
    uint8_t* m_top = nullptr;
    uint8_t* m_end = nullptr;
};

// hkError: hands messages that aren't turned off to the game's own report function.
class ErrorReporter final : public HavokError
{
public:
    void vf0() override {}
    void vf1() override {}
    void vf2() override {}
    int32_t Message(int32_t, uint32_t id, const char* message, const char*, int32_t) override
    {
        bool report;
        {
            const std::lock_guard<std::mutex> lock(m_mutex);
            report = !m_disabled.contains(id);
        }
        if (report && m_report)
            m_report(message, m_object);
        return 0;
    }
    void SetEnabled(uint32_t id, bool enabled) override
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        if (enabled)
            m_disabled.erase(id);
        else
            m_disabled.insert(id);
    }

    HavokErrorReport m_report = nullptr;
    void* m_object = nullptr;

private:
    std::mutex m_mutex;
    std::set<uint32_t> m_disabled;
};

ErrorReporter g_errorReporter;

// Shape keys and pointers alike; the Xbox drops the low four bits, which bunches small keys up.
int32_t SlotOf(uintptr_t key, int32_t hashMod)
{
    return static_cast<int32_t>((static_cast<uint64_t>(key) * 0x9E3779B97F4A7C15ull) >> 32) & hashMod;
}

MapElement* Elements(const HavokMap* map)
{
    return static_cast<MapElement*>(map->elements);
}

void PutInMap(HavokMap* map, uintptr_t key, intptr_t value)
{
    MapElement* const elements = Elements(map);
    int32_t i = SlotOf(key, map->hashMod);
    while (elements[i].key != kFreeKey && elements[i].key != key)
        i = (i + 1) & map->hashMod;
    if (elements[i].key != key)
        ++map->numElements;
    elements[i] = MapElement{key, value};
}

void GrowMap(HavokMap* map)
{
    MapElement* const old = Elements(map);
    const int32_t oldCount = map->hashMod + 1;
    const int32_t count = std::max(8, oldCount * 2);
    auto* const elements =
        static_cast<MapElement*>(physics::Allocate(static_cast<std::size_t>(count) * sizeof(MapElement)));
    std::fill_n(elements, count, MapElement{kFreeKey, 0});
    map->elements = elements;
    map->numElements = 0;
    map->hashMod = count - 1;
    for (int32_t i = 0; i < oldCount; ++i)
    {
        if (old[i].key != kFreeKey)
            PutInMap(map, old[i].key, old[i].value);
    }
    if (old)
        physics::Free(old);
}

struct ArrayLayout
{
    void* data;
    int32_t size;
    int32_t capacityAndFlags;
};

void SetCapacity(ArrayLayout* array, int32_t capacity, int32_t elementSize)
{
    void* const data = physics::Allocate(static_cast<std::size_t>(capacity) * static_cast<std::size_t>(elementSize));
    std::memcpy(data, array->data, static_cast<std::size_t>(array->size) * static_cast<std::size_t>(elementSize));
    if (array->capacityAndFlags >= 0 && array->data)
        physics::Free(array->data);
    array->data = data;
    array->capacityAndFlags = (array->capacityAndFlags & kHavokArrayLocked) | capacity;
}
} // namespace

class HavokMemory
{
};

thread_local HavokThreadMemory* t_havokThreadMemory;
HavokMemory* g_sharedHavokMemory;
HavokError* g_havokError = &g_errorReporter;

void* physics::Allocate(std::size_t size)
{
    // Not from g_havokBlockPool, which goes with its level: an asset's shapes are small objects of their own here,
    // and the asset may stay loaded after it.
    return Mem_AllocAligned(static_cast<uint32_t>(std::max<std::size_t>(size, 1)), kAlignment);
}

void physics::Free(void* block)
{
    if (block)
        Mem_Free(block);
}

// 0x82920960
void hkMemory_replaceInstance(HavokMemory* memory)
{
    g_sharedHavokMemory = memory;
}

HavokMemory* HavokMemory_New()
{
    return new HavokMemory;
}

void HavokMemory_Delete(HavokMemory* memory)
{
    delete memory;
}

// The Xbox hands its pools' free pages back; here there are none.
void HavokMemory_FreeUnusedPages(HavokMemory*) {}

HavokThreadMemory* hkThreadMemory_New(HavokMemory* memory, int32_t)
{
    return new ThreadMemory(memory);
}

// 0x82922790
void hkBaseSystem_init(HavokMemory* memory, HavokThreadMemory* threadMemory, HavokErrorReport errorReport,
                       void* errorObject)
{
    g_errorReporter.m_report = errorReport;
    g_errorReporter.m_object = errorObject;
    hkMemory_replaceInstance(memory);
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory;
    JPH::RegisterTypes();
    hkBaseSystem_initThread(threadMemory);
}

// 0x829228C8
void hkBaseSystem_quit()
{
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    hkBaseSystem_quitThread();
    g_sharedHavokMemory = nullptr;
}

// 0x82922418
void hkBaseSystem_initThread(HavokThreadMemory* threadMemory)
{
    t_havokThreadMemory = threadMemory;
}

// 0x82922440
void hkBaseSystem_quitThread()
{
    t_havokThreadMemory = nullptr;
}

// 0x8291B4B0. Objects are asked for by their Xbox sizes, which the port's 8-byte pointers outgrow.
void* hkThreadMemory_allocateChunk(HavokThreadMemory*, int32_t size, int32_t cls)
{
    const auto bytes = static_cast<std::size_t>(size);
    return physics::Allocate(cls == kArrayMemoryClass ? bytes : bytes * 2 + 64);
}

// 0x8291B530
void hkThreadMemory_deallocateChunk(HavokThreadMemory*, void* p, int32_t, int32_t)
{
    physics::Free(p);
}

// 0x8291B6E0
void* hkThreadMemory_allocateStack(HavokThreadMemory*, int32_t size, int32_t)
{
    return physics::Allocate(static_cast<std::size_t>(size));
}

// 0x8291B738
void hkThreadMemory_deallocateStack(HavokThreadMemory*, void* stack)
{
    physics::Free(stack);
}

void* HavokThreadMemory_PushStack(HavokThreadMemory* memory, int32_t size)
{
    return static_cast<ThreadMemory*>(memory)->Push(size);
}

void HavokThreadMemory_PopStack(HavokThreadMemory* memory, void* p)
{
    static_cast<ThreadMemory*>(memory)->Pop(p);
}

// 0x829673D8
void hkReferencedObject_addReference(void* object)
{
    auto* const own = static_cast<HavokReferencedObject*>(object);
    if (own->memSizeAndFlags)
        ++own->referenceCount;
}

// 0x829673F8
void hkReferencedObject_removeReference(void* object)
{
    HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(object));
}

// 0x8291B878
void hkArrayUtil__reserve(void* array, int32_t capacity, int32_t elementSize)
{
    SetCapacity(static_cast<ArrayLayout*>(array), capacity, elementSize);
}

// 0x8291B900
void hkArrayUtil__reserveMore(void* array, int32_t elementSize)
{
    auto* const own = static_cast<ArrayLayout*>(array);
    SetCapacity(own, own->size ? own->size * 2 : 1, elementSize);
}

// 0x8291C048
void hkMap_ctor(HavokMap* map)
{
    map->elements = nullptr;
    map->numElements = 0;
    map->hashMod = -1;
}

// 0x8291C0C8
void hkMap_dtor(HavokMap* map)
{
    physics::Free(map->elements);
    hkMap_ctor(map);
}

// 0x8291C100
int32_t hkMap_findKey(HavokMap* map, uintptr_t key)
{
    if (map->numElements > 0)
    {
        const MapElement* const elements = Elements(map);
        for (int32_t i = SlotOf(key, map->hashMod); elements[i].key != kFreeKey; i = (i + 1) & map->hashMod)
        {
            if (elements[i].key == key)
                return i;
        }
    }
    return map->hashMod + 1;
}

// 0x8291C158
int32_t hkMap_getWithDefault(HavokMap* map, uintptr_t key, intptr_t def)
{
    const int32_t it = hkMap_findKey(map, key);
    return static_cast<int32_t>(it <= map->hashMod ? Elements(map)[it].value : def);
}

// 0x821EEC60
void hkMap_insert(HavokMap* map, uintptr_t key, intptr_t value)
{
    if (2 * map->numElements > map->hashMod)
        GrowMap(map);
    PutInMap(map, key, value);
}

// 0x8291C240. The run of elements after the slot is put in again, so none is lost behind the gap.
void hkMap_removeAt(HavokMap* map, int32_t it)
{
    MapElement* const elements = Elements(map);
    elements[it].key = kFreeKey;
    --map->numElements;
    for (int32_t i = (it + 1) & map->hashMod; elements[i].key != kFreeKey; i = (i + 1) & map->hashMod)
    {
        const MapElement moved = elements[i];
        elements[i].key = kFreeKey;
        --map->numElements;
        PutInMap(map, moved.key, moved.value);
    }
}

bool HavokMap_Slot(const HavokMap* map, int32_t index, uintptr_t* key, intptr_t* value)
{
    const MapElement& element = Elements(map)[index];
    if (element.key == kFreeKey)
        return false;
    *key = element.key;
    *value = element.value;
    return true;
}
