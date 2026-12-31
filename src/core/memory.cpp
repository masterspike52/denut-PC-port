#include "core/memory.h"

#include <cstring>

#include "core/texture_pools.h"
#include "core/xmem.h"
#include "game/loading_screen.h"
#include "platform/platform.h"

MemorySystem g_memory;
int32_t g_threadHeapIndex[kThreadSlotCount];
uint32_t g_memAllocCalls;
uint8_t g_keepAliveOnAlloc; // 0x82E198D0

namespace
{
struct HeapConfig
{
    uint32_t index;
    uint32_t initialSize;
};

// 0x82106F34; the entry with index 0 ends the list.
constexpr HeapConfig kHeapConfigs[] = {
    {1, 0x200000},
    {2, 0x200000},
    {3, 0xA00000},
    {0, 0},
};

// Inlined everywhere a heap is looked up: a record with no heap handle counts as missing.
MemoryHeap* HeapByIndex(int32_t index)
{
    if (index < 0 || index >= kHeapCount || !g_memory.heaps[index].heap)
        return nullptr;
    return &g_memory.heaps[index];
}

void WriteBlockTag(const MemoryHeap* heap, void* block)
{
    uint8_t* tag = static_cast<uint8_t*>(block) + platform::HeapSize(heap->heap, block) - 4;
    const uint16_t magic = kBlockTagMagic;
    std::memcpy(tag, &magic, sizeof(magic));
    tag[2] = static_cast<uint8_t>(heap->index);
}

uint32_t CurrentThreadTag()
{
    return platform::CurrentThreadId() + 1;
}

int32_t CurrentThreadSlot()
{
    return ThreadRegistry_GetSlot(platform::CurrentThreadId());
}

void KeepLoadingScreenAliveOnMainThread()
{
    if (g_keepAliveOnAlloc && CurrentThreadSlot() == 0)
        LoadingScreen_KeepAlive();
}
}

// 0x8220F1F0
void Memory_Init()
{
    ThreadRegistry_Init();

    // The shipped build gives every heap an empty name.
    uint32_t id = 1;
    for (const HeapConfig& config : kHeapConfigs)
    {
        if (config.initialSize)
        {
            MemoryHeap& heap = g_memory.heaps[config.index];
            heap = {};
            heap.heap = platform::CreateHeap(config.initialSize);
            heap.index = config.index;
            heap.alignment = 8;
            heap.id = id;
        }
        ++id;
        if (!config.index)
            break;
    }

    for (int32_t& heapIndex : g_threadHeapIndex)
        heapIndex = kDefaultHeapIndex;

    RecursiveLock_Reset(&g_memory.lock);
    g_memory.initialized = 1;

    // The Xbox allocates the pool before resetting the texture pool lock and constructs it after.
    RecursiveLock_Reset(&g_texturePoolLock);
    g_physicalBlockPool = new PhysicalBlockPool;
}

// 0x82332A08
void* Mem_Alloc(uint32_t size)
{
    if (!g_memory.initialized)
        Memory_Init();
    KeepLoadingScreenAliveOnMainThread();

    RecursiveLock_Enter(&g_memory.lock, 1, CurrentThreadTag());
    ++g_memAllocCalls;

    MemoryHeap* heap = HeapByIndex(g_threadHeapIndex[CurrentThreadSlot()]);
    void* block = platform::HeapAlloc(heap->heap, size + 4);
    if (block)
    {
        WriteBlockTag(heap, block);
        heap->bytesAllocated += size;
        ++heap->allocationCount;
    }

    RecursiveLock_Leave(&g_memory.lock);
    return block;
}

// 0x82332B20
void* Mem_AllocAligned(uint32_t size, uint32_t alignment)
{
    if (!g_memory.initialized)
        Memory_Init();

    RecursiveLock_Enter(&g_memory.lock, 1, CurrentThreadTag());

    // The heap only records the alignment (capped at 16); every block is 16-byte aligned anyway.
    MemoryHeap* heap = HeapByIndex(g_threadHeapIndex[CurrentThreadSlot()]);
    const uint32_t previousAlignment = heap->alignment;
    heap->alignment = alignment > 16 ? 16 : alignment;

    void* block = platform::HeapAlloc(heap->heap, size + 4);
    if (block)
    {
        WriteBlockTag(heap, block);
        heap->bytesAllocated += size;
        ++heap->allocationCount;
    }

    heap->alignment = previousAlignment > 16 ? 16 : previousAlignment;

    RecursiveLock_Leave(&g_memory.lock);
    return block;
}

