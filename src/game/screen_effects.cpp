#include "game/screen_effects.h"

#include "game/entity_math.h"
#include "game/game_mode.h"
#include "game/level_shapes.h"
#include "game/world_clock.h"
#include "game/worlds.h"

Vec4 g_screenFadeColour;          // 0x82DEFD40
uint32_t g_screenFadeEndColour;   // 0x82DEFD50
uint32_t g_screenFadeBaseColour;  // 0x82DEFD54
uint32_t g_screenFadeFirstColour; // 0x82DEFD58
float g_screenFadeDuration;       // 0x82DEFD5C
float g_screenFadeTimeLeft;       // 0x82DEFD60
int32_t g_screenFadeRunning;      // 0x82DEFD64
int32_t g_screenFadeShown;        // 0x82DEFD68
float g_screenBlendDuration;      // 0x82DEFD70
float g_screenBlendTimeLeft;      // 0x82DEFD74
float g_screenBlendFirstFrom;     // 0x82DEFD78
float g_screenBlendFirstTo;       // 0x82DEFD7C
float g_screenBlendFirst;         // 0x82DEFD80
float g_screenBlendSecondFrom;    // 0x82DEFD84
float g_screenBlendSecondTo;      // 0x82DEFD88
float g_screenBlendSecond;        // 0x82DEFD8C
int32_t g_screenBlendHolds;       // 0x82DEFD90
int32_t g_screenBlendRunning;     // 0x82DEFD94
int32_t g_screenBlendShown;       // 0x82DEFD98

namespace
{
// The XMLoadColor of a 0xRRGGBBAA colour.
Vec4 LoadColor(uint32_t color)
{
    return {static_cast<float>(color >> 24) / 255.0f, static_cast<float>((color >> 16) & 0xFF) / 255.0f,
            static_cast<float>((color >> 8) & 0xFF) / 255.0f, static_cast<float>(color & 0xFF) / 255.0f};
}

// The fsel pair: below 0 or NaN gives 0, from 255 up gives 255.
uint32_t ClampChannel(float value)
{
    const float low = value >= 0.0f ? value : 0.0f;
    const float clamped = low - 255.0f >= 0.0f ? 255.0f : low;
    return static_cast<uint8_t>(static_cast<int64_t>(clamped));
}
} // namespace

// 0x82366708
uint32_t ScreenEffects_LerpColor(uint32_t a, uint32_t b, float t)
{
    const float u = 1.0f - t;
    uint32_t result = 0;
    for (int32_t shift = 24; shift >= 0; shift -= 8)
    {
        const float from = static_cast<float>((a >> shift) & 0xFF);
        const float to = static_cast<float>((b >> shift) & 0xFF);
        result |= ClampChannel(to * u + from * t) << shift;
    }
    return result;
}

// 0x8226E318. Runs the colour fade and the value blend on the world's clock.
void ScreenEffects_Update()
{
    constexpr float kPi = 0x1.921FB6p+1f; // flt_82109804
    WorldSlot* slot = g_currentWorldSlot;
    if (g_screenFadeRunning)
    {
        GameWorld* world = slot ? slot->world : nullptr;
        if (!(g_screenFadeTimeLeft >= 0.0f))
        {
            const uint32_t color = g_screenFadeEndColour;
            g_screenFadeDuration = 0.0f;
            g_screenFadeTimeLeft = 0.0f;
            g_screenFadeBaseColour = 255;
            g_screenFadeEndColour = kOpaqueBlack;
            g_screenFadeFirstColour = kOpaqueBlack;
            g_screenFadeRunning = 0;
            g_screenFadeShown = 1;
            g_screenFadeColour = LoadColor(color);
        }
        else if (world && WorldClock_CountDown(&world->clock, &g_screenFadeTimeLeft))
        {
            g_screenFadeDuration = 0.0f;
            g_screenFadeTimeLeft = 0.0f;
            g_screenFadeBaseColour = 255;
            g_screenFadeRunning = 0;
            g_screenFadeShown = 0;
            g_screenFadeColour = Vec4{};
            g_screenFadeEndColour = kOpaqueBlack;
            g_screenFadeFirstColour = kOpaqueBlack;
        }
        else
        {
            // A sine arch over the fade: the target switches halfway, where the arch peaks.
            const float arch = Math_PolynomialSin(Math_Remap(g_screenFadeTimeLeft, g_screenFadeDuration, 0.0f, 0.0f, kPi));
            const uint32_t target = g_screenFadeTimeLeft >= g_screenFadeDuration * 0.5f ? g_screenFadeFirstColour : g_screenFadeEndColour;
            const uint32_t color = ScreenEffects_LerpColor(g_screenFadeBaseColour, target, arch);
            g_screenFadeShown = 1;
            g_screenFadeColour = LoadColor(color);
            slot = g_currentWorldSlot;
        }
    }

    if (!g_screenBlendRunning)
        return;
    float time = g_screenBlendTimeLeft;
    if (!(time >= 0.0f))
    {
        const float first = g_screenBlendFirstFrom;
        const float second = g_screenBlendSecondFrom;
        g_screenBlendFirstFrom = 0.0f;
        g_screenBlendFirstTo = 0.0f;
        g_screenBlendRunning = 0;
        g_screenBlendSecondFrom = 0.0f;
        g_screenBlendHolds = 0;
        g_screenBlendSecondTo = 0.0f;
        g_screenBlendShown = 1;
        g_screenBlendDuration = 0.0f;
        g_screenBlendTimeLeft = 0.0f;
        g_screenBlendFirst = first;
        g_screenBlendSecond = second;
        return;
    }

    bool blend = g_levelLoadState == 1;
    if (!blend && time != 0.0f)
    {
        // The Xbox passes the clock of a null world here too, reading near address 0xB28.
        GameWorld* world = slot ? slot->world : nullptr;
        const bool done = WorldClock_CountDown(&world->clock, &g_screenBlendTimeLeft);
        time = g_screenBlendTimeLeft;
        blend = !done;
    }
    if (blend || g_screenBlendHolds)
    {
        g_screenBlendShown = 1;
        g_screenBlendFirst = Math_Remap(time, g_screenBlendDuration, 0.0f, g_screenBlendFirstFrom, g_screenBlendFirstTo);
        g_screenBlendSecond = Math_Remap(time, g_screenBlendDuration, 0.0f, g_screenBlendSecondFrom, g_screenBlendSecondTo);
        return;
    }
    g_screenBlendFirstFrom = 0.0f;
    g_screenBlendFirstTo = 0.0f;
    g_screenBlendFirst = 0.0f;
    g_screenBlendRunning = 0;
    g_screenBlendSecondFrom = 0.0f;
    g_screenBlendShown = 0;
    g_screenBlendSecondTo = 0.0f;
    g_screenBlendHolds = 0;
    g_screenBlendSecond = 0.0f;
    g_screenBlendDuration = 0.0f;
    g_screenBlendTimeLeft = 0.0f;
}
