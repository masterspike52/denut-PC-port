#include "core/async_load.h"

#include <atomic>
#include <cstring>

#include "core/array.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/zlib.h"
#include "game/fixed_pool.h"
#include "game/replay_recorder.h"

void* (*g_zlibAlloc)(uint32_t size); // 0x82E19AD0
void (*g_zlibFree)(void* block);     // 0x82E19AD4

namespace
{
constexpr uint32_t kHeaderSize = 8;
constexpr uint32_t kWorstCaseSlack = 0x10; // deflate's output room past the input size
constexpr int32_t kCompressionArenaSize = 569360;

CompressionArena* s_compressionArena; // 0x82E19ED0
uint8_t s_compressionArenaMade;       // 0x82E19E2E
}                                     // namespace

// 0x8226CBC8. Made on first use.
CompressionArena* CompressionArena_GetInstance()
{
    if (s_compressionArenaMade)
        return s_compressionArena;
    s_compressionArenaMade = 1;
    auto* const arena = static_cast<CompressionArena*>(Mem_Alloc(sizeof(CompressionArena)));
    if (arena)
    {
        arena->replaySaves = Array_Create(sizeof(ReplaySave*), 3);
        FixedBuffer_Init(&arena->arena, kCompressionArenaSize);
        arena->blocksInUse = 0;
    }
    s_compressionArena = arena;
    return arena;
}

// 0x8252B878
void* CompressionArena_Alloc(uint32_t size)
{
    void* const block = ChunkedArena_Alloc(&CompressionArena_GetInstance()->arena, static_cast<int32_t>(size), false, 16);
    ++CompressionArena_GetInstance()->blocksInUse;
    return block;
}

// 0x8252B8D0. The last block back rewinds the first chunk and frees the others.
void CompressionArena_Free(void*)
{
    --CompressionArena_GetInstance()->blocksInUse;
    if (CompressionArena_GetInstance()->blocksInUse)
        return;
    ChunkedArena* const arena = &CompressionArena_GetInstance()->arena;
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
}

// 0x823C0DC0
void* Zlib_ZAlloc(void*, uint32_t items, uint32_t size)
{
    return g_zlibAlloc(items * size);
}

// 0x823C0DD8
void Zlib_ZFree(void*, void* address)
{
    g_zlibFree(address);
}

// 0x8252A4A8. Compresses the chunk's data into a block led by {compressed size, size}; always true.
bool ReplayChunk_Compress(ReplayChunk* chunk)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    const uint32_t size = chunk->dataSize;
    const uint8_t* data = chunk->rawData;
    chunk->state = kReplayChunkCompressing;
    if (!size)
    {
        chunk->compressedData = nullptr;
        chunk->compressedSize = 0;
        return true;
    }

    auto* scratch = static_cast<uint8_t*>(CompressionArena_Alloc(size + kHeaderSize + kWorstCaseSlack));
    chunk->compressedData = scratch;
    g_zlibFree = CompressionArena_Free;
    g_zlibAlloc = CompressionArena_Alloc;
    ZStream stream = {};
    stream.nextIn = data;
    stream.availIn = size;
    stream.nextOut = scratch + kHeaderSize;
    stream.availOut = size + kWorstCaseSlack;
    stream.zalloc = Zlib_ZAlloc;
    stream.zfree = Zlib_ZFree;
    stream.opaque = nullptr;
    Zlib_DeflateInit2(&stream);
    Zlib_Deflate(&stream);
    Zlib_DeflateEnd(&stream);

    const uint32_t compressedSize = stream.totalOut;
    if (chunk->rawData)
    {
        Mem_Free(chunk->rawData);
        *chunk->byteCount -= chunk->dataCapacity;
        chunk->rawData = nullptr;
        chunk->dataCapacity = 0;
    }
    chunk->compressedSize = compressedSize + kHeaderSize;
    auto* block = static_cast<uint8_t*>(Mem_Alloc(chunk->compressedSize));
    *chunk->byteCount += chunk->compressedSize;
    std::memcpy(block, chunk->compressedData, chunk->compressedSize);
    CompressionArena_Free(chunk->compressedData);
    const uint32_t header[2] = {compressedSize, size};
    chunk->compressedData = block;
    std::memcpy(block, header, sizeof(header));
    chunk->state = kReplayChunkCompressed;
    std::atomic_thread_fence(std::memory_order_release);
    return true;
}

// 0x82528DA8. Type 18 compresses the chunk on the I/O thread and answers with type 19 on the main queue.
void ReplayChunk_HandleJob(JobMessage* message)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    auto* chunk = reinterpret_cast<ReplayChunk*>(message->args[0]);
    if (message->type == kJobCompressReplayChunk)
    {
        if (chunk->state == kReplayChunkQueued)
        {
            ReplayChunk_Compress(chunk);
            Job_Post(kJobReplayChunkCompressed, 0, message->args[0]);
        }
    }
    else if (message->type == kJobReplayChunkCompressed)
    {
        chunk->state = kReplayChunkDone;
    }
    std::atomic_thread_fence(std::memory_order_release);
}
