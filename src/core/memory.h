#pragma once

#include <cstddef>
#include <cstdint>

#include "core/recursive_lock.h"
#include "core/thread_registry.h"

namespace platform
{
struct Heap;
}

constexpr int kHeapCount = 5;
constexpr int kDefaultHeapIndex = 3;
// Each block ends in a 4-byte tag: this magic, then the index of the heap it came from.
constexpr uint16_t kBlockTagMagic = 0x9876;

struct MemoryHeap
{
    char name[32];
    uint32_t index;
    platform::Heap* heap;
    uint32_t alignment;
    uint32_t bytesAllocated;
    uint32_t allocationCount;
    uint32_t id;
};

struct MemorySystem
{
    uint32_t initialized;
    RecursiveLock lock;
    MemoryHeap heaps[kHeapCount];
};

extern MemorySystem g_memory;                         // 0x82DF1D28
extern int32_t g_threadHeapIndex[kThreadSlotCount];   // 0x82E0AE70
extern uint32_t g_memAllocCalls;                      // 0x82E198CC
extern uint8_t g_keepAliveOnAlloc;

void Memory_Init();                                    // 0x8220F1F0
void* Mem_Alloc(uint32_t size);                        // 0x82332A08
void* Mem_AllocAligned(uint32_t size, uint32_t alignment); // 0x82332B20
void* Mem_AllocZeroed(uint32_t size);                  // 0x8220F520
void Mem_Free(void* block);                            // 0x82332C30
void Mem_FreeIfNotNull(void* block);                   // 0x82333850
uint32_t Mem_BlockSize(void* block, int32_t attributes); // 0x823337D0, attributes below 0 are for physical blocks
void* Mem_DefaultAlloc(uint32_t size);                  // 0x82333848
void Mem_DefaultFree(void* block);                          // 0x823D4E08
void* Mem_Realloc(void* block, uint32_t size);         // 0x82332D38
int32_t Mem_FindHeapOfBlock(const void* block);        // 0x8220F0B0
void* XMem_AllocPhysical(uint32_t size, uint32_t alignment, uint32_t protect); // 0x82333708
uint32_t RoundUpToPowerOfTwo(uint32_t value);          // 0x821B79A0
