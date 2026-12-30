#include "core/thread_registry.h"

#include "core/game_callbacks.h"
#include "platform/platform.h"

ThreadRegistry g_threadRegistry;
bool g_threadRegistryReady;

namespace
{
// Gives back the slot a thread took on its first lookup, once the thread ends.
// The Xbox's few threads never end, but the port's do, and the slots would run out.
struct SlotKeeper
{
    bool hasSlot = false;
    ~SlotKeeper()
    {
        if (hasSlot)
            ThreadRegistry_FreeOwnSlot();
    }
};
thread_local SlotKeeper s_slotKeeper;
} // namespace

// 0x823ADCB8
void ThreadRegistry_Init()
{
    if (g_threadRegistryReady)
        return;

    RecursiveLock_Reset(&g_threadRegistry.lock);
    for (int32_t i = 0; i < kThreadSlotCount; ++i)
    {
        ThreadRecord& record = g_threadRegistry.records[i];
        record.handle = nullptr;
        record.threadId = kNoThreadId;
        record.slot = i;
    }
    g_threadRegistryReady = true;

    ThreadRecord& mainThread = g_threadRegistry.records[0];
    mainThread.handle = platform::DuplicateCurrentThread();
    mainThread.threadId = platform::CurrentThreadId();
    mainThread.slot = 0;

    Hooks_Call(ThreadRegistry_GetSlot(platform::CurrentThreadId()) + kCallbackThreadStart, 0);
}

// 0x8220F350
int32_t ThreadRegistry_GetSlot(uint32_t threadId)
{
    if (!g_threadRegistryReady)
        ThreadRegistry_Init();

    for (const ThreadRecord& record : g_threadRegistry.records)
    {
        if (record.threadId == threadId)
            return record.slot;
    }

    void* handle = kForeignThreadHandle;
    if (threadId == platform::CurrentThreadId())
        handle = kCurrentThreadHandle;

    RecursiveLock_Enter(&g_threadRegistry.lock, 0, platform::CurrentThreadId() + 1);

    // Records 0-5 are reserved; an unregistered thread takes the first free one after them.
    int32_t slot = kThreadSlotCount;
    for (int32_t i = 6; i < kThreadSlotCount; ++i)
    {
        ThreadRecord& record = g_threadRegistry.records[i];
        if (record.threadId == kNoThreadId)
        {
            record.handle = handle;
            record.threadId = threadId;
            slot = record.slot;
            break;
        }
    }

    RecursiveLock_Leave(&g_threadRegistry.lock);
    if (handle == kCurrentThreadHandle)
        s_slotKeeper.hasSlot = true;
    return slot;
}

void ThreadRegistry_FreeOwnSlot()
{
    const uint32_t threadId = platform::CurrentThreadId();
    RecursiveLock_Enter(&g_threadRegistry.lock, 0, threadId + 1);
    for (int32_t i = 6; i < kThreadSlotCount; ++i)
    {
        ThreadRecord& record = g_threadRegistry.records[i];
        if (record.threadId != threadId)
            continue;
        record.handle = nullptr;
        record.threadId = kNoThreadId;
        break;
    }
    RecursiveLock_Leave(&g_threadRegistry.lock);
}
