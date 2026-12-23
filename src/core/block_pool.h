#pragma once

#include <cstdint>

// Fixed-size blocks handed out from a stack of free pointers; 20 bytes on the Xbox.
struct BlockPool
{
    uint8_t* data;
    int32_t blockSize;
    int32_t count;
    int32_t freeCount;
    uint8_t** free; // the free blocks; the top is free[freeCount - 1]
};

BlockPool* BlockPool_Create(int32_t count, int32_t blockSize); // 0x822EDC90, every block free

// A circular queue of fixed-size elements, sharing one block with its storage; 16 bytes of header on the Xbox.
// Its size stays a multiple of 16, so elements holding vectors are aligned.
struct alignas(16) RingQueue
{
    uint16_t elementSize;
    uint16_t capacity;
    uint16_t head;
    uint16_t tail; // equal to capacity while the queue is empty
    uint8_t* data;
    uint8_t* end;
};

// Holds a RingQueue at +4; what RingQueue_Count is given.
struct RingQueueHolder
{
    void* owner; // 0x00, its owner; a dialog queue's is its world
    RingQueue* queue;
};

// Inlined on the Xbox: claims the slot after the tail (the first slot when empty) and returns it.
inline uint8_t* RingQueue_PushBack(RingQueue* queue)
{
    if (queue->tail == queue->capacity)
    {
        queue->head = 0;
        queue->tail = 0;
    }
    else
    {
        queue->tail = static_cast<uint16_t>((queue->tail + 1) % queue->capacity);
    }
    return queue->data + queue->elementSize * queue->tail;
}

// Inlined on the Xbox: the head slot, or null while empty.
inline uint8_t* RingQueue_Front(const RingQueue* queue)
{
    return queue->tail == queue->capacity ? nullptr : queue->data + queue->elementSize * queue->head;
}

// Inlined on the Xbox: drops the head slot; dropping the last one empties the queue.
inline void RingQueue_PopFront(RingQueue* queue)
{
    if (queue->head == queue->tail)
        queue->tail = queue->capacity;
    else
        queue->head = static_cast<uint16_t>((queue->head + 1) % queue->capacity);
}

RingQueue* RingQueue_Create(uint16_t elementSize, uint16_t capacity); // 0x822EDD30, empty
uint32_t RingQueue_Count(const RingQueueHolder* holder);              // 0x8226EA38, 0 without a queue
