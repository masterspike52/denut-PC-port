#pragma once

#include <cstddef>
#include <cstdint>

// The I/O library allocates from g_ioAllocator with AllocInfo type 0 and frees with type 4.
// The shipped build also inlines the allocations at many uses.
void* IoAlloc(uint32_t size);      // 0x826CF440, the allocator's AllocObject slot
void* IoAllocBlock(uint32_t size); // 0x826CF1B0, its Alloc slot, used for results and file requests
void IoFree(void* block);          // 0x8228FD40

// Base for I/O classes whose objects live in g_ioAllocator memory.
struct IoAllocated
{
    static void* operator new(size_t size) noexcept
    {
        return IoAlloc(static_cast<uint32_t>(size));
    }
    static void operator delete(void* block)
    {
        IoFree(block);
    }
};

// The same, for classes the game allocates through the Alloc slot.
struct IoBlockAllocated
{
    static void* operator new(size_t size) noexcept
    {
        return IoAllocBlock(static_cast<uint32_t>(size));
    }
    static void* operator new(size_t, void* memory) noexcept
    {
        return memory;
    }
    static void operator delete(void*, void*) noexcept
    {
    }
    static void operator delete(void* block)
    {
        IoFree(block);
    }
};
