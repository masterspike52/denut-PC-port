#pragma once

#include <cstdint>

extern int64_t g_bootTimestamp;       // 0x82E19958
extern int64_t g_frameTimer;          // 0x82E19960, counter frequency
extern int64_t g_lastElapsedCounter;  // 0x82E19918, counter ticks since boot at the last update
extern float g_rawFrameTime;          // 0x82E19910
extern float g_previousFrameTime;     // 0x82E19920
extern float g_frameTime;             // 0x82E19924, clamped to four frames
extern int32_t g_frameTicks;          // 0x82E19928, 300 Hz ticks in this frame
extern float g_frameTickRemainder;    // 0x82E1992C

// Together they pick the 50 Hz frame cap (first set, second clear); Engine_Init writes both.
extern int32_t g_fiftyHzVideo;
extern int32_t g_forceSixtyHz;

void Frame_UpdateTimer(); // 0x821C8420
float Time_SinceStartup(); // 0x82264530, in seconds

// Not in the original: the rates its fixed amounts per frame and per physics step were made for.
constexpr float kXboxFrameRate = 30.0f;
constexpr float kXboxFrameTime = 1.0f / kXboxFrameRate; // also how long a push that's given once lasts
constexpr float kXboxStepRate = 60.0f;

// What `seconds` of keeping `keep`, or of closing `share` of the way, `rate` times a second come to.
float Frame_KeepOver(float keep, float seconds, float rate = kXboxFrameRate);
float Frame_ShareOver(float share, float seconds, float rate = kXboxFrameRate);
