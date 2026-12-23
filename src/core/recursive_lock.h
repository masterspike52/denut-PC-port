#pragma once

#include <atomic>
#include <cstdint>

namespace platform
{
struct Event;
}

// Spin-then-wait recursive lock. The owner is a tag, which game code passes as thread id + 1.
struct RecursiveLock
{
    std::atomic<uint32_t> owner;
    std::atomic<int32_t> recursion;
    std::atomic<platform::Event*> event;
    std::atomic<int32_t> waiters;
};

void RecursiveLock_Enter(RecursiveLock* lock, int32_t spinCount, uint32_t ownerTag); // 0x8220EF68
void RecursiveLock_WaitAcquire(RecursiveLock* lock, uint32_t ownerTag);              // 0x823ADDF0
void RecursiveLock_Leave(RecursiveLock* lock);                                       // 0x8220F460
platform::Event* RecursiveLock_GetOrCreateEvent(RecursiveLock* lock);                // 0x82252BA0
void RecursiveLock_Reset(RecursiveLock* lock);

// Holds a lock for a scope, with no spinning; the Xbox inlines the release.
class ScopedRecursiveLock
{
public:
    explicit ScopedRecursiveLock(RecursiveLock* target); // 0x821E9A98
    ~ScopedRecursiveLock();
    ScopedRecursiveLock(const ScopedRecursiveLock&) = delete;
    ScopedRecursiveLock& operator=(const ScopedRecursiveLock&) = delete;

private:
    RecursiveLock* lock;
};
