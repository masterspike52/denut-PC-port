#pragma once

#include <cstdint>

struct GameWorld;
struct WorldLevel;

// A clock timers count down against; a world has one at 0xB28. Only its first 32 bytes are known.
struct WorldClock
{
    GameWorld* world; // 0x00, Script_CountDown doesn't count while its holds' second group is held
    float timeScale;  // 0x04, the time scale
    float replayTime; // 0x08, World_Update adds the scaled frame time to replayTime, time and renderTime in state 1
    float time;           // 0x0C
    float renderTime;     // 0x10
    int32_t lastFrame;  // 0x14, set to frameCount after World_Update counts it up
    int32_t frameCount; // 0x18, World_Update's frame count in state 1
    float stopTime; // 0x1C, time only runs while this isn't positive
};

// Counts a timer down by one scaled frame, stopping at zero; true once it reaches zero on this call.
bool WorldClock_CountDown(const WorldClock* clock, float* timer); // 0x82243308

// A level's time of day at 0x4A94, 36 bytes on the Xbox.
struct TimeOfDay
{
    WorldLevel* level; // 0x00, the level it's in
    GameWorld* world;          // 0x04, the world whose clock it runs on
    float seconds;             // 0x08, the time of day in seconds, below a day
    float lastSeconds;         // 0x0C, seconds before the last step
    float lastStep;            // 0x10, the last step
    float rate;                // 0x14, its seconds per world second
    const float* hourlyScales; // 0x18, 24 hourly scales of rate, or null
    int32_t isRunning;         // 0x1C, it only runs while set
    float minuteTimer;         // 0x20, a timer started again at 60 seconds each time it runs out
};

extern int32_t g_stopsTimeOfDayTimer; // while set minuteTimer isn't counted; nothing sets it

void WorldClock_AdvanceTimeOfDay(TimeOfDay* timeOfDay); // 0x821C9EB8
