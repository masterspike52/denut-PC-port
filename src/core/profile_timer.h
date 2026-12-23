#pragma once

#include <cstdint>

#include "core/thread_registry.h"

// One thread's timings, in performance counter ticks; 96 bytes on the Xbox.
struct ProfileTimerSlot
{
    int64_t total;
    uint32_t count;
    int64_t min = -1; // -1 until the first timing
    int64_t max;
    int64_t start; // counter ticks since boot when the outermost Begin ran
    int64_t last;
    uint8_t unk30[0x2C];
    int32_t depth; // 0x5C, nested Begins; only the outermost pair is timed
};

// A named timer with a slot per registered thread.
struct ProfileTimer
{
    const char* name = "";
    ProfileTimerSlot slots[kThreadSlotCount] = {};
};

extern int64_t g_profileTimerOverhead; // what a Begin/End pair costs; End takes it off every timing

void Profiler_Calibrate();                 // 0x8236C4C0
void ProfileTimer_Begin(ProfileTimer* timer); // 0x8236C648
void ProfileTimer_End(ProfileTimer* timer);   // 0x8236C6B0
