#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>

// XMemAlloc/XMemFree attribute bits, as the game reads them.
constexpr uint32_t kXMemPhysical = 0x80000000;
constexpr uint32_t kXMemZero = 0x40000000;

// One block of the pool; 12 bytes on the Xbox.
struct PhysicalBlockEntry
{
    PhysicalBlockEntry* next;
    uint8_t inUse;
    uint8_t* data;
};

// vtable 0x82115480; 2456 bytes on the Xbox. 200 physical blocks of 8320 bytes that XMemAlloc hands out.
class PhysicalBlockPool
{
public:
    static constexpr uint32_t kBlockSize = 8320;
    static constexpr uint32_t kBlockCount = 200;

    PhysicalBlockPool();           // 0x82332E88
    virtual ~PhysicalBlockPool();  // 0x82332F48

    // noexcept so a null Mem_Alloc result skips the constructor, as Memory_Init checks.
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    std::mutex lock;              // +0x04, a critical section on the Xbox
    uint8_t* base = nullptr;      // +0x20
    uint8_t* end = nullptr;       // +0x24
    uint32_t size = 0;            // +0x28
    PhysicalBlockEntry entries[kBlockCount]; // +0x2C
    PhysicalBlockEntry* freeList = nullptr;  // +0x98C
    uint32_t allocCount = 0;      // +0x990
    uint32_t freeCount = 0;       // +0x994
};

// Set only around D3DTexture_CreateFromImage's and D3DTexture_LoadImage's work, to ReservedRegion_AllocLarge and ReservedRegion_Free.
// Either returns false to pass the request on to the normal path.
using XMemAllocHook = bool (*)(void** out, uint32_t size, uint32_t alignment, bool physical, uint32_t protect);
using XMemFreeHook = bool (*)(void* block);

extern PhysicalBlockPool* g_physicalBlockPool; // made by Memory_Init
extern XMemAllocHook g_xmemAllocHook;
extern XMemFreeHook g_xmemFreeHook;

uint32_t XMem_PhysicalAlignment(uint32_t attributes); // 0x82333860
void* XMemAlloc(uint32_t size, uint32_t attributes);  // 0x822346A8
void XMemFree(void* block, uint32_t attributes);      // 0x822089F0
