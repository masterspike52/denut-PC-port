#include "core/jobs.h"

#include <cstring>

#include "core/array.h"
#include "core/async_load.h"
#include "core/frame_timer.h"
#include "core/game_callbacks.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "core/thread_registry.h"
#include "game/entity.h"
#include "game/havok_setup.h"
#include "libraries/havok.h"
#include "libraries/path_engine.h"
#include "platform/platform.h"

platform::BlockingQueue* g_jobQueues[kJobQueueCount];
bool g_jobQueuesCreated;

JobMessage* Job_Post(uint32_t type, uint32_t queueIndex, uintptr_t object)
{
    auto* message = static_cast<JobMessage*>(Mem_AllocZeroed(64));
    message->type = type;
    message->senderSlot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    message->queueIndex = queueIndex;
    message->args[0] = object;
    platform::QueuePush(g_jobQueues[message->queueIndex], message);
    return message;
}

// 0x821C85C0
bool Job_Execute(JobMessage* message)
{
    if (!message)
        return true;

    switch (message->type)
    {
    case 1:
        return true;

    case kJobHavokThreadBegin:
        t_threadContext.threadMemory->vf3();
        t_threadContext.threadMemory->sharedMemory = reinterpret_cast<void*>(message->args[0]);
        Job_Post(kJobReply, 0);
        return true;

    case kJobHavokThreadInit:
        HavokThread_Init();
        return true;

    case kJobHavokThreadQuit:
        t_threadContext.threadMemory->vf2(nullptr, 0);
        hkThreadMemory_deallocateStack(t_havokThreadMemory, t_threadContext.stack);
        t_threadContext.stack = nullptr;
        hkBaseSystem_quitThread();
        if (t_threadContext.threadMemory)
            t_threadContext.threadMemory->vf4(1);
        t_threadContext.threadMemory = nullptr;
        Job_Post(kJobReply, 0);
        return true;

    case kJobSetPhysicsWorld:
        t_threadContext.world = reinterpret_cast<void*>(message->args[0]);
        return true;

    case kJobPhysicsStep:
        Physics_StepMultithreaded(message->values[0], message->values[1]);
        return true;

    case kJobPhysicsWorldStep:
    {
        const int32_t unk = 1;
        hkpWorld_StepProcessMt(t_threadContext.world, &unk);
        Job_Post(kJobReply, 5);
        return true;
    }

    case kJobPhysicsSync:
        Job_Post(kJobReply, 5);
        return true;

    case kJobClearPhysicsWorld:
        t_threadContext.world = nullptr;
        Job_Post(kJobReply, 0);
        return true;

    case kJobReply:
        t_threadContext.pendingReplies -= message->senderSlot;
        return true;

    case kJobUnknown15:
        Job_Unknown15(reinterpret_cast<WorldNavigation*>(message->args[0]),
                      reinterpret_cast<PathStepQuery*>(message->args[1]), static_cast<uint32_t>(message->args[2]),
                      reinterpret_cast<PathFindQuery*>(message->args[3]), static_cast<uint32_t>(message->args[4]));
        return true;

    case kJobSetFlag4C:
        reinterpret_cast<WorldNavigation*>(message->args[0])->queriesDone = 1;
        return true;

    case kJobSetFlag50:
        reinterpret_cast<WorldNavigation*>(message->args[0])->stopRequested = 1;
        return true;

    case kJobAsyncLoadDone:
        AsyncLoad_HandleJob(message);
        return true;

    default: // 0, 2, 3, 13, 14, 18 and anything past 19
        return false;
    }
}

// 0x821DC9C8
JobMessage* Job_PopForCurrentThread()
{
    const int32_t slot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    return static_cast<JobMessage*>(platform::QueuePop(g_jobQueues[slot]));
}

// 0x821E8AA0
void JobWorker_Loop()
{
    JobMessage* message = nullptr;
    ThreadRegistry_GetSlot(platform::CurrentThreadId());

    bool empty;
    do
    {
        if (message)
            Mem_Free(message);

        message = Job_PopForCurrentThread();
        Job_Execute(message);

        platform::BlockingQueue* queue = g_jobQueues[ThreadRegistry_GetSlot(platform::CurrentThreadId())];
        empty = queue ? platform::QueueIsEmpty(queue) : true;
    } while (!empty);

    if (message)
        Mem_Free(message);
}

// 0x823811C8. Runs every job queued for this thread, timing each and signalling it done.
void Jobs_RunPending()
{
    JobMessage* message = nullptr;
    for (;;)
    {
        if (message)
            Mem_Free(message);
        message = Job_PopForCurrentThread();
        if (!message)
            break;

        auto* job = reinterpret_cast<PendingJob*>(message->args[0]);
        job->start = platform::QueryCounter();
        job->Run();
        job->end = platform::QueryCounter();
        platform::SetEvent(job->done);
    }
}

