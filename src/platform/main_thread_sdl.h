#pragma once

#include <functional>

#include <SDL3/SDL_events.h>

// The process's first thread, the only one that some systems let windows be used from.
namespace platform::sdl
{
bool HasStarted(); // waits for SDL's start; false when there's no display for windows
void OnMainThread(const std::function<void()>& work); // returns once it's done
} // namespace platform::sdl

// The game knows its thread by the id that the static constructors registered, but those ran on the first thread. So
// that one gives its id up, for the game's to take; it gets another if it's ever asked.
namespace platform
{
uint32_t GiveUpThreadId();
void TakeThreadId(uint32_t id);
} // namespace platform

namespace platform::pads
{
void TakeEvent(const SDL_Event& event);
}

namespace platform::system_ui
{
bool TakeEvent(const SDL_Event& event); // true when one of the system UI's panels has it, so the game doesn't
}
