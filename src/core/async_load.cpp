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
CompressionArena* Common_util_8226CBC8()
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
void* AsyncLoad_util_helper(uint32_t size)
{
    void* const block = ChunkedArena_Alloc(&Common_util_8226CBC8()->arena, static_cast<int32_t>(size), false, 16);
    ++Common_util_8226CBC8()->blocksInUse;
    return block;
}

// 0x8252B8D0. The last block back rewinds the first chunk and frees the others.
void AsyncLoad_util_helper_8252B8D0(void*)
{
    --Common_util_8226CBC8()->blocksInUse;
    if (Common_util_8226CBC8()->blocksInUse)
        return;
    ChunkedArena* const arena = &Common_util_8226CBC8()->arena;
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

// 0x8252A4A8. Compresses the load's data into a block led by {compressed size, size}; always true.
bool AsyncLoad_util(AsyncLoad* load)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    const uint32_t size = load->dataSize;
    const uint8_t* data = load->rawData;
    load->state = kAsyncLoadCompressing;
    if (!size)
    {
        load->compressedData = nullptr;
        load->compressedSize = 0;
        return true;
    }

    auto* scratch = static_cast<uint8_t*>(AsyncLoad_util_helper(size + kHeaderSize + kWorstCaseSlack));
    load->compressedData = scratch;
    g_zlibFree = AsyncLoad_util_helper_8252B8D0;
    g_zlibAlloc = AsyncLoad_util_helper;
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
    if (load->rawData)
    {
        Mem_Free(load->rawData);
        *load->byteCount -= load->dataCapacity;
        load->rawData = nullptr;
        load->dataCapacity = 0;
    }
    load->compressedSize = compressedSize + kHeaderSize;
    auto* block = static_cast<uint8_t*>(Mem_Alloc(load->compressedSize));
    *load->byteCount += load->compressedSize;
    std::memcpy(block, load->compressedData, load->compressedSize);
    AsyncLoad_util_helper_8252B8D0(load->compressedData);
    const uint32_t header[2] = {compressedSize, size};
    load->compressedData = block;
    std::memcpy(block, header, sizeof(header));
    load->state = kAsyncLoadCompressed;
    std::atomic_thread_fence(std::memory_order_release);
    return true;
}

// 0x82528DA8. Type 18 runs the load on the I/O thread and answers with type 19 on the main queue.
void AsyncLoad_HandleJob(JobMessage* message)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    auto* load = reinterpret_cast<AsyncLoad*>(message->args[0]);
    if (message->type == kJobAsyncLoad)
    {
        if (load->state == kAsyncLoadQueued)
        {
            AsyncLoad_util(load);
            Job_Post(kJobAsyncLoadDone, 0, message->args[0]);
        }
    }
    else if (message->type == kJobAsyncLoadDone)
    {
        load->state = kAsyncLoadDone;
    }
    std::atomic_thread_fence(std::memory_order_release);
}
