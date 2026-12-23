#pragma once

#include <cstdint>

#include "core/math.h"

struct Array;

extern int32_t g_gameMode;  // current mode
extern int32_t g_isPadLost; // set while in mode 2
extern int32_t g_hasPadLeft;
extern int32_t g_gameplayPauseCount;
extern uint32_t g_activeModeBits; // bit 2 mirrors mode 2
extern int32_t g_lastLoadingPumpTime;
extern int32_t g_isLoadingPumping;
extern int32_t g_pauseBlockCount; // the game can't pause while anything is counted here, such as a cutscene or a load
extern int32_t g_gameplayState;   // 0x82E18124, 2 while the game is paused, 1 once it goes on
extern int32_t g_pauseRequests;   // 0x82E1812C
extern int32_t g_levelLoadState;  // 0x82E18134
extern int32_t g_pendingUnloads; // with g_pendingLoads, changed by the level request, load and unload code
extern int32_t g_pendingLoads;
extern int32_t g_loadSkipsFirstState; // a requested load starts at state 2 while set, else at state 1
extern int32_t g_isGameplayPaused; // 0x82E0B240, no pad rumbles while it's set

// 0x82E0B180, one per pad, 48 bytes on the Xbox: what the rumble effects ask of its motors.
struct RumbleMotors
{
    Vec4 position;     // 0x00, RumbleEffect_Apply fades the effects by distance from it
    int32_t isEnabled; // 0x10, Rumble_Update copies requestedLevels to sentLevels only while it's set
    uint8_t unk14[4];
    float requestedLevels[2]; // 0x18, the motor levels asked for this frame
    float sentLevels[2];      // 0x20, the motor levels sent
    uint16_t motorSpeeds[2];  // 0x28, the XInput motor speeds
    uint8_t unk2C[4];
};
constexpr int kRumblePads = 4;
extern RumbleMotors g_rumbleMotors[kRumblePads];
extern Array* g_rumbleEffects; // RumbleEffect elements, the playing rumble effects
extern int32_t g_canPauseGameplay;     // SystemUI_SetState only pauses the game while set

void Game_SetMode(int32_t mode); // 0x822852D8
void Gameplay_Pause();           // 0x822853A0
void Gameplay_Resume();          // 0x82285408
bool Game_ShouldEnterPadLost();  // 0x82285130, whether to go to mode 2
bool Game_ShouldLeavePadLost();  // 0x82285218
