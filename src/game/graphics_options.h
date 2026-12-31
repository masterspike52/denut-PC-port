#pragma once

#include <cstdint>

// The port's own options, which the GRAPHICS and GAME SETTINGS pages of the display settings list. They're kept in
// user\graphics.json, but for the size of the speech, which is the player's own.
void GraphicsOptions_Load(); // before render::Start and Display_Init, which need the picture's size

enum class GraphicsPage : int32_t
{
    Options,
    Rtx,  // what rays are traced for, which the first page's last row opens
    Mods, // not of the graphics: game/mods_menu.h's, which the same list shows
    Game, // the GAME SETTINGS page of the display settings
};

const char16_t* GraphicsOptions_Title(GraphicsPage page);

int32_t GraphicsOptions_Count(GraphicsPage page);
bool GraphicsOptions_OpensRtx(GraphicsPage page, int32_t index);
// The row's name and value, and if that doesn't show.
void GraphicsOptions_GetText(GraphicsPage page, int32_t index, char16_t* text, int32_t size);
// Takes the option's next value, or the one before with a negative direction, and keeps it. They go round.
void GraphicsOptions_Step(GraphicsPage page, int32_t index, int32_t direction);
