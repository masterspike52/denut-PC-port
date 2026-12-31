#include "game/resource_sections.h"

#include <cstring>

#include "core/caff.h"
#include "core/io/async_file_system.h"
#include "core/memory.h"
#include "core/texture_pools.h"
#include "core/thread_registry.h"
#include "platform/platform.h"

namespace
{
constexpr uint32_t kPhysicalProtect = 0x404; // PAGE_READWRITE | PAGE_WRITECOMBINE

// The Xbox keeps these in .bss; the port zeroes a low-heap block, as the exe image is outside the low range.
uint8_t (*AllocHeaderBlocks())[8]
{
    void* const blocks = platform::PhysicalAlloc(kThreadSlotCount * 8, 16, 0);
    std::memset(blocks, 0, kThreadSlotCount * 8);
    return static_cast<uint8_t (*)[8]>(blocks);
}

// 0x824E3AD0, shared by many tables.
void DoNothing(void*, void*)
{
}

// ".header" registers BundleSections_AllocHeader as its shrink too.
void* ShrinkHeader(void* context, void*, uint32_t size)
{
    return BundleSections_AllocHeader(context, size, 0);
}

// 0x826B9BC8, shared by many tables.
uint32_t ReturnZero(uintptr_t)
{
    return 0;
}

bool InTexturePool(const TexturePool* pool, const void* block)
{
    const auto* address = static_cast<const uint8_t*>(block);
    return address >= pool->base && address < pool->base + pool->size;
}

// The 320 zeroed bytes a memory load passes as both the read source and the allocation context.
union MemoryLoadContext
{
    uint8_t bytes[320];
    MemoryBundleSource source;
    BundleAllocContext alloc;
};
} // namespace

uint8_t (*const g_bundleHeaderBlocks)[8] = AllocHeaderBlocks(); // 0x82DE9340

// 0x82DE9418. Each thread slot's last memory-load errors; nothing reads them.
uint32_t g_memoryLoadErrors[kThreadSlotCount][2];

// 0x822999E0
void ResourceSections_Register()
{
    Bundle_RegisterSectionType(".data", BundleSections_AllocData, JobQueue_FreeBlock, BundleSections_ReallocData);
    Bundle_RegisterSectionType(".header", BundleSections_AllocHeader, DoNothing, ShrinkHeader);
    Bundle_RegisterSectionType(".gpu", BundleSections_AllocGpu, BundleSections_FreeGpu, nullptr);
    Bundle_RegisterSectionType(".texturegpu", BundleSections_AllocTextureGpu, BundleSections_FreeTextureGpu, nullptr);
    Bundle_RegisterSectionType(".stream", BundleSections_AllocData, JobQueue_FreeBlock, nullptr);
    Bundle_RegisterSectionType(".gpucached", BundleSections_AllocGpu, BundleSections_FreeGpu, nullptr);
    Bundle_SetHostCallbacks(BundleSections_DescribeBundleError, MemoryBundleSource_Read, nullptr, ReturnZero,
                            nullptr);
}

// 0x82299770. Past 16 bytes it only pads the size; the heap's blocks are 16-byte aligned.
void* BundleSections_AllocData(void*, uint32_t size, uint32_t alignment)
{
    if (alignment > 16)
        return Mem_AllocAligned(size + alignment - 16, 16);
    if (!alignment)
        return Mem_Alloc(size);
    return Mem_AllocAligned(size, alignment);
}

// 0x8251B4D8
void JobQueue_FreeBlock(void*, void* block)
{
    Mem_Free(block);
}

// 0x82332980
void* BundleSections_ReallocData(void*, void* block, uint32_t size)
{
    return Mem_Realloc(block, size);
}

// 0x822997C8. Every thread slot has one 8-byte header block, whatever the size asked.
void* BundleSections_AllocHeader(void*, uint32_t, uint32_t)
{
    return g_bundleHeaderBlocks[ThreadRegistry_GetSlot(platform::CurrentThreadId())];
}

// 0x82299988
void* BundleSections_AllocGpu(void*, uint32_t size, uint32_t alignment)
{
    return XMem_AllocPhysical(size, alignment, kPhysicalProtect);
}

// 0x82299998
void BundleSections_FreeGpu(void*, void* block)
{
    platform::PhysicalFree(block);
}

// 0x82299800. Small textures come from the texture pools when the load reserved them.
void* BundleSections_AllocTextureGpu(void* context, uint32_t size, uint32_t alignment)
{
    TextureReservation* reservation = static_cast<BundleAllocContext*>(context)->textures;
    if (!reservation || !reservation->usesPools)
        return XMem_AllocPhysical(size, alignment, kPhysicalProtect);

    uint32_t limit;
    {
        ScopedRecursiveLock lock(&g_texturePoolLock);
        limit = 4096u << (TexturePools_Get(false)->levelCount - 1);
    }
    if (size > limit)
        return XMem_AllocPhysical(size, alignment, kPhysicalProtect);

    if (void* block = reservation->block)
    {
        reservation->block = nullptr;
        return block;
    }
    return TexturePools_Alloc(size, false);
}

// 0x822998B0
void BundleSections_FreeTextureGpu(void*, void* block)
{
    bool pooled;
    {
        ScopedRecursiveLock lock(&g_texturePoolLock);
        pooled = InTexturePool(TexturePools_Get(false), block) || InTexturePool(TexturePools_Get(true), block);
    }
    if (pooled)
        TexturePools_Free(block);
    else
        platform::PhysicalFree(block);
}

// 0x822999A0. The host's open callback; it opens nothing and returns 0.
uint32_t BundleSections_DescribeBundleError(uintptr_t, const char*)
{
    return IoError_Report(0);
}

// 0x822999A8
uint32_t MemoryBundleSource_Read(uintptr_t source, uint32_t offset, uint32_t size, void* dest)
{
    const uint8_t* data = reinterpret_cast<const MemoryBundleSource*>(source)->data;
    if (data)
        std::memcpy(dest, data + offset, size);
    return 0;
}

// 0x82299AE8. Loads the Caff at *data, then points *data at its first .data symbol.
// A failed load returns null with the outputs zeroed; the Xbox carries on with the Caff the load freed.
Caff* BundleDatabase_LoadFromMemory(void** data, uint32_t* dataSize, uint32_t* gpuSize, void** unk3, bool freeData)
{
    const int32_t slot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    MemoryLoadContext context = {};
    context.source.data = static_cast<const uint8_t*>(*data);
    g_memoryLoadErrors[slot][0] = 0;
    Caff* caff = nullptr;
    const uint32_t errors = Caff_Load("memoryFile", BundleDatabase_OnMemoryFileLoaded, &context, &caff, 1);
    if (freeData)
    {
        Mem_Free(*data);
        *data = nullptr;
    }

    *unk3 = nullptr;
    if (errors)
    {
        *data = nullptr;
        *dataSize = 0;
        *gpuSize = 0;
        return nullptr;
    }
    Caff_SymbolAddress(caff, 1, data);
    *dataSize = Caff_SectionSize(caff, ".data");
    *gpuSize = Caff_SectionSize(caff, ".gpu");
    return caff;
}

// 0x82299BC0
void BundleDatabase_OnMemoryFileLoaded(Caff*, void*, uint32_t errors)
{
    g_memoryLoadErrors[ThreadRegistry_GetSlot(platform::CurrentThreadId())][0] = errors;
}
