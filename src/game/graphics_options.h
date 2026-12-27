#pragma once

#include <cstdint>

// The port's own graphics options, which the GRAPHICS page of the display settings lists. They're kept in
// user\graphics.json.
void GraphicsOptions_Load(); // before render::Start and Display_Init, which need the picture's size

int32_t GraphicsOptions_Count();
void GraphicsOptions_GetText(int32_t index, char16_t* text, int32_t size); // its name and value, and if that doesn't show
// Takes the option's next value, or the one before with a negative direction, and keeps it. They go round.
void GraphicsOptions_Step(int32_t index, int32_t direction);
