#pragma once

#include <cstdint>
#include <vector>

// What the keyboard and the mouse do to the window, in order, for the guide over the game.
namespace platform::ui_input
{
enum class Kind : uint8_t
{
    Key,       // number is keyboard.h's
    Character, // number is a Unicode one
    MouseMove, // to x and y, in the window's pixels
    MouseButton, // number is 0 for the left one, 1 for the right one and 2 for the middle one
    MouseWheel,  // y is how many notches away from the player
    FocusLost,
};

struct Event
{
    Kind kind;
    bool isDown = false;
    uint32_t number = 0;
    float x = 0.0f;
    float y = 0.0f;
};

void Post(const Event& event);
std::vector<Event> Take(); // all since the last call

// Whether characters are wanted, for systems that only send them then or show a keyboard for it. In the window's file.
void WantText(bool isWanted);
} // namespace platform::ui_input
