#include "core/allocator.h"

#include "core/memory.h"
#include "platform/platform.h"

namespace
{
// 0x82DF1E70: spans the 0x19000 bytes up to the next global (0x82E0AE70).
constexpr size_t kScratchBufferSize = 0x19000;
alignas(16) uint8_t s_scratchBuffer[kScratchBufferSize];

HeapAllocator s_defaultHeapAllocator; // 0x82D9E574
}

uint8_t g_scratchBufferInUse; // 0x82E18507, set while the scratch buffer is handed out

IAllocator* g_animAllocator;
IAllocator* g_ioAllocator;
IAllocator* g_fileAllocator;
IAllocator* g_defaultAllocator = &s_defaultHeapAllocator;

// 0x82CFC698 makes it.
AudioAllocator g_audioAllocator;

// 0x82212210
void AllocInfo_Init(AllocInfo* info, const uint32_t* type)
{
    info->type = *type;
    info->physical = 0;
    info->physicalAddress = 0;
    info->unk0C = 0;
    info->unk10 = 0;
    info->alignment = 0;
    info->protect = 0;

    switch (*type)
    {
    case 2:
    case 3:
        info->alignment = 0;
        info->protect = *type == 2 ? 0x404 : 0x4;
        info->physicalAddress = -1;
        info->physical = 1;
        break;
    case 6:
        info->physical = 1;
        break;
    default:
        break;
    }
}

void* IAllocator::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void IAllocator::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82332E70
void* DefaultAllocator::Alloc(uint32_t size, const AllocInfo& info)
{
    return info.alignment ? Mem_AllocAligned(size, info.alignment) : Mem_Alloc(size);
}

// 0x8220D330
void* DefaultAllocator::AllocObject(uint32_t size, const AllocInfo& info)
{
    if (info.type == 1)
    {
        g_scratchBufferInUse = 1;
        return s_scratchBuffer;
    }
    return info.alignment ? Mem_AllocAligned(size, info.alignment) : Mem_Alloc(size);
}

// 0x82332980
void* DefaultAllocator::Realloc(void* block, uint32_t size)
{
    return Mem_Realloc(block, size);
}

// 0x82223670; the scratch buffer comes back with a type-5 request.
void DefaultAllocator::Free(void* block, const AllocInfo& info)
{
    if (info.type != 5)
    {
        Mem_Free(block);
        return;
    }
    g_scratchBufferInUse = 0;
}

// 0x82332E70
void* HeapAllocator::Alloc(uint32_t size, const AllocInfo& info)
{
    return info.alignment ? Mem_AllocAligned(size, info.alignment) : Mem_Alloc(size);
}

// 0x82332E70
void* HeapAllocator::AllocObject(uint32_t size, const AllocInfo& info)
{
    return info.alignment ? Mem_AllocAligned(size, info.alignment) : Mem_Alloc(size);
}

// 0x82332980
void* HeapAllocator::Realloc(void* block, uint32_t size)
{
    return Mem_Realloc(block, size);
}

// 0x8251B4D8
void HeapAllocator::Free(void* block, const AllocInfo&)
{
    Mem_Free(block);
}

// 0x826C96C0
void* FileAllocator::Alloc(uint32_t size, const AllocInfo& info)
{
    return Allocator_OrDefault(inner)->Alloc(size, info);
}

void* AudioAllocator::Alloc(uint32_t size, const AllocInfo& info)
{
    return Allocator_OrDefault(g_fileAllocator)->Alloc(size, info);
}

// 0x821BF8F8
void* AudioAllocator::AllocObject(uint32_t size, const AllocInfo& info)
{
    return Allocator_OrDefault(g_fileAllocator)->AllocObject(size, info);
}

// 0x826C96E8
void* AudioAllocator::Realloc(void* block, uint32_t size)
{
    return Allocator_OrDefault(g_fileAllocator)->Realloc(block, size);
}

// 0x821D6940
void AudioAllocator::Free(void* block, const AllocInfo& info)
{
    Allocator_OrDefault(g_fileAllocator)->Free(block, info);
}

// 0x8220D2A0
void* FileAllocator::AllocObject(uint32_t size, const AllocInfo& info)
{
    if (info.physical)
        return XMem_AllocPhysical(size, info.alignment, 4);

    // Plain file data always comes from heap 1.
    const int32_t slot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    const int32_t previousHeapIndex = g_threadHeapIndex[slot];
    g_threadHeapIndex[ThreadRegistry_GetSlot(platform::CurrentThreadId())] = 1;
    void* block = Mem_Alloc(size);
    g_threadHeapIndex[ThreadRegistry_GetSlot(platform::CurrentThreadId())] = previousHeapIndex;
    return block;
}

// 0x826B9BC8
void* FileAllocator::Realloc(void*, uint32_t)
{
    return nullptr;
}

// 0x82332990
void FileAllocator::Free(void* block, const AllocInfo& info)
{
    if (info.physical)
    {
        if (block)
            platform::PhysicalFree(block);
    }
    else if (block)
    {
        Mem_Free(block);
    }
}
