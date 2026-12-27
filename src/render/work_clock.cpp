#include "render/work_clock.h"

#include <algorithm>
#include <atomic>
#include <utility>

#include "platform/platform.h"

namespace render
{
namespace
{
struct WorkClock
{
    std::atomic<int64_t> begun{0};  // 0 while no thread has it
    std::atomic<int64_t> waited{0}; // up to the wait that goes on
    std::atomic<int64_t> waitsSince{0};
    int64_t taken = 0; // of the work so far
};

WorkClock g_clocks[kFrameThreads];
thread_local WorkClock* t_clock = nullptr;
thread_local uint32_t t_waits = 0; // one within another
} // namespace

void CountWork(FrameThread thread)
{
    t_clock = &g_clocks[static_cast<uint32_t>(thread)];
    t_clock->begun = platform::QueryCounter();
}

Waiting::Waiting()
{
    if (t_clock && !t_waits++)
        t_clock->waitsSince = platform::QueryCounter();
}

Waiting::~Waiting()
{
    if (t_clock && !--t_waits)
        t_clock->waited += platform::QueryCounter() - t_clock->waitsSince.exchange(0);
}

double TakeMostWork()
{
    int64_t most = 0;
    for (WorkClock& clock : g_clocks)
    {
        const int64_t begun = clock.begun;
        if (!begun)
            continue;
        const int64_t since = clock.waitsSince;
        const int64_t until = since ? since : platform::QueryCounter();
        const int64_t worked = until - begun - clock.waited;
        most = std::max(most, worked - std::exchange(clock.taken, worked));
    }
    return static_cast<double>(most) * 1000.0 / static_cast<double>(platform::QueryFrequency());
}
} // namespace render
