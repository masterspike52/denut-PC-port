#pragma once

#include <cstdint>

#include "core/recursive_lock.h"

constexpr int kThreadSlotCount = 27;
constexpr uint32_t kNoThreadId = 0xFFFFFFFFu;

// Handle values stored for threads that register themselves on first lookup.
inline void* const kForeignThreadHandle = reinterpret_cast<void*>(intptr_t(-1));
inline void* const kCurrentThreadHandle = reinterpret_cast<void*>(intptr_t(-2));

struct ThreadRecord
{
    void* handle;
    uint32_t threadId;
    int32_t slot;
};

// Record 0 is the main thread and 1-5 are the job workers GameMain starts; 6-26 are free.
struct ThreadRegistry
{
    RecursiveLock lock;
    ThreadRecord records[kThreadSlotCount];
};

extern ThreadRegistry g_threadRegistry; // 0x82E0BAC0
extern bool g_threadRegistryReady;      // 0x82E198D3

void ThreadRegistry_Init();                       // 0x823ADCB8
int32_t ThreadRegistry_GetSlot(uint32_t threadId); // 0x8220F350
void ThreadRegistry_FreeOwnSlot(); // port-only: gives back the slot a short-lived thread took on its first lookup
