#pragma once

#include <cstddef>

// One thread-safe arena in the low range (low_address.h), so game memory fits the 32-bit pointers Caff data keeps.
namespace platform::low_heap
{
void* Alloc(size_t size, size_t alignment); // alignment is a power of two; blocks are at least 16-byte aligned
void* Realloc(void* block, size_t size);    // keeps 16-byte alignment only
bool Free(void* block);                     // false for null or a block from elsewhere
size_t Size(const void* block);             // the usable bytes; 0 for null or a block from elsewhere

// Called for every block just before it's freed, with the heap locked, so it can't use the heap. The block stays when it
// returns true, for the renderer to draw with, until FreeKept is called for it.
using FreeObserver = bool (*)(const void* block, size_t size);
void SetFreeObserver(FreeObserver observer);
void FreeKept(void* block);

// Called when a block doesn't fit, without the heap locked. When it returns true, the heap looks for room once more.
using FullHandler = bool (*)();
void SetFullHandler(FullHandler handler);
}
