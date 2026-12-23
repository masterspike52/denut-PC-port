#pragma once

#include <cstdint>

// The game's window. It has a thread of its own, so it answers however long a frame takes; closing it ends the process.
namespace platform
{
void* OpenGameWindow(const char* title, uint32_t width, uint32_t height); // a HWND, or null
void* GameWindow();                                                       // the same HWND, for windows it owns
void GameWindowSize(uint32_t* width, uint32_t* height);                   // of the inside; 0 when it's minimized
uint32_t DisplayRefreshRate();                                            // of the display the window is on, in Hz
bool ShowsFrameRate();                                                    // F3 turns it on and off

bool HasArgument(const char* argument); // on the command line
[[noreturn]] void FailWithMessage(const char* message);
void WaitUntilCounter(int64_t counter); // a QueryCounter value
}
