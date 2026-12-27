#include "game/fixed_pool.h"

#include <cstring>

#include "core/memory.h"

namespace
{
uint8_t* AlignUp(uint8_t* at, int32_t alignment)
{
    if (alignment <= 1)
        return at;
    const uintptr_t mask = static_cast<uintptr_t>(alignment - 1);
    const uintptr_t address = reinterpret_cast<uintptr_t>(at);
    return at + (mask - ((mask + address) & mask));
}
} // namespace

// 0x821B4748. The arena is its own first chunk; with a size its storage is allocated now.
void FixedBuffer_Init(ChunkedArena* arena, int32_t size)
{
    std::memset(arena, 0, sizeof(ChunkedArena));
    arena->first.size = size;
    arena->first.previous = nullptr;
    arena->first.next = nullptr;
    if (size)
    {
        auto* const storage = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(size)));
        arena->chunkSize = size;
        arena->first.start = storage;
        arena->first.cur = storage;
    }
    else
    {
        arena->first.start = nullptr;
        arena->first.cur = nullptr;
        arena->chunkSize = 1;
    }
    arena->newestChunk = &arena->first;
    arena->zeroesChunks = 0;
}

// 0x822EDB80. Links a new chunk with room for size bytes after the newest one and makes it the newest.
ArenaChunk* ChunkedArena_AddChunk(ChunkedArena* arena, int32_t size)
{
    // The storage stays 16-byte aligned for blocks with vectors in them, as the Xbox's 32-byte header kept it.
    constexpr uint32_t kHeaderSize = (sizeof(ArenaChunk) + 15) & ~15u;
    const uint32_t bytes = kHeaderSize + static_cast<uint32_t>(size);
    auto* const chunk = static_cast<ArenaChunk*>(arena->zeroesChunks ? Mem_AllocZeroed(bytes) : Mem_Alloc(bytes));
    chunk->previous = nullptr;
    chunk->next = nullptr;
    ArenaChunk* const newest = arena->newestChunk;
    ArenaChunk* const after = newest->next;
    newest->next = chunk;
    chunk->previous = newest;
    chunk->next = after;
    if (after)
        after->previous = chunk;
    chunk->size = size;
    chunk->start = reinterpret_cast<uint8_t*>(chunk) + kHeaderSize;
    chunk->cur = chunk->start;
    arena->newestChunk = chunk;
    return chunk;
}

// 0x822EDA58. Takes room from the newest chunk that has it, or from a new chunk.
void* ChunkedArena_Alloc(ChunkedArena* arena, int32_t size, bool clear, int32_t alignment)
{
    if (!arena->first.start)
    {
        auto* const storage = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(arena->chunkSize)));
        arena->first.start = storage;
        arena->first.cur = storage;
        arena->first.size = arena->chunkSize;
    }

    ArenaChunk* chunk = nullptr;
    uint8_t* at = nullptr;
    for (ArenaChunk* candidate = arena->newestChunk; candidate; candidate = candidate->previous)
    {
        uint8_t* const aligned = AlignUp(candidate->cur, alignment);
        if (candidate->size - static_cast<int32_t>(aligned - candidate->start) >= size)
        {
            chunk = candidate;
            at = aligned;
            break;
        }
    }
    if (!chunk)
    {
        int32_t chunkSize = arena->chunkSize;
        if (chunkSize < 2 * alignment + size)
            chunkSize = 2 * alignment + size;
        chunk = ChunkedArena_AddChunk(arena, chunkSize);
        at = AlignUp(chunk->cur, alignment);
    }

    chunk->cur = at + size;
    if (clear && !arena->zeroesChunks)
        std::memset(at, 0, static_cast<size_t>(chunk->cur - at));
    return at;
}

// 0x82261EB0
void* FixedPool_Alloc(FixedPool* pool)
{
    uint8_t** const link = pool->newestFree;
    if (link == pool->oldestFree)
        pool->oldestFree = nullptr;
    if (!link)
        return ChunkedArena_Alloc(&pool->arena, pool->elementSize, true, 1);
    pool->newestFree = reinterpret_cast<uint8_t**>(*link);
    *link = nullptr;
    --pool->freeCount;
    return reinterpret_cast<uint8_t*>(link) - kFixedPoolLinkOffset;
}

// 0x821B46F0. Room for count blocks comes with the arena.
void FixedPool_Init(FixedPool* pool, int32_t elementSize, int32_t count)
{
    FixedBuffer_Init(&pool->arena, elementSize * count);
    pool->newestFree = nullptr;
    pool->oldestFree = nullptr;
    pool->elementSize = elementSize;
    pool->freeCount = 0;
}

// 0x822EDC18. Steps the cursor a block on, then on to the first block whose first word is set, moving through the
// chunks; null once they run out.
uint8_t* Common_util_822EDC18(const FixedPool* pool, ArenaCursor* cursor)
{
    const int32_t size = pool->elementSize;
    ArenaChunk* chunk = cursor->chunk;
    uint8_t* at = cursor->element + size;
    uint8_t* end = chunk->cur;
    for (;;)
    {
        if (at >= end)
        {
            chunk = chunk->next;
            cursor->chunk = chunk;
            if (!chunk || !chunk->start || chunk->start >= chunk->cur)
            {
                at = nullptr;
                break;
            }
            at = chunk->start;
            end = chunk->cur;
        }
        if (*reinterpret_cast<const uint32_t*>(at))
            break;
        at += size;
    }
    cursor->element = at;
    return at;
}

// 0x822732D8. Frees the chunks after the first and the first one's storage.
void Common_util_822732D8(ChunkedArena* arena)
{
    arena->first.cur = arena->first.start;
    for (ArenaChunk* chunk = arena->first.next; chunk;)
    {
        ArenaChunk* const next = chunk->next;
        if (chunk->previous)
            chunk->previous->next = chunk->next;
        if (chunk->next)
            chunk->next->previous = chunk->previous;
        chunk->previous = nullptr;
        chunk->next = nullptr;
        Mem_Free(chunk);
        chunk = next;
    }
    arena->newestChunk = &arena->first;
    if (arena->first.start)
        Mem_Free(arena->first.start);
    arena->first.start = nullptr;
    arena->first.cur = nullptr;
    arena->first.size = 0;
}

void FixedPool_Free(FixedPool* pool, void* block)
{
    auto** const link = reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(block) + kFixedPoolLinkOffset);
    ++pool->freeCount;
    if (!pool->oldestFree)
        pool->oldestFree = link;
    *link = reinterpret_cast<uint8_t*>(pool->newestFree);
    pool->newestFree = link;
}
