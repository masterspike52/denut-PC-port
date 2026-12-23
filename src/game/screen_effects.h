#pragma once

#include <cstdint>

#include "core/math.h"

// The screen colour fade; colours are 0xRRGGBBAA.
inline constexpr uint32_t kOpaqueBlack = 0x000000FF; // 0x82104AB0, opaque black
extern Vec4 g_screenFadeColour;         // the fade's colour this frame, as floats
extern uint32_t g_screenFadeEndColour;   // the colour it reaches once half its time has run
extern uint32_t g_screenFadeBaseColour;  // the colour it starts and ends at
extern uint32_t g_screenFadeFirstColour; // the colour it heads for in its first half
extern float g_screenFadeDuration;       // its length
extern float g_screenFadeTimeLeft;       // its time left; negative ends it at once with g_screenFadeEndColour
extern int32_t g_screenFadeRunning;      // set while it runs
extern int32_t g_screenFadeShown;        // set while g_screenFadeColour is to be drawn

// Two values blended over a time, from g_screenBlendFirstFrom to g_screenBlendFirstTo and from
// g_screenBlendSecondFrom to g_screenBlendSecondTo.
extern float g_screenBlendDuration; // the blend's length
extern float g_screenBlendTimeLeft; // its time left; negative jumps to the starting values and ends it
extern float g_screenBlendFirstFrom;
extern float g_screenBlendFirstTo;
extern float g_screenBlendFirst; // the first value this frame
extern float g_screenBlendSecondFrom;
extern float g_screenBlendSecondTo;
extern float g_screenBlendSecond;    // the second value this frame
extern int32_t g_screenBlendHolds;   // keeps the blend running once its time is up
extern int32_t g_screenBlendRunning; // set while it runs
extern int32_t g_screenBlendShown;   // set while g_screenBlendFirst and g_screenBlendSecond are live

uint32_t ScreenEffects_LerpColor(uint32_t a, uint32_t b, float t); // 0x82366708, a at t = 1, b at t = 0
void ScreenEffects_Update();                                        // 0x8226E318
