#include "platform/platform.h"

#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <pthread/qos.h>
#else
#include <sys/syscall.h>
#endif

#if defined(__x86_64__)
#include <immintrin.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>

#include "platform/handles_posix.h"
#include "platform/main_thread_sdl.h"

namespace platform
{
namespace
{
constexpr size_t kStackBytes = size_t{8} << 20;
constexpr int64_t kCountsPerSecond = 10'000'000; // 100 ns units, as Windows counts
constexpr int64_t kNanosecondsPerCount = 100;
constexpr uint64_t kTicksTo1970 = 116'444'736'000'000'000; // from 1601

std::atomic<uint32_t> s_lastThreadId{0};
thread_local uint32_t t_threadId = 0;
thread_local int32_t t_priority = 0;

// The system lets a program have less of the processors than others, but no more: so the game's threads have the usual
// share, and those without a priority a smaller one.
void ApplyPriority(int32_t priority)
{
#ifdef __APPLE__
    ::pthread_set_qos_class_self_np(priority > 0 ? QOS_CLASS_USER_INTERACTIVE : QOS_CLASS_UTILITY, 0);
#else
    constexpr int kSmallerShare = 5;
    if (priority <= 0)
        ::setpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid)), kSmallerShare);
#endif
}

struct Thread : NativeHandle
{
    void Close() override;

    std::mutex mutex;
    std::condition_variable changed;
    ThreadEntry entry = nullptr;
    void* param = nullptr;
    uint32_t id = 0;
    bool isResumed = false;
    bool isOver = false;
    bool isOwned = true; // a handle to it is still open
};

void EndUse(Thread* thread, bool Thread::*flag, bool value)
{
    bool isUnused = false;
    {
        const std::lock_guard lock(thread->mutex);
        thread->*flag = value;
        isUnused = thread->isOver && !thread->isOwned;
        thread->changed.notify_all();
    }
    if (isUnused)
        delete thread;
}

void Thread::Close()
{
    EndUse(this, &Thread::isOwned, false);
}

void* RunThread(void* raw)
{
    auto* const thread = static_cast<Thread*>(raw);
    t_threadId = thread->id;
    {
        std::unique_lock lock(thread->mutex);
        thread->changed.wait(lock, [&] { return thread->isResumed; });
    }
    t_priority = kGamePriority;
    ApplyPriority(kGamePriority);
    thread->entry(thread->param);
    EndUse(thread, &Thread::isOver, true);
    return nullptr;
}

int64_t Nanoseconds(clockid_t clock)
{
    timespec time{};
    ::clock_gettime(clock, &time);
    return int64_t{time.tv_sec} * 1'000'000'000 + time.tv_nsec;
}
} // namespace

uint32_t CurrentThreadId()
{
    if (!t_threadId)
        t_threadId = ++s_lastThreadId;
    return t_threadId;
}

uint32_t GiveUpThreadId()
{
    const uint32_t id = CurrentThreadId();
    t_threadId = 0;
    return id;
}

void TakeThreadId(uint32_t id)
{
    t_threadId = id;
}

// Only stands for the thread: nothing waits for the first one, which this is for.
void* DuplicateCurrentThread()
{
    auto* const thread = new Thread;
    thread->id = CurrentThreadId();
    return AsHandle(thread);
}

void* CreateGameThread(ThreadEntry entry, void* param, uint32_t* outThreadId)
{
    auto* const thread = new Thread;
    thread->entry = entry;
    thread->param = param;
    thread->id = ++s_lastThreadId;
    pthread_attr_t attributes;
    ::pthread_attr_init(&attributes);
    ::pthread_attr_setstacksize(&attributes, kStackBytes);
    ::pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    pthread_t native{};
    const bool isMade = ::pthread_create(&native, &attributes, RunThread, thread) == 0;
    ::pthread_attr_destroy(&attributes);
    if (outThreadId)
        *outThreadId = isMade ? thread->id : 0;
    if (isMade)
        return AsHandle(thread);
    delete thread;
    return nullptr;
}

void SetThreadProcessor(void*, uint32_t) {}  // only ever a wish, and the system chooses well
void SetThreadPriority(void*, int32_t) {}    // the game's threads have theirs from the start

void SetCurrentThreadPriority(int32_t priority)
{
    t_priority = priority;
    ApplyPriority(priority);
}

int32_t CurrentThreadPriority()
{
    return t_priority;
}

void ResumeGameThread(void* handle)
{
    auto* const thread = FromHandle<Thread>(handle);
    const std::lock_guard lock(thread->mutex);
    thread->isResumed = true;
    thread->changed.notify_all();
}

void WaitGameThread(void* handle)
{
    auto* const thread = FromHandle<Thread>(handle);
    std::unique_lock lock(thread->mutex);
    thread->changed.wait(lock, [&] { return thread->isOver; });
}

void CloseGameThread(void* handle)
{
    CloseNativeHandle(handle);
}

void YieldThread()
{
    ::sched_yield();
}

void SleepThread(uint32_t milliseconds)
{
    if (!milliseconds)
    {
        ::sched_yield();
        return;
    }
    timespec left = {static_cast<time_t>(milliseconds / 1000), static_cast<long>(milliseconds % 1000) * 1'000'000};
    while (::nanosleep(&left, &left) != 0) // a signal ends it early
    {
    }
}

