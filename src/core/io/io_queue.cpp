#include "core/io/io_queue.h"

#include "platform/platform.h"

namespace
{
constexpr uint32_t kLockFreeBlocking = 8;
}

// Inlined into AsyncFileSystem_Init and Clone: XLockFreeCreate with 52-byte nodes.
LockFreeIoQueue::LockFreeIoQueue(uint32_t flags_) : flags(flags_)
{
    queue = platform::CreateBlockingQueue();
}

// 0x822F6870
LockFreeIoQueue::~LockFreeIoQueue()
{
    if (queue)
    {
        platform::DestroyQueue(queue);
        queue = nullptr;
    }
}

// 0x821B1FA0
int32_t LockFreeIoQueue::Push(void* item, bool close)
{
    if (closed)
        return 1;
    if (close)
        closed.store(1);
    platform::QueuePush(queue, item);
    return 0;
}

// 0x822F6738
int32_t LockFreeIoQueue::Pop(void** item)
{
    *item = nullptr;
    void* popped = nullptr;
    if (flags & kLockFreeBlocking)
    {
        popped = platform::QueuePop(queue);
    }
    else if (!platform::QueueTryPop(queue, &popped))
    {
        return -1;
    }
    *item = popped;
    return 0;
}

// 0x8228FB30
bool LockFreeIoQueue::IsEmpty()
{
    return queue ? platform::QueueIsEmpty(queue) : true;
}

// 0x822F6788
IoQueue* LockFreeIoQueue::Clone()
{
    return new LockFreeIoQueue(flags);
}
