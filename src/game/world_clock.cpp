#include "game/world_clock.h"

#include <bit>

#include "core/frame_timer.h"
#include "game/entity_math.h"
#include "game/worlds.h"

int32_t g_stopsTimeOfDayTimer = 0; // 0x82E19ED4

// 0x82243308
bool WorldClock_CountDown(const WorldClock* clock, float* timer)
{
    const float step = clock->stopTime <= 0.0f ? clock->timeScale * g_frameTime : 0.0f;
    // A timer whose bits are all zero is stopped; -0 still counts.
    if (std::bit_cast<uint32_t>(*timer) == 0)
        return false;
    const float left = *timer - step;
    *timer = -left >= 0.0f ? 0.0f : left;
    return *timer == 0.0f;
}

// 0x821C9EB8. Moves the time of day on by the world's step, scaled by the hour's value in hourlyScales, wrapping at a
// day. The Xbox hands the curve sample its own r4, which it doesn't read.
void WorldClock_AdvanceTimeOfDay(TimeOfDay* timeOfDay)
{
    constexpr float kDay = 86400.0f;           // flt_82109E98
    constexpr float kPerDay = 1.0f / 86400.0f; // flt_82109CA8
    constexpr uint32_t kHours = 24;
    float step = 0.0f;
    if (timeOfDay->isRunning)
    {
        const WorldClock& clock = timeOfDay->world->clock;
        const float worldStep = clock.stopTime > 0.0f ? 0.0f : clock.timeScale * g_frameTime;
        const float scaled = timeOfDay->rate * worldStep;
        const float scale = timeOfDay->hourlyScales
                                ? CatmullRom_SampleFloatArray(kHours, timeOfDay->hourlyScales, true, timeOfDay->lastSeconds * kPerDay)
                                : 1.0f;
        step = scale * scaled;
    }
    const float before = timeOfDay->seconds;
    timeOfDay->lastStep = step;
    timeOfDay->lastSeconds = before;
    timeOfDay->seconds = before + step;
    while (timeOfDay->seconds >= kDay)
        timeOfDay->seconds -= kDay;

    if (!g_stopsTimeOfDayTimer)
    {
        WorldClock_CountDown(&timeOfDay->world->clock, &timeOfDay->minuteTimer);
        if (timeOfDay->minuteTimer < 0.0001f)
            timeOfDay->minuteTimer = 60.0f;
    }
}
