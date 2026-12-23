#include "core/frame_timer.h"

#include <cmath>

#include "platform/platform.h"

int64_t g_bootTimestamp;
int64_t g_frameTimer;
int64_t g_lastElapsedCounter;
float g_rawFrameTime;
float g_previousFrameTime;
float g_frameTime;
int32_t g_frameTicks;
float g_frameTickRemainder;

int32_t g_fiftyHzVideo; // 0x82E0BDA4
int32_t g_forceSixtyHz; // 0x82E0BDA8

namespace
{
constexpr float kMaxFramesPerUpdate = 4.0f; // 0x821089D8
constexpr float kTicksPerSecond = 300.0f;   // 0x820FF2DC
}

// 0x82264530
float Time_SinceStartup()
{
    const int64_t elapsed = platform::QueryCounter() - g_bootTimestamp;
    return static_cast<float>(static_cast<double>(elapsed) / static_cast<double>(g_frameTimer));
}

// 0x821C8420
void Frame_UpdateTimer()
{
    const bool fiftyHz = g_fiftyHzVideo && !g_forceSixtyHz;
    const float maxFrameTime = kMaxFramesPerUpdate / static_cast<float>(fiftyHz ? 50 : 60);

    const int64_t elapsed = platform::QueryCounter() - g_bootTimestamp;
    const int64_t delta = elapsed - g_lastElapsedCounter;
    g_lastElapsedCounter = elapsed;

    const float rawFrameTime = static_cast<float>(static_cast<double>(delta) / static_cast<double>(g_frameTimer));
    g_rawFrameTime = rawFrameTime;
    g_previousFrameTime = g_frameTime;

    float ticks;
    if (rawFrameTime <= maxFrameTime)
    {
        g_frameTime = rawFrameTime;
        ticks = rawFrameTime * kTicksPerSecond + g_frameTickRemainder;
    }
    else
    {
        g_frameTime = maxFrameTime;
        ticks = maxFrameTime * kTicksPerSecond + g_frameTickRemainder;
    }

    g_frameTicks = static_cast<int32_t>(ticks);
    g_frameTickRemainder = ticks - static_cast<float>(g_frameTicks);
}

float Frame_KeepOver(float keep, float seconds, float rate)
{
    return std::pow(keep, seconds * rate);
}

float Frame_ShareOver(float share, float seconds, float rate)
{
    return 1.0f - std::pow(1.0f - share, seconds * rate);
}
