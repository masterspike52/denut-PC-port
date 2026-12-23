#include "core/xmem.h"

#include <cstring>

#include "core/memory.h"
#include "platform/platform.h"

PhysicalBlockPool* g_physicalBlockPool; // 0x82E19904
XMemAllocHook g_xmemAllocHook;          // 0x82E19908
XMemFreeHook g_xmemFreeHook;            // 0x82E1990C

namespace
{
constexpr uint32_t kPageSize = 0x1000;       // XPhysicalAlloc's alignment 0
constexpr uint32_t kProtectReadWrite = 4;    // PAGE_READWRITE
constexpr uint32_t kPoolAllocatorA = 130;
constexpr uint32_t kPoolAllocatorB = 132;

// Bits 24-27 of the attributes, for allocations that aren't physical.
uint32_t VirtualAlignment(uint32_t attributes)
{
    switch ((attributes >> 24) & 0xF)
    {
    case 0:
        return 1;
    case 2:
        return 8;
    case 4:
        return 16;
    default:
        return 4;
    }
}

// Bits 28-29 of the attributes: read-write, plus 64 KB pages and write-combining, no caching, nothing, or write-combining.
uint32_t PhysicalProtect(uint32_t attributes)
{
    constexpr uint32_t kProtects[4] = {0x20000404, 0x204, 0x4, 0x404};
    return kProtects[(attributes >> 28) & 3];
}

bool OnMainThread()
{
    return ThreadRegistry_GetSlot(platform::CurrentThreadId()) == 0;
}

// Inlined into XMemAlloc; null when every block is in use.
void* TakeBlock(PhysicalBlockPool* pool)
{
    std::lock_guard<std::mutex> guard(pool->lock);
    PhysicalBlockEntry* entry = pool->freeList;
    if (!entry)
        return nullptr;
    pool->freeList = entry->next;
    entry->inUse = 1;
    ++pool->allocCount;
    return entry->data;
}

// Inlined into XMemFree.
void GiveBackBlock(PhysicalBlockPool* pool, void* block)
{
    std::lock_guard<std::mutex> guard(pool->lock);
    const auto offset = static_cast<uint32_t>(static_cast<uint8_t*>(block) - pool->base);
    PhysicalBlockEntry& entry = pool->entries[offset / PhysicalBlockPool::kBlockSize];
    entry.inUse = 0;
    entry.next = pool->freeList;
    pool->freeList = &entry;
    ++pool->freeCount;
}

bool InPool(const PhysicalBlockPool* pool, const void* block)
{
    const auto* address = static_cast<const uint8_t*>(block);
    return address >= pool->base && address < pool->end;
}
} // namespace

// 0x82332E88. Every block starts on the free list, the last one at its head.
PhysicalBlockPool::PhysicalBlockPool()
{
    size = kBlockSize * kBlockCount;
    base = static_cast<uint8_t*>(platform::PhysicalAlloc(size, kPageSize, kProtectReadWrite));
    end = base + size;
    for (uint32_t i = 0; i < kBlockCount; ++i)
    {
        PhysicalBlockEntry& entry = entries[i];
        entry.inUse = 0;
        entry.data = base + i * kBlockSize;
        entry.next = freeList;
        freeList = &entry;
    }
}

// 0x82332F48. The Xbox frees entry 0's block, which is base, and leaves the critical section as it is.
PhysicalBlockPool::~PhysicalBlockPool()
{
    platform::PhysicalFree(base);
}

void* PhysicalBlockPool::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void PhysicalBlockPool::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82333860. Bits 24-27 of the attributes: 4 bytes below 3, else 1 << the value.
uint32_t XMem_PhysicalAlignment(uint32_t attributes)
{
    const uint32_t shift = (attributes >> 24) & 0xF;
    return shift < 3 ? 4 : 1u << shift;
}

// 0x822346A8. The game's override of the system allocator; allocator ids are bits 16-23 of the attributes.
void* XMemAlloc(uint32_t size, uint32_t attributes)
{
    const bool physical = (attributes & kXMemPhysical) != 0;
    const bool zero = (attributes & kXMemZero) != 0;

    if (g_xmemAllocHook && OnMainThread())
    {
        void* block = nullptr;
        const uint32_t alignment = physical ? XMem_PhysicalAlignment(attributes) : VirtualAlignment(attributes);
        if (g_xmemAllocHook(&block, size, alignment, physical, physical ? PhysicalProtect(attributes) : 0))
            return block;
    }

    // The Xbox clears a failed allocation without checking it.
    void* block = nullptr;
    const uint32_t allocator = (attributes >> 16) & 0xFF;
    if ((allocator == kPoolAllocatorA || allocator == kPoolAllocatorB) && size == PhysicalBlockPool::kBlockSize &&
        physical)
    {
        block = TakeBlock(g_physicalBlockPool);
        if (block && zero)
            std::memset(block, 0, PhysicalBlockPool::kBlockSize);
    }

    if (!block)
    {
        if (physical)
            block = XMem_AllocPhysical(size, XMem_PhysicalAlignment(attributes), PhysicalProtect(attributes));
        else
            block = Mem_AllocAligned(size, VirtualAlignment(attributes));
        if (block && zero)
            std::memset(block, 0, size);
    }
    return block;
}

// 0x822089F0
void XMemFree(void* block, uint32_t attributes)
{
    if (g_xmemAllocHook && OnMainThread() && g_xmemFreeHook(block))
        return;
    if (!block)
        return;

    if (InPool(g_physicalBlockPool, block))
        GiveBackBlock(g_physicalBlockPool, block);
    else if (attributes & kXMemPhysical)
        platform::PhysicalFree(block);
    else
        Mem_Free(block);
}