void StartClock() {} // it's as exact as that anyway

uint32_t TickCount()
{
    return static_cast<uint32_t>(Nanoseconds(CLOCK_MONOTONIC) / 1'000'000);
}

int64_t QueryCounter()
{
    return Nanoseconds(CLOCK_MONOTONIC) / kNanosecondsPerCount;
}

int64_t QueryFrequency()
{
    return kCountsPerSecond;
}

uint64_t SystemTime()
{
    return static_cast<uint64_t>(Nanoseconds(CLOCK_REALTIME) / kNanosecondsPerCount) + kTicksTo1970;
}

uint64_t LocalTime()
{
    const time_t now = ::time(nullptr);
    tm local{};
    ::localtime_r(&now, &local);
    return SystemTime() + static_cast<uint64_t>(int64_t{local.tm_gmtoff} * kCountsPerSecond);
}

void FlushDenormals()
{
#if defined(__x86_64__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#elif defined(__aarch64__)
    constexpr uint64_t kFlushToZero = uint64_t{1} << 24;
    uint64_t control = 0;
    __asm__ volatile("mrs %0, fpcr" : "=r"(control));
    __asm__ volatile("msr fpcr, %0" : : "r"(control | kFlushToZero));
#endif
}

struct Event : NativeHandle
{
    Event(bool resetsItself_, bool isSignaled_) : resetsItself(resetsItself_), isSignaled(isSignaled_) {}

    // With the lock held.
    bool Take()
    {
        const bool was = isSignaled;
        isSignaled = isSignaled && !resetsItself;
        return was;
    }

    std::mutex mutex;
    std::condition_variable signaled;
    const bool resetsItself;
    bool isSignaled;
};

Event* CreateAutoResetEvent(bool signaled)
{
    return new Event(true, signaled);
}

Event* CreateManualResetEvent(bool signaled)
{
    return new Event(false, signaled);
}

void DestroyEvent(Event* event)
{
    delete event;
}

void SetEvent(Event* event)
{
    const std::lock_guard lock(event->mutex); // still held at the end, as whoever waits may destroy the event at once
    event->isSignaled = true;
    if (event->resetsItself)
        event->signaled.notify_one();
    else
        event->signaled.notify_all();
}

void ResetEvent(Event* event)
{
    const std::lock_guard lock(event->mutex);
    event->isSignaled = false;
}

void WaitEvent(Event* event)
{
    std::unique_lock lock(event->mutex);
    event->signaled.wait(lock, [&] { return event->Take(); });
}

bool TryWaitEvent(Event* event)
{
    const std::lock_guard lock(event->mutex);
    return event->Take();
}

bool WaitEventFor(Event* event, uint32_t milliseconds)
{
    constexpr uint32_t kForever = UINT32_MAX;
    if (milliseconds == kForever)
    {
        WaitEvent(event);
        return true;
    }
    std::unique_lock lock(event->mutex);
    return event->signaled.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return event->Take(); });
}

struct WaitTimer
{
};

WaitTimer* CreateWaitTimer()
{
    return new WaitTimer; // the event's own wait is exact enough
}

void DestroyWaitTimer(WaitTimer* timer)
{
    delete timer;
}

void WaitEventOrTimer(Event* event, WaitTimer*, int64_t time)
{
    if (time <= 0)
    {
        WaitEvent(event);
        return;
    }
    std::unique_lock lock(event->mutex);
    event->signaled.wait_for(lock, std::chrono::nanoseconds(time * kNanosecondsPerCount), [&] { return event->Take(); });
}

uint64_t FreeMemory()
{
#ifdef __APPLE__
    vm_statistics64_data_t statistics{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (::host_statistics64(::mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&statistics), &count) !=
        KERN_SUCCESS)
        return 0;
    return (uint64_t{statistics.free_count} + statistics.inactive_count) * static_cast<uint64_t>(::getpagesize());
#else
    uint64_t kilobytes = 0;
    if (std::FILE* const file = std::fopen("/proc/meminfo", "r"))
    {
        char line[128];
        while (std::fgets(line, sizeof(line), file))
        {
            unsigned long long value = 0;
            if (std::sscanf(line, "MemAvailable: %llu", &value) == 1)
                kilobytes = value;
        }
        std::fclose(file);
    }
    return kilobytes * 1024;
#endif
}

void EmptyPages(void* start, size_t size)
{
    static const uintptr_t page = static_cast<uintptr_t>(::getpagesize());
    const uintptr_t first = (reinterpret_cast<uintptr_t>(start) + page - 1) & ~(page - 1);
    const uintptr_t end = (reinterpret_cast<uintptr_t>(start) + size) & ~(page - 1);
    if (first >= end)
        return;
#ifdef __APPLE__
    ::madvise(reinterpret_cast<void*>(first), end - first, MADV_FREE);
#else
    ::madvise(reinterpret_cast<void*>(first), end - first, MADV_DONTNEED);
#endif
}

bool CloseNativeHandle(void* handle)
{
    if (!handle || handle == reinterpret_cast<void*>(~uintptr_t{0}))
        return false;
    static_cast<NativeHandle*>(handle)->Close();
    return true;
}
} // namespace platform
