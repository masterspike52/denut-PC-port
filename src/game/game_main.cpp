#include "game/game_main.h"

#include "core/frame_timer.h"
#include "core/game_callbacks.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/notify.h"
#include "core/thread_registry.h"
#include "game/audio.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/game_init.h"
#include "game/game_update.h"
#include "game/input.h"
#include "game/model_instance.h"
#include "game/render_frame.h"
#include "game/save_queue.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "platform/platform.h"
#include "render/work_clock.h"

int32_t g_startupPhase;
uint32_t g_frameCount;
uint32_t g_framesSinceWorldDestroy; // 0x82DE89F4
float g_rawElapsedTime;             // 0x82DE89F8
DelayedCall g_delayedCalls[kDelayedCallCount];
InlineArray g_delayedReleases;
int32_t g_frameCountdownEnabled;
int32_t g_frameCountdown;

namespace
{
constexpr uint32_t kJobWorkerCount = 5;
}

// 0x821CB068
int GameMain()
{
    // The Xbox build first registers a routine that loads VMX128 constant registers v64-v77 on every thread.
    // x64 code reads those values as named constants instead, so there's nothing to register.

    // 0x823ADDE0 is the Xbox queues' node allocator, Mem_Alloc; the platform's queues own their nodes.
    for (platform::BlockingQueue*& queue : g_jobQueues)
        queue = platform::CreateBlockingQueue();
    g_jobQueuesCreated = true;

    // Worker n runs on hardware thread n and owns registry record n.
    for (uint32_t processor = 1; processor <= kJobWorkerCount; ++processor)
    {
        ThreadRecord& record = g_threadRegistry.records[processor];
        record.handle = platform::CreateGameThread(JobWorkerThread, reinterpret_cast<void*>(uintptr_t(processor)),
                                                   &record.threadId);
        record.slot = static_cast<int32_t>(processor);
        if (record.handle)
        {
            platform::SetThreadProcessor(record.handle, processor);
            platform::ResumeGameThread(record.handle);
        }
    }

    g_bootTimestamp = platform::QueryCounter();
    g_frameTimer = platform::QueryFrequency();
    g_startupPhase = 0;

    Game_Init();
    render::CountWork(render::FrameThread::Game);

    bool running;
    do
    {
        Display_FollowWindow();
        running = Game_Tick();
        Game_RenderFrame();
        if (g_frameCountdownEnabled && g_frameCountdown > 0)
        {
            // Port only: the loading screen leaves once this gets to 0.
            if (g_frameCountdown == 1 && g_transitionIsLoading)
                Game_PrepareWorld();
            --g_frameCountdown;
        }
    } while (running);

    return 0;
}

// 0x821DE810
bool Game_Tick()
{
    Frame_UpdateTimer();

    g_rawElapsedTime += g_rawFrameTime;
    ++g_framesSinceWorldDestroy;
    ++g_frameCount;

    for (DelayedCall& call : g_delayedCalls)
    {
        if (call.framesLeft && --call.framesLeft == 0)
        {
            call.fn(call.arg);
            call.arg = 0;
            call.fn = nullptr;
        }
    }

    Game_ProcessPendingReset(0);
    Input_Update();
    Audio_Update();
    SaveQueue_Update();

    // Finds the lowest heap id that heaps 1-4 don't use; the shipped build discards the result.
    RecursiveLock_Enter(&g_memory.lock, 1, platform::CurrentThreadId() + 1);
    for (uint32_t id = 1; id != 0; ++id)
    {
        bool used = false;
        for (int32_t i = 1; i < kHeapCount; ++i)
        {
            if (g_memory.heaps[i].id == id)
            {
                used = true;
                break;
            }
        }
        if (!used)
            break;
    }
    RecursiveLock_Leave(&g_memory.lock);

    Notifications_Dispatch();
    Hooks_Call(15, 0);
    Game_Update();
    UI_Update();

    for (uint32_t i = 0; i < g_delayedReleases.count; ++i)
    {
        auto* entry = reinterpret_cast<DelayedRelease*>(g_delayedReleases.data + g_delayedReleases.elementSize * i);
        if (--entry->framesLeft <= 0)
        {
            DelayedRelease_Free(entry->object);
            InlineArray_Remove(&g_delayedReleases, entry);
            --i;
        }
    }

    Levels_Update();
    return true;
}
