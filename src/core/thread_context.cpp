#include "core/thread_context.h"

thread_local ThreadContext t_threadContext;
thread_local uint8_t t_threadBlock30[kThreadBlock30Size];

// 0x82352E50
void ThreadContext_Reset()
{
    t_threadContext.unk10 = 0.0f;
    t_threadContext.unk0C = 0.0f;
    t_threadContext.stack = nullptr;
    t_threadContext.threadMemory = nullptr;
    t_threadContext.world = nullptr;
}
