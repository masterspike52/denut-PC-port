#pragma once

#include <cstdint>

// A block set aside for one texture section; the next ".texturegpu" allocation takes it.
struct TextureReservation
{
    uint32_t usesPools; // 0x00, nonzero to use the texture pools at all
    uint32_t unk04;
    void* block;
};

// The allocation context a Caff load passes to the section allocators.
struct BundleAllocContext
{
    uint8_t unk00[0x14];
    TextureReservation* textures; // 0x14
};

// A Caff held in memory, read through g_caffHost.
struct MemoryBundleSource
{
    uint32_t unk00;
    const uint8_t* data;
};

struct Caff;

extern uint8_t (*const g_bundleHeaderBlocks)[8]; // one ".header" block per thread slot

void ResourceSections_Register(); // 0x822999E0

void* BundleSections_AllocData(void* context, uint32_t size, uint32_t alignment);        // 0x82299770
void JobQueue_FreeBlock(void* context, void* block);                                    // 0x8251B4D8
void* BundleSections_ReallocData(void* context, void* block, uint32_t size);            // 0x82332980
void* BundleSections_AllocHeader(void* context, uint32_t size, uint32_t alignment);      // 0x822997C8
void* BundleSections_AllocGpu(void* context, uint32_t size, uint32_t alignment);         // 0x82299988
void BundleSections_FreeGpu(void* context, void* block);                                // 0x82299998
void* BundleSections_AllocTextureGpu(void* context, uint32_t size, uint32_t alignment);  // 0x82299800
void BundleSections_FreeTextureGpu(void* context, void* block);                         // 0x822998B0
uint32_t BundleSections_DescribeBundleError(uintptr_t source, const char* name);        // 0x822999A0
uint32_t MemoryBundleSource_Read(uintptr_t source, uint32_t offset, uint32_t size, void* dest); // 0x822999A8

Caff* BundleDatabase_LoadFromMemory(void** data, uint32_t* dataSize, uint32_t* gpuSize, void** unk3,
                                    bool freeData);                       // 0x82299AE8
void BundleDatabase_OnMemoryFileLoaded(Caff* caff, void* context, uint32_t errors); // 0x82299BC0
