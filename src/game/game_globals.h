#pragma once

#include <cstdint>

namespace platform
{
struct Event;
}

// Globals Game_Init sets that several parts of the game share.

extern float g_redGamma;
extern float g_greenGamma;
extern float g_blueGamma;
extern float g_masterGamma;
extern float g_displayBrightness;
extern float g_displayContrast;

extern int32_t g_vibrationOffFlag;
extern uint32_t g_collectableBitCount; // sum of g_worldInfo[1..8].collectableCount
extern uint32_t g_progressBitCount;    // sum of kProgressSetSizes[1..5]

extern int32_t g_liveObjectCount;
extern int32_t dword_82DE8224;
extern int32_t dword_82DE8228;
extern int32_t g_isWidescreen;
extern const char* g_gameName; // "banjox"
