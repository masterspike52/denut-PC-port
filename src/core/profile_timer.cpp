#include "core/profile_timer.h"

#include "core/frame_timer.h"
#include "platform/platform.h"

int64_t g_profileTimerOverhead; // 0x82E19950

namespace
{
constexpr int32_t kCalibrationPairs = 1000;
constexpr double kPerPair = 0.001; // 0x821098D0

ProfileTimerSlot& CurrentSlot(ProfileTimer* timer)
{
    return timer->slots[ThreadRegistry_GetSlot(platform::CurrentThreadId())];
}

// The Xbox reads the totals through a float.
int64_t ThroughFloat(int64_t value)
{
    return static_cast<int64_t>(static_cast<float>(value));
}
} // namespace

// 0x8236C4C0. Times one pair, then 1000 pairs nested in an outer pair; what is left over is their own cost.
void Profiler_Calibrate()
{
    ProfileTimer outer;
    ProfileTimer inner;

    ProfileTimer_Begin(&outer);
    ProfileTimer_End(&outer);
    ProfileTimerSlot& outerSlot = CurrentSlot(&outer);
    const int64_t onePair = ThroughFloat(outerSlot.total);

    outerSlot.count = 0;
    outerSlot.min = -1;
    outerSlot.max = 0;
    outerSlot.total = 0;
    ProfileTimer_Begin(&outer);
    for (int32_t i = 0; i < kCalibrationPairs; ++i)
    {
        ProfileTimer_Begin(&inner);
        ProfileTimer_End(&inner);
    }
    ProfileTimer_End(&outer);

    const int64_t overhead = ThroughFloat(outerSlot.total) - ThroughFloat(CurrentSlot(&inner).total) - onePair;
    g_profileTimerOverhead = static_cast<int64_t>(static_cast<double>(overhead) * kPerPair);
}

// 0x8236C648
void ProfileTimer_Begin(ProfileTimer* timer)
{
    ProfileTimerSlot& slot = CurrentSlot(timer);
    if (++slot.depth == 1)
        slot.start = platform::QueryCounter() - g_bootTimestamp;
}

// 0x8236C6B0
void ProfileTimer_End(ProfileTimer* timer)
{
    ProfileTimerSlot& slot = CurrentSlot(timer);
    if (--slot.depth > 0)
        return;

    int64_t elapsed = platform::QueryCounter() - slot.start - g_bootTimestamp - g_profileTimerOverhead;
    if (elapsed < 0)
        elapsed = 0;
    slot.last = elapsed;
    slot.total += elapsed;
    if (elapsed > slot.max)
        slot.max = elapsed;
    if (elapsed < slot.min || slot.min == -1)
        slot.min = elapsed;
    ++slot.count;
}
