#pragma once

#include <cstddef>
#include <cstdint>

#include "platform/platform.h"

// The PC's controllers, numbered and named as XInput does it.
namespace platform::pads
{
constexpr uint32_t kMostPads = 4;
constexpr uint32_t kNoKeystroke = 4306; // ERROR_EMPTY
constexpr uint8_t kTriggerThreshold = 30;

// Of PadInput::buttons.
enum Button : uint16_t
{
    kUp = 0x1,
    kDown = 0x2,
    kLeft = 0x4,
    kRight = 0x8,
    kStart = 0x10,
    kBack = 0x20,
    kLeftThumb = 0x40,
    kRightThumb = 0x80,
    kLeftShoulder = 0x100,
    kRightShoulder = 0x200,
    kGuide = 0x400, // only of GetState: the game never gets it
    kA = 0x1000,
    kB = 0x2000,
    kX = 0x4000,
    kY = 0x8000,
};

// Of Keystroke::virtualKey. A stick's eight directions are in the order of its first and the ones after it.
enum Key : uint16_t
{
    kKeyA = 0x5800,
    kKeyB,
    kKeyX,
    kKeyY,
    kKeyRightShoulder,
    kKeyLeftShoulder,
    kKeyLeftTrigger,
    kKeyRightTrigger,
    kKeyUp = 0x5810,
    kKeyDown,
    kKeyLeft,
    kKeyRight,
    kKeyStart,
    kKeyBack,
    kKeyLeftThumb,
    kKeyRightThumb,
    kKeyLeftStickUp = 0x5820,
    kKeyLeftStickDown,
    kKeyLeftStickRight,
    kKeyLeftStickLeft,
    kKeyRightStickUp = 0x5830,
};

// Of Keystroke::flags.
constexpr uint16_t kPressed = 1;
constexpr uint16_t kReleased = 2;
constexpr uint16_t kRepeated = 4;

// Whose signs are on the buttons.
enum class Model : uint8_t
{
    Xbox,
    PlayStation3,
    PlayStation4,
    PlayStation5,
    Switch,
};

uint32_t GetState(uint32_t index, PadInput* state); // 0, or kPadNotConnected
Model ModelOf(uint32_t index);                      // Xbox when it isn't known
uint32_t SetVibration(uint32_t index, uint16_t left, uint16_t right);
uint32_t GetKeystroke(uint32_t index, Keystroke* keystroke); // the index can be kAnyUser

// Makes keystrokes of what a pad's state becomes. A key stays the same while it's held, for sticks until the direction
// changes.
class Keystrokes
{
public:
    bool Next(const PadInput& pad, Keystroke* keystroke); // what has changed since the last time, one key a call

private:
    static constexpr size_t kKeyCount = 18; // 14 buttons, the triggers and the sticks

    uint16_t m_held[kKeyCount]{};
    size_t m_last = 0;
    uint32_t m_repeatAt = 0; // of TickCount
};
} // namespace platform::pads
