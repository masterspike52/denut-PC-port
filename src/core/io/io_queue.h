#pragma once

#include <atomic>
#include <cstdint>

#include "core/io/io_alloc.h"

namespace platform
{
struct BlockingQueue;
}

// vtable 0x8210EFD4: the destructor and four pure virtual slots.
class IoQueue : public IoAllocated
{
public:
    virtual ~IoQueue() = default;                 // 0x8228FB48
    virtual int32_t Push(void* item, bool close) = 0;
    virtual int32_t Pop(void** item) = 0;
    virtual bool IsEmpty() = 0;
    virtual IoQueue* Clone() = 0;
};

// vtable 0x82113664; wraps an XLockFree queue, which a platform queue stands in for.
class LockFreeIoQueue : public IoQueue
{
public:
    explicit LockFreeIoQueue(uint32_t flags);
    ~LockFreeIoQueue() override;                       // 0x822F6870
    int32_t Push(void* item, bool close) override;     // 0x821B1FA0
    int32_t Pop(void** item) override;                 // 0x822F6738
    bool IsEmpty() override;                           // 0x8228FB30
    IoQueue* Clone() override;                         // 0x822F6788

    platform::BlockingQueue* queue = nullptr;
    uint32_t flags = 0; // XLockFree attribute flags; 8 makes Pop wait
    std::atomic<uint32_t> closed = 0;
};
