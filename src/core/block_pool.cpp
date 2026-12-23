#include "core/block_pool.h"

#include "core/memory.h"

// 0x822EDC90
BlockPool* BlockPool_Create(int32_t count, int32_t blockSize)
{
    auto* pool = static_cast<BlockPool*>(Mem_Alloc(sizeof(BlockPool)));
    pool->count = count;
    pool->blockSize = blockSize;
    pool->data = static_cast<uint8_t*>(Mem_Alloc(static_cast<uint32_t>(count * blockSize)));
    pool->freeCount = pool->count;
    pool->free = static_cast<uint8_t**>(Mem_Alloc(static_cast<uint32_t>(sizeof(uint8_t*) * pool->freeCount)));
    for (int32_t i = 0; i < pool->count; ++i)
        pool->free[i] = pool->data + pool->blockSize * i;
    return pool;
}

// 0x822EDD30
RingQueue* RingQueue_Create(uint16_t elementSize, uint16_t capacity)
{
    const uint32_t size = static_cast<uint32_t>(elementSize) * capacity;
    auto* block = static_cast<uint8_t*>(Mem_Alloc(sizeof(RingQueue) + size));
    auto* queue = reinterpret_cast<RingQueue*>(block);
    queue->elementSize = elementSize;
    queue->capacity = capacity;
    queue->data = block + sizeof(RingQueue);
    queue->end = queue->data + size;
    queue->head = 0;
    queue->tail = capacity;
    return queue;
}

// 0x8226EA38
uint32_t RingQueue_Count(const RingQueueHolder* holder)
{
    const RingQueue* queue = holder->queue;
    if (!queue || queue->tail == queue->capacity)
        return 0;
    if (queue->tail < queue->head)
        return queue->capacity - queue->head + queue->tail + 1u;
    return queue->tail - queue->head + 1u;
}