// 0x821CF2F8. Runs this thread's loop callback until every reply it expects has come back.
void Jobs_WaitForAcks()
{
    while (t_threadContext.pendingReplies)
        Hooks_Call(ThreadRegistry_GetSlot(platform::CurrentThreadId()) + kCallbackThreadLoop, 0);
}

// 0x823963C8. Works through both item lists, helping with this thread's own jobs during the second.
void Job_Unknown15(WorldNavigation* job, PathStepQuery* items, uint32_t itemCount, PathFindQuery* items2,
                   uint32_t itemCount2)
{
    NavigationSetup* setup = job->setup;
    if (setup && setup->mesh)
    {
        for (PathEngineShape* shape : setup->shapes)
            PathEngineContext_vf11(setup->contexts[3], shape);
        for (uint32_t i = 0; i < itemCount; ++i)
        {
            if (!items[i].isDone)
                Job_Unknown15_helper(&items[i]);
        }
        for (uint32_t i = 0; i < itemCount2; ++i)
        {
            if (job->stopRequested)
                break;
            if (!items2[i].isDone)
                Job_Unknown15_helper(&items2[i]);
            platform::BlockingQueue* queue = g_jobQueues[ThreadRegistry_GetSlot(platform::CurrentThreadId())];
            if (queue && !platform::QueueIsEmpty(queue))
                JobWorker_Loop();
        }
    }
    Job_Post(kJobSetFlag4C, 0, reinterpret_cast<uintptr_t>(job));
}

// 0x8236DB20, the deleting destructor.
PathQueryCallback::~PathQueryCallback() = default;

int32_t PathTimeLimitCallback::vf1()
{
    return callbackFrequency;
}

// 0x8236EF48
bool PathTimeLimitCallback::vf2()
{
    const int64_t elapsed = platform::QueryCounter() - startCounter;
    return static_cast<float>(static_cast<double>(elapsed) / static_cast<double>(g_frameTimer)) >= timeLimit;
}

namespace
{
// An Array entry of Job_util's: a set taken from the context when agent is null, else an agent taken from set.
struct RemovedFromContext
{
    PathEngineAgent* agent;
    PathEngineObstacleSet* set;
};

// Hands the context vf16(connectionIndex, value) for each links entry whose bit is in enabledLinkKinds.
void SetEntryValues(const PathQueryBase* item, const NavigationLinkList* owner, int32_t value)
{
    PathEngineContext* const context = item->context;
    if (!context || !item->enabledLinkKinds)
        return;
    for (const NavigationLinkView* entry = owner->links; entry < owner->linksEnd; ++entry)
    {
        if ((1u << entry->kind) & item->enabledLinkKinds)
            PathEngineContext_vf16(context, entry->connectionIndex, value);
    }
}

void SetQueryBounds(PathFindQuery* item)
{
    if (!item->context)
        return;
    if (item->bounds[0] == item->bounds[2] || item->bounds[1] == item->bounds[3])
        PathEngineContext_vf15(item->context);
    else
        PathEngineContext_vf14(item->context, item->bounds);
}

PathTimeLimitCallback TimeLimit(float seconds)
{
    PathTimeLimitCallback callback;
    callback.timeLimit = seconds;
    callback.startCounter = platform::QueryCounter();
    return callback;
}
} // namespace

// 0x8236DB68. Runs one item's query with its obstacle sets and agents out of the context, then puts them back.
void Job_Unknown15_helper(PathQueryBase* item)
{
    Array* removed = nullptr;
    const NavigationLinkList* const owner = item->links;
    if (item->context && (item->ignoredSets || item->ignoredCount))
        removed = Job_util(item->context, item->obstacleSets, item->ignoredSets, item->ignoredNavigations, item->ignoredCount);
    SetEntryValues(item, owner, 0);

    bool ran = true;
    switch (item->kind)
    {
    case 0:
        Job_Unknown15_helper_8236DCE8(static_cast<PathFindQuery*>(item));
        break;
    case 1:
        Job_Unknown15_helper_8236DE50(static_cast<PathFindQuery*>(item));
        break;
    case 2:
    {
        auto* const shortItem = static_cast<PathStepQuery*>(item);
        shortItem->result =
            PathEngineAgent_vf20(shortItem->agent, shortItem->path, shortItem->distance, shortItem->context);
        break;
    }
    default:
        ran = false;
        break;
    }
    if (ran)
        item->isDone = 1;

    if (removed)
        Job_util_8236E2C8(item->context, &removed);
    SetEntryValues(item, owner, -1);
}

