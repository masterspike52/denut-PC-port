#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

#include "platform/storage.h"

namespace platform
{
namespace
{
struct DiskThread
{
    std::mutex lock;
    std::condition_variable wake;
    std::condition_variable idle;
    std::deque<std::function<void()>> queue; // the first is the one being done
    bool started = false;
};

// Never destroyed: the thread runs until the process ends.
DiskThread& TheDiskThread()
{
    static DiskThread& disk = *new DiskThread;
    return disk;
}

void Work()
{
    DiskThread& disk = TheDiskThread();
    std::unique_lock guard(disk.lock);
    for (;;)
    {
        disk.wake.wait(guard, [&] { return !disk.queue.empty(); });
        const std::function<void()> work = std::move(disk.queue.front());
        guard.unlock();
        work();
        guard.lock();
        disk.queue.pop_front();
        if (disk.queue.empty())
            disk.idle.notify_all();
    }
}
} // namespace

void DoOnDiskThread(std::function<void()> work)
{
    DiskThread& disk = TheDiskThread();
    {
        const std::lock_guard guard(disk.lock);
        disk.queue.push_back(std::move(work));
        if (!std::exchange(disk.started, true))
            std::thread(Work).detach();
    }
    disk.wake.notify_one();
}

void FinishDiskWork()
{
    DiskThread& disk = TheDiskThread();
    std::unique_lock guard(disk.lock);
    disk.idle.wait(guard, [&] { return disk.queue.empty(); });
}
} // namespace platform
