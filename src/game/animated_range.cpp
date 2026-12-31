#include "game/animated_range.h"

#include <cmath>

#include "core/frame_timer.h"
#include "game/level_shapes.h"

namespace
{
// The PowerPC fsel: b when a >= 0, else c (also for a NaN).
float Fsel(float a, float b, float c)
{
    return a >= 0.0f ? b : c;
}

// The value held to the bounds, with the Xbox's fsel pair.
float ClampToBounds(float value, float lower, float upper)
{
    return Fsel(value - upper, upper, Fsel(value - lower, value, lower));
}

// The speed is held to half the span per frame.
float SpeedLimit(const AnimatedRange* range)
{
    const int32_t rate = g_fiftyHzVideo && !g_forceSixtyHz ? 50 : 60;
    return static_cast<float>(rate) * 0.5f * (range->upperBound - range->lowerBound);
}

// A phase brought to [0, 2pi) by turns, rounding as the Xbox's fctid does after taking just under a half.
float WrapPhase(float phase)
{
    constexpr float kInvTwoPi = 0.15915494f;      // flt_82109928
    constexpr double kJustUnderHalf = 0.49999999; // dbl_82109918
    constexpr double kTwoPi = 6.2831854820251465; // dbl_82109930
    const float turns = phase * kInvTwoPi;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns) - kJustUnderHalf));
    return static_cast<float>((static_cast<double>(turns) - whole) * kTwoPi);
}
} // namespace

// 0x82366AE8. Past the upper bound: bounce back down, wrap round, or stop there.
void AnimatedRange_HandleOverMax(AnimatedRange* range)
{
    const float upper = range->upperBound;
    if (range->flags & kAnimatedRangeBounce)
    {
        range->current = upper - (range->current - upper);
        range->flags = (range->flags & ~3u) | kAnimatedRangeFalling;
        range->current = ClampToBounds(range->current, range->lowerBound, upper);
    }
    else if (range->flags & kAnimatedRangeWrap)
    {
        if (range->current > upper)
        {
            const float span = upper - range->lowerBound;
            do
                range->current -= span;
            while (range->current > range->upperBound);
        }
        range->current = ClampToBounds(range->current, range->lowerBound, upper);
    }
    else
    {
        range->flags &= kAnimatedRangeRising;
        range->current = upper;
    }
}

// 0x82366B90. Moves the value by the speed over the time, then handles going past a bound.
float AnimatedRange_Update(AnimatedRange* range, float time)
{
    const uint32_t flags = range->flags;
    if (flags & kAnimatedRangeFalling)
    {
        const float lower = range->lowerBound;
        range->current = range->current - range->speed * time;
        if (range->current >= lower)
            return range->current;
        if (flags & kAnimatedRangeBounce)
        {
            range->flags = (flags & ~3u) | kAnimatedRangeRising;
            range->current = lower - range->current + lower;
            range->current = ClampToBounds(range->current, lower, range->upperBound);
        }
        else if (flags & kAnimatedRangeWrap)
        {
            const float upper = range->upperBound;
            const float span = upper - lower;
            do
                range->current += span;
            while (range->current < range->lowerBound);
            range->current = ClampToBounds(range->current, lower, upper);
        }
        else
        {
            // Only the falling flag is kept, so the value stays at the lower bound.
            range->current = lower;
            range->flags = kAnimatedRangeFalling;
        }
    }
    else if (flags & kAnimatedRangeRising)
    {
        range->current = range->speed * time + range->current;
        if (range->current > range->upperBound)
            AnimatedRange_HandleOverMax(range);
    }
    return range->current;
}

// 0x82366C78. Sets the bounds in order, equal ones stopping it; then holds the value and the speed to them.
void AnimatedRange_SetBounds(AnimatedRange* range, float a, float b)
{
    if (!(a > b) && b > a)
    {
        range->lowerBound = a;
        range->upperBound = b;
    }
    else
    {
        if (!(a > b))
            range->flags &= ~3u;
        range->upperBound = a;
        range->lowerBound = b;
    }
    range->current = ClampToBounds(range->current, range->lowerBound, range->upperBound);
    const float limit = SpeedLimit(range);
    if (range->speed > limit)
        range->speed = limit;
}

// 0x82366D40. Sets the speed, held to half the span per frame.
void AnimatedRange_SetSpeed(AnimatedRange* range, float speed)
{
    range->speed = speed;
    const float limit = SpeedLimit(range);
    if (speed > limit)
        range->speed = limit;
}

// 0x82369E90. The values from the phases, then the phases moved on; every 11th update wraps them.
void SineOscillator3_Update(SineOscillator3* oscillator, float time)
{
    for (int32_t i = 0; i < 3; ++i)
        oscillator->values[i] = Math_PolynomialSin(oscillator->phases[i]) * oscillator->amplitudes[i] + oscillator->centres[i];
    const int32_t counter = oscillator->wrapCountdown--;
    for (int32_t i = 0; i < 3; ++i)
        oscillator->phases[i] = oscillator->speeds[i] * time + oscillator->phases[i];
    if (counter <= 0)
    {
        oscillator->wrapCountdown = 10;
        for (int32_t i = 0; i < 3; ++i)
            oscillator->phases[i] = WrapPhase(oscillator->phases[i]);
    }
}
