#pragma once

#include <cstdint>

// The game's window. It has a thread of its own, so it answers however long a frame takes; closing it ends the process.
namespace platform
{
// A HWND, or null; hidden at first. The size is that of the inside, which keeps its shape if the display has less room.
void* OpenGameWindow(const char* title, uint32_t width, uint32_t height);
void ShowGameWindow(); // once it has a picture, so that it's never seen empty; only the first call does anything
// Gives it another size, in the middle of its display. One that fills the display takes it when it's a window again.
void ResizeGameWindow(uint32_t width, uint32_t height);
bool IsGameWindowFullScreen();
bool IsGameWindowDragged(); // by its border or title, so its size can change with every frame
void* GameWindow();                                                       // the same HWND, for windows it owns
void GameWindowSize(uint32_t* width, uint32_t* height);                   // of the inside; 0 when it's minimized
bool WindowSize(void* window, uint32_t* width, uint32_t* height);         // the same of any window, asked for anew
float MonitorAspect();                                                  // width over height, of the main one
uint32_t DisplayRefreshRate();                                            // of the display the window is on, in Hz
bool WaitForVerticalBlank();                                              // that display's next; false if it can't
bool ShowsFrameRate();                                                    // F3 turns it on and off

bool HasArgument(const char* argument); // on the command line
[[noreturn]] void FailWithMessage(const char* message);
void WaitUntilCounter(int64_t counter); // a QueryCounter value
}
