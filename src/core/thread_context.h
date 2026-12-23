#pragma once

#include <cstdint>

class HavokThreadMemory;

// The game's thread-local block, at TLS +0x18 on the Xbox; offsets below are relative to it.
struct ThreadContext
{
    void* world;                     // 0x00, the hkpWorld this thread steps
    HavokThreadMemory* threadMemory; // 0x04
    void* stack;                     // 0x08, 1 MB Havok stack
    float unk0C;
    float unk10;
    int32_t pendingReplies; // 0x14, lowered by each reply message
};

extern thread_local ThreadContext t_threadContext;

// TLS +0x30 on the Xbox; Engine_Init zeroes it on the main thread, its users aren't known yet.
constexpr uint32_t kThreadBlock30Size = 0x2648;
extern thread_local uint8_t t_threadBlock30[kThreadBlock30Size];

void ThreadContext_Reset(); // 0x82352E50, clears everything but pendingReplies
