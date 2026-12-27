#include "render/draw_queue.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "platform/platform.h"
#include "render/spin.h"
#include "render/work_clock.h"

namespace render
{
namespace
{
thread_local bool t_isDrawThread = false;

class DrawQueue
{
public:
    void Start(void (*between)())
    {
        m_between = between;
        m_isStarted = true;
        std::thread([this] { Work(); }).detach();
    }

    uint64_t Post(Job job)
    {
        if (!m_isStarted || t_isDrawThread)
        {
            job();
            return 0;
        }
        uint64_t number = 0;
        bool wakes = false;
        {
            const std::lock_guard lock(m_mutex);
            m_jobs.push_back(std::move(job));
            number = ++m_posted;
            wakes = m_isAsleep;
        }
        if (wakes)
            m_came.notify_one();
        return number;
    }

    void Wait(uint64_t job)
    {
        if (t_isDrawThread || m_done >= job)
            return;
        const Waiting waiting;
        SpinUntil([&] { return m_done >= job; });
        if (m_done >= job)
            return;
        std::unique_lock lock(m_doneMutex);
        for (;;)
        {
            // Asked for before looking, and the draw thread looks after it's done, so one of them always sees the other.
            m_wanted = std::min<uint64_t>(m_wanted, job);
            if (m_done >= job)
                return;
            m_wasDone.wait(lock);
        }
    }

    uint64_t Posted() const { return m_posted; }
    uint64_t Done() const { return m_done; }

private:
    [[noreturn]] void Work()
    {
        t_isDrawThread = true;
        platform::SetCurrentThreadPriority(platform::kGamePriority);
        CountWork(FrameThread::Draw);
        std::vector<Job> jobs;
        for (;;)
        {
            {
                const Waiting waiting;
                SpinUntil([&] { return m_posted != m_done; });
                std::unique_lock lock(m_mutex);
                m_isAsleep = true;
                m_came.wait(lock, [&] { return !m_jobs.empty(); });
                m_isAsleep = false;
                jobs.swap(m_jobs);
            }
            for (Job& job : jobs)
            {
                m_between();
                job();
                job = nullptr;
                CountDone();
            }
            jobs.clear();
            m_between();
        }
    }

    void CountDone()
    {
        const uint64_t done = ++m_done;
        if (done < m_wanted)
            return;
        {
            const std::lock_guard lock(m_doneMutex);
            m_wanted = UINT64_MAX; // those who still wait ask again
        }
        m_wasDone.notify_all();
    }

    void (*m_between)() = nullptr;
    std::atomic<bool> m_isStarted{false};

    std::mutex m_mutex; // for the next three
    std::vector<Job> m_jobs;
    bool m_isAsleep = false;
    std::atomic<uint64_t> m_posted{0}; // read without it
    std::condition_variable m_came;

    std::atomic<uint64_t> m_done{0};
    std::atomic<uint64_t> m_wanted{UINT64_MAX}; // the first job that someone waits for
    std::mutex m_doneMutex;
    std::condition_variable m_wasDone;
};

// Never destroyed, as its thread never ends.
DrawQueue& Queue()
{
    static DrawQueue* const queue = new DrawQueue;
    return *queue;
}
} // namespace

void StartDrawThread(void (*between)())
{
    Queue().Start(between);
}

uint64_t PostJob(Job job)
{
    return Queue().Post(std::move(job));
}

uint64_t LastJob()
{
    return Queue().Posted();
}

uint64_t DoneJobs()
{
    return Queue().Done();
}

void WaitForJob(uint64_t job)
{
    Queue().Wait(job);
}

void WaitForDraws()
{
    WaitForJob(LastJob());
}

void RunJob(const Job& job)
{
    WaitForJob(PostJob(job));
}
} // namespace render
