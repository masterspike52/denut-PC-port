#include "game/havok_setup.h"

#include <algorithm>
#include <cmath>

#include "core/jobs.h"
#include "core/thread_context.h"
#include "core/thread_registry.h"
#include "libraries/havok.h"
#include "platform/platform.h"

HavokMemory* g_havokMemory;       // 0x82DF1D20
HavokMemory* g_commonHavokMemory; // 0x82DF1D1C

namespace
{
constexpr int32_t kMainStackSize = 10240;
constexpr int32_t kWorkerStackSize = 0x100000;
constexpr uint32_t kPhysicsQueue = 4;
constexpr int32_t kPhysicsReplies = 4;

// The Havok warning ids Havok_DisableUnwantedWarnings turns off, in its order.
constexpr uint32_t kDisabledWarnings[] = {
    0x6E8D163B, 0x2A1DB936, 0x267BC474, 0x7DD65995, 0xF031ED46, 0xF3768206, 0xAD345A23, 0x2A2CDE91,
    0xABBABF3B, 0x1293ADEF, 0x1293ADE8, 0xF0FF0180, 0xAF55AD02, 0xAF55AD01, 0x2FF8C26C,
};
} // namespace

// 0x82348570. The Xbox prints the message with Debug_Printf; the port drops debug output.
void HavokSetup_HavokErrorReport(const char*, void*)
{
}

// 0x82348590
void Havok_DisableUnwantedWarnings()
{
    for (uint32_t id : kDisabledWarnings)
        g_havokError->vf4(id, false);
}

// 0x82353060. Steps the thread's world to the frame's end, with queue 4's worker helping.
// The Xbox's steps are all `step` long; here they share the frame evenly, so that any frame rate moves right.
void Physics_StepMultithreaded(float frameTime, float step)
{
    constexpr float kSpareShare = 0.1f; // how much longer than `step` one may be, for frames just over it
    void* world = t_threadContext.world;
    if (frameTime > step * 4.0f)
        frameTime = step * 4.0f;
    step = frameTime / std::max(std::ceil(frameTime / step - kSpareShare), 1.0f);
    Physics_StepMultithreaded_helper(world, frameTime);
    UsesStr_TtWatchDog_FreeMem_8295FFA8(world);
    while (!Physics_StepMultithreaded_helper_8295F1B0(world))
    {
        Physics_StepMultithreaded_helper_8295F1C0(world, step);
        t_threadContext.pendingReplies = kPhysicsReplies;
        Job_Post(kJobPhysicsWorldStep, kPhysicsQueue);
        const int32_t threadIndex = 0;
        hkpWorld_StepProcessMt(world, &threadIndex);
        UsesStr_TtWatchDog_FreeMem_829600A0(world);
        Jobs_WaitForAcks();
    }
    t_threadContext.pendingReplies = kPhysicsReplies;
    Job_Post(kJobPhysicsSync, kPhysicsQueue);
    Jobs_WaitForAcks();
    Job_Post(kJobReply, 0);
}

// 0x82270A00
void Havok_Init()
{
    g_havokMemory = HavokMemory_New();
    t_threadContext.threadMemory = hkThreadMemory_New(g_havokMemory, 0);
    hkBaseSystem_init(g_havokMemory, t_threadContext.threadMemory, HavokSetup_HavokErrorReport, nullptr);
    t_threadContext.stack = hkThreadMemory_allocateStack(t_havokThreadMemory, kMainStackSize, 1);
    t_threadContext.threadMemory->vf2(t_threadContext.stack, kMainStackSize);

    for (int slot : {5, 4, 1})
    {
        platform::SetThreadPriority(g_threadRegistry.records[slot].handle, platform::kGamePriority);
        Job_Post(kJobHavokThreadInit, slot);
    }
    Havok_DisableUnwantedWarnings();
}

// 0x82348320. Has workers 5, 4 and 1 shut their Havok thread down.
void Havok_QuitWorkerThreads()
{
    for (int slot : {5, 4, 1})
    {
        platform::SetThreadPriority(g_threadRegistry.records[slot].handle, platform::kGamePriority);
        Job_Post(kJobHavokThreadQuit, slot);
    }
}

// 0x82348190. Undoes Havok_Init once the workers have quit.
void Havok_Quit()
{
    t_threadContext.pendingReplies = 10;
    Havok_QuitWorkerThreads();
    Jobs_WaitForAcks();
    t_threadContext.threadMemory->vf2(nullptr, 0);
    hkThreadMemory_deallocateStack(t_havokThreadMemory, t_threadContext.stack);
    t_threadContext.stack = nullptr;
    hkBaseSystem_quit();
    if (t_threadContext.threadMemory)
        t_threadContext.threadMemory->vf4(1);
    t_threadContext.threadMemory = nullptr;
    if (g_havokMemory)
    {
        HavokMemory_Delete(g_havokMemory);
        g_havokMemory = nullptr;
    }
}

// 0x82348258. Has workers 5, 4 and 1 allocate from the memory.
void Havok_SetWorkerMemory(HavokMemory* memory)
{
    for (uint32_t slot : {5u, 4u, 1u})
        Job_Post(kJobHavokThreadBegin, slot, reinterpret_cast<uintptr_t>(memory));
}

// 0x82352EA0
void HavokThread_Init()
{
    t_threadContext.threadMemory = hkThreadMemory_New(g_sharedHavokMemory, 0);
    hkBaseSystem_initThread(t_threadContext.threadMemory);
    t_threadContext.stack = hkThreadMemory_allocateStack(t_havokThreadMemory, kWorkerStackSize, 1);
    t_threadContext.threadMemory->vf2(t_threadContext.stack, kWorkerStackSize);
}