// 0x8220F520
void* Mem_AllocZeroed(uint32_t size)
{
    void* block = Mem_Alloc(size);
    if (block)
        std::memset(block, 0, size);
    return block;
}

// 0x82332C30
void Mem_Free(void* block)
{
    KeepLoadingScreenAliveOnMainThread();

    RecursiveLock_Enter(&g_memory.lock, 1, CurrentThreadTag());

    // The block's own heap becomes this thread's heap until the free is done.
    const int32_t heapIndex = Mem_FindHeapOfBlock(block);
    MemoryHeap* heap = HeapByIndex(heapIndex);
    const int32_t slot = CurrentThreadSlot();
    const int32_t previousHeapIndex = g_threadHeapIndex[slot];
    g_threadHeapIndex[slot] = heapIndex;

    const size_t blockSize = platform::HeapSize(heap->heap, block);
    if (platform::HeapFree(heap->heap, block))
    {
        heap->bytesAllocated -= static_cast<uint32_t>(blockSize - 4);
        --heap->allocationCount;
    }

    g_threadHeapIndex[CurrentThreadSlot()] = previousHeapIndex;

    RecursiveLock_Leave(&g_memory.lock);
}

// 0x82333848. Mem_Alloc with its second argument 0, for code that keeps an allocator pointer.
void* Mem_DefaultAlloc(uint32_t size)
{
    return Mem_Alloc(size);
}

// 0x82333850
void Mem_FreeIfNotNull(void* block)
{
    if (block)
        Mem_Free(block);
}

// 0x823337D0. The size a block was asked with; the Xbox also takes physical blocks, for attributes below 0.
uint32_t Mem_BlockSize(void* block, int32_t attributes)
{
    if (attributes < 0)
        return static_cast<uint32_t>(platform::PhysicalSize(block));
    const MemoryHeap* const heap = HeapByIndex(Mem_FindHeapOfBlock(block));
    return static_cast<uint32_t>(platform::HeapSize(heap->heap, block) - 4);
}

// 0x823D4E08
void Mem_DefaultFree(void* block)
{
    Mem_Free(block);
}

// 0x82332D38
void* Mem_Realloc(void* block, uint32_t size)
{
    if (!block)
        return Mem_Alloc(size);

    RecursiveLock_Enter(&g_memory.lock, 1, CurrentThreadTag());

    const int32_t heapIndex = Mem_FindHeapOfBlock(block);
    MemoryHeap* heap = HeapByIndex(heapIndex);
    const int32_t slot = CurrentThreadSlot();
    const int32_t previousHeapIndex = g_threadHeapIndex[slot];
    g_threadHeapIndex[slot] = heapIndex;

    const size_t oldSize = platform::HeapSize(heap->heap, block) - 4;
    void* newBlock = platform::HeapRealloc(heap->heap, block, size + 4);
    if (newBlock)
    {
        WriteBlockTag(heap, newBlock);
        const size_t newSize = platform::HeapSize(heap->heap, newBlock) - 4;
        heap->bytesAllocated = static_cast<uint32_t>(heap->bytesAllocated - oldSize + newSize);
    }

    g_threadHeapIndex[CurrentThreadSlot()] = previousHeapIndex;

    RecursiveLock_Leave(&g_memory.lock);
    return newBlock;
}

// 0x82333708
void* XMem_AllocPhysical(uint32_t size, uint32_t alignment, uint32_t protect)
{
    return platform::PhysicalAlloc(size, RoundUpToPowerOfTwo(alignment), protect);
}

// 0x821B79A0
uint32_t RoundUpToPowerOfTwo(uint32_t value)
{
    if (!value)
        return 1;

    uint32_t v = value - 1;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1;
}

// 0x8220F0B0
int32_t Mem_FindHeapOfBlock(const void* block)
{
    for (int32_t i = 0; i < kHeapCount; ++i)
    {
        const MemoryHeap& heap = g_memory.heaps[i];
        if (!heap.heap)
            continue;

        const size_t size = platform::HeapSize(heap.heap, block);
        const uint8_t tagIndex = size == static_cast<size_t>(-1) ? 0xFF : static_cast<const uint8_t*>(block)[size - 2];
        if (tagIndex == heap.index)
            return i;
    }
    return -1;
}
