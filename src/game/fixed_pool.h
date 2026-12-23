#pragma once

#include <cstdint>

// A block of a ChunkedArena; 32 bytes of header on the Xbox, the storage follows it.
struct ArenaChunk
{
    ArenaChunk* previous; // 0x00, the chunk added before this one
    ArenaChunk* next;     // 0x04, the chunk added after it
    int32_t size;         // 0x08, the storage size
    uint8_t* start;       // 0x0C
    uint8_t* cur;         // 0x10, the first free byte
};

// Bump allocation from a list of chunks. The arena is its own first chunk, whose storage comes on first use.
struct ChunkedArena
{
    ArenaChunk first;
    uint8_t unk14[0xC];
    ArenaChunk* newestChunk; // 0x20, the newest chunk; the search for room starts there
    int32_t chunkSize;       // 0x24, the storage size of a new chunk
    int32_t zeroesChunks;    // 0x28, chunks are allocated zeroed, and allocations aren't cleared
};

// Fixed-size blocks: freed blocks are reused first, new ones come from the arena. 60 bytes on the Xbox.
struct FixedPool
{
    int32_t elementSize;
    int32_t freeCount; // 0x04, the free block count
    ChunkedArena arena;   // 0x08
    uint8_t** newestFree; // 0x34, the newest free block's link
    uint8_t** oldestFree; // 0x38, the oldest one's
};

// The Xbox keeps a free block's link at +4, after its in-use word; a native pointer needs the next 8 bytes.
constexpr uint32_t kFixedPoolLinkOffset = sizeof(void*);

void FixedBuffer_Init(ChunkedArena* arena, int32_t size);                                  // 0x821B4748
void* ChunkedArena_Alloc(ChunkedArena* arena, int32_t size, bool clear, int32_t alignment); // 0x822EDA58
ArenaChunk* ChunkedArena_AddChunk(ChunkedArena* arena, int32_t size);                     // 0x822EDB80
void* FixedPool_Alloc(FixedPool* pool);                                                   // 0x82261EB0
void FixedPool_Free(FixedPool* pool, void* block); // the free inlined in ScriptHandles_Remove
void FixedPool_Init(FixedPool* pool, int32_t elementSize, int32_t count);                 // 0x821B46F0

// Where a walk over a pool's blocks is: the chunk, and the block in it.
struct ArenaCursor
{
    ArenaChunk* chunk; // 0x00
    uint8_t* element;  // 0x04
};
uint8_t* Common_util_822EDC18(const FixedPool* pool, ArenaCursor* cursor); // 0x822EDC18
void Common_util_822732D8(ChunkedArena* arena);                            // 0x822732D8
