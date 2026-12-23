#pragma once

#include <cstdint>

constexpr uint32_t kAnimatedRangeRising = 0x1;
constexpr uint32_t kAnimatedRangeFalling = 0x2;
constexpr uint32_t kAnimatedRangeBounce = 0x4; // turns round at an end
constexpr uint32_t kAnimatedRangeWrap = 0x8;   // jumps to the other end

// A value moving between two bounds at a speed per second; 20 bytes on the Xbox.
struct AnimatedRange
{
    float lowerBound; // 0x00, the lower bound
    float upperBound; // 0x04, the upper bound
    float speed;      // 0x08, the speed
    float current;    // 0x0C, the value
    uint32_t flags;   // 0x10, kAnimatedRange flags
};

// Three sine waves, each a centre plus an amplitude times the sine of a phase that moves at its speed; 84 bytes
// on the Xbox, with the arrays 16 apart.
struct SineOscillator3
{
    float speeds[4];       // 0x00, the phases' speeds per second
    float phases[4];       // 0x10, the phases
    float centres[4];      // 0x20, the centres
    float amplitudes[4];   // 0x30, the amplitudes
    float values[4];       // 0x40, the values
    int32_t wrapCountdown; // 0x50, updates to the next phase wrap
};

void AnimatedRange_HandleOverMax(AnimatedRange* range);              // 0x82366AE8
float AnimatedRange_Update(AnimatedRange* range, float time);        // 0x82366B90, returns the value
void AnimatedRange_SetBounds(AnimatedRange* range, float a, float b); // 0x82366C78
void AnimatedRange_SetSpeed(AnimatedRange* range, float speed);      // 0x82366D40
void SineOscillator3_Update(SineOscillator3* oscillator, float time); // 0x82369E90
