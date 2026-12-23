#pragma once

#include <cstdint>

extern uint8_t g_savingIconOpen;   // set while the saving icon's scene is open
extern int32_t g_savingIconHolds;  // keeps the icon open while set
extern float g_savingIconOpenTime; // Time_SinceStartup when the icon opened
extern int32_t g_savingIconScene;  // the icon's scene id, -1 when closed
extern char16_t g_saveGameInProgressText[128]; // 0x82DE9220, "savegameinprogress", read by Game_InitState
extern void* g_textDisplayClass;     // the TextDisplay_c class
extern void* g_textDisplayBaseClass; // the XuiScene class, with it

void SavingIcon_Update(); // 0x8228EC10, closes the icon once it's been up 3 seconds
void UsesStr_TextDisplay_c(); // 0x8255BAD0, puts g_saveGameInProgressText on the icon's scene
