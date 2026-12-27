#pragma once

#include <cstdint>

using GameCallback = void (*)(intptr_t arg);

// Index 51 is the highest one written and World_Create calls 57, which stays null; thread slots (0-26) use slot + 19
// and slot + 25.
constexpr int kGameCallbackCount = 58;
constexpr int kCallbackThreadStart = 19;
constexpr int kCallbackThreadLoop = 25;

extern GameCallback g_gameCallbacks[kGameCallbackCount]; // 0x82E18508

bool Hooks_Call(int index, intptr_t arg); // 0x821DE9A8
