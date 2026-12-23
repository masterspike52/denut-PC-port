#pragma once

#include <cstdint>

#include "core/inline_array.h"

struct ModelInstance;

using DelayedCallFn = void (*)(intptr_t arg);

// Runs fn(arg) once framesLeft counts down to zero, then clears the entry.
struct DelayedCall
{
    int32_t framesLeft;
    intptr_t arg;
    DelayedCallFn fn;
};

constexpr int kDelayedCallCount = 20;

// Element type of g_delayedReleases; DelayedRelease_Schedule (0x822E2588) adds them.
struct DelayedRelease
{
    ModelInstance* object;
    int32_t framesLeft;
};

extern int32_t g_startupPhase;               // 0x82DE821C
extern uint32_t g_frameCount;                // 0x82DE89F0
extern uint32_t g_framesSinceWorldDestroy;
extern float g_rawElapsedTime;
extern DelayedCall g_delayedCalls[kDelayedCallCount]; // 0x82DE89FC
extern InlineArray g_delayedReleases;        // 0x82DEB84C
extern int32_t g_frameCountdownEnabled;      // 0x82E1A0A0
extern int32_t g_frameCountdown;             // 0x82E1A0A4

int GameMain();   // 0x821CB068
bool Game_Tick(); // 0x821DE810