// 0x8236DCE8. Finds the agent's shortest path to target, curving it when curveLength is above 0.
void Job_Unknown15_helper_8236DCE8(PathFindQuery* item)
{
    SetQueryBounds(item);
    void* path;
    if (item->timeLimit <= 0.0f)
    {
        path = PathEngineAgent_vf16(item->agent, item->context, item->target);
    }
    else
    {
        PathTimeLimitCallback callback = TimeLimit(item->timeLimit);
        path = PathEngineAgent_vf17(item->agent, item->context, item->target, &callback);
    }
    item->path = path;
    if (path && item->curveLength > 0)
    {
        item->path = PathEngineAgent_vf22(item->agent, path, item->context, item->facingZ, item->facingX, item->curveLength,
                                            item->firstTurnRatio, item->secondTurnRatio);
        PathEnginePath_vf0(path);
    }
}

// 0x8236DE50. Finds the agent's path fleeDistance away from target.
void Job_Unknown15_helper_8236DE50(PathFindQuery* item)
{
    SetQueryBounds(item);
    const int32_t distance = static_cast<int32_t>(item->fleeDistance);
    if (item->timeLimit <= 0.0f)
    {
        item->path = PathEngineAgent_vf18(item->agent, item->context, item->target, distance);
    }
    else
    {
        PathTimeLimitCallback callback = TimeLimit(item->timeLimit);
        item->path = PathEngineAgent_vf19(item->agent, item->context, item->target, distance, &callback);
    }
}

// 0x8236E0B0. Takes the masked sets out of the context, and each object's agent out of the set holding it.
Array* Job_util(PathEngineContext* context, PathEngineObstacleSet** sets, uint32_t mask, Entity_9B0* const* objects,
                int32_t count)
{
    Array* removed = Array_Create(sizeof(RemovedFromContext), 1);
    if (sets && mask)
    {
        uint32_t bit = 1;
        for (int32_t i = 0; i < 5; ++i, bit *= 2)
        {
            if (!(bit & mask))
                continue;
            PathEngineObstacleSet* const set = sets[i];
            const int32_t setCount = PathEngineContext_vf8(context);
            for (int32_t j = 0; j < setCount; ++j)
            {
                if (PathEngineContext_vf9(context, j) == set)
                {
                    PathEngineContext_vf7(context, sets[i]);
                    auto* const entry = static_cast<RemovedFromContext*>(Array_Push(&removed));
                    entry->agent = nullptr;
                    entry->set = sets[i];
                    break;
                }
            }
        }
    }
    if (objects && count)
    {
        const int32_t setCount = PathEngineContext_vf8(context);
        for (int32_t i = 0; i < count; ++i)
        {
            if (!objects[i] || !objects[i]->holder)
                continue;
            PathEngineAgent* const agent = objects[i]->holder->agent;
            for (int32_t j = 0; j < setCount; ++j)
            {
                if (agent && PathEngineObstacleSet_vf5(PathEngineContext_vf9(context, j), agent))
                {
                    PathEngineObstacleSet_vf2(PathEngineContext_vf9(context, j), agent);
                    auto* const entry = static_cast<RemovedFromContext*>(Array_Push(&removed));
                    std::memset(entry, 0, removed->elementSize);
                    entry->set = PathEngineContext_vf9(context, j);
                    entry->agent = agent;
                    break;
                }
            }
        }
    }
    return removed;
}

// 0x8236E2C8. Puts back what Job_util took out, then frees its list.
void Job_util_8236E2C8(PathEngineContext* context, Array** removed)
{
    auto* const end = reinterpret_cast<RemovedFromContext*>((*removed)->end);
    for (auto* entry = reinterpret_cast<RemovedFromContext*>((*removed)->begin); entry < end; ++entry)
    {
        if (!entry->set)
            continue;
        if (entry->agent)
            PathEngineObstacleSet_vf1(entry->set, entry->agent);
        else
            PathEngineContext_vf6(context, entry->set);
    }
    Mem_Free(*removed);
}

// 0x823ADD80
uint32_t JobWorkerThread(void*)
{
    Hooks_Call(ThreadRegistry_GetSlot(platform::CurrentThreadId()) + kCallbackThreadStart, 0);

    // A slot with no loop callback spins here, as it does on the Xbox.
    const int32_t slot = ThreadRegistry_GetSlot(platform::CurrentThreadId());
    if (slot)
    {
        for (;;)
            Hooks_Call(slot + kCallbackThreadLoop, 0);
    }
    return 0;
}
