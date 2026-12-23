#include "core/io/io_alloc.h"

#include "core/allocator.h"

// 0x826CF440
void* IoAlloc(uint32_t size)
{
    const uint32_t type = 0;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    return Allocator_OrDefault(g_ioAllocator)->AllocObject(size, info);
}

// 0x826CF1B0
void* IoAllocBlock(uint32_t size)
{
    const uint32_t type = 0;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    return Allocator_OrDefault(g_ioAllocator)->Alloc(size, info);
}

// 0x8228FD40
void IoFree(void* block)
{
    const uint32_t type = 4;
    AllocInfo info;
    AllocInfo_Init(&info, &type);
    Allocator_OrDefault(g_ioAllocator)->Free(block, info);
}
