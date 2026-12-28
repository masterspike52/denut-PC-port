#include "platform/pads.h"

#include <cmath>
#include <iterator>

namespace platform::pads
{
namespace
{
struct ButtonKey
{
    uint16_t button;
    uint16_t key;
};
constexpr ButtonKey kButtonKeys[] = {
    {kA, kKeyA},
    {kB, kKeyB},
    {kX, kKeyX},
    {kY, kKeyY},
    {kRightShoulder, kKeyRightShoulder},
    {kLeftShoulder, kKeyLeftShoulder},
    {kUp, kKeyUp},
    {kDown, kKeyDown},
    {kLeft, kKeyLeft},
    {kRight, kKeyRight},
    {kStart, kKeyStart},
    {kBack, kKeyBack},
    {kLeftThumb, kKeyLeftThumb},
    {kRightThumb, kKeyRightThumb},
};
constexpr size_t kButtonKeyCount = std::size(kButtonKeys);
// From right, counterclockwise: what to add to a stick's first key.
constexpr uint16_t kStickKeys[8] = {2, 5, 0, 4, 3, 7, 1, 6};
constexpr float kStickPressed = 16384.0f;
constexpr float kPi = 3.14159265f;
constexpr uint32_t kFirstRepeatMs = 400;
constexpr uint32_t kRepeatMs = 100;

uint16_t StickKey(int16_t x, int16_t y, uint16_t firstKey)
{
    const auto across = static_cast<float>(x);
    const auto up = static_cast<float>(y);
    if (std::hypot(across, up) < kStickPressed)
        return 0;
    const auto eighth = static_cast<int>(std::lround(std::atan2(up, across) * 4.0f / kPi));
    return static_cast<uint16_t>(firstKey + kStickKeys[eighth & 7]);
}
} // namespace

bool Keystrokes::Next(const PadInput& pad, Keystroke* keystroke)
{
    static_assert(kKeyCount == kButtonKeyCount + 4);
    uint16_t keys[kKeyCount] = {};
    for (size_t i = 0; i < kButtonKeyCount; ++i)
        keys[i] = pad.buttons & kButtonKeys[i].button ? kButtonKeys[i].key : uint16_t{0};
    keys[kButtonKeyCount] = pad.leftTrigger > kTriggerThreshold ? uint16_t{kKeyLeftTrigger} : uint16_t{0};
    keys[kButtonKeyCount + 1] = pad.rightTrigger > kTriggerThreshold ? uint16_t{kKeyRightTrigger} : uint16_t{0};
    keys[kButtonKeyCount + 2] = StickKey(pad.thumbLX, pad.thumbLY, kKeyLeftStickUp);
    keys[kButtonKeyCount + 3] = StickKey(pad.thumbRX, pad.thumbRY, kKeyRightStickUp);

    const uint32_t now = TickCount();
    for (size_t i = 0; i < kKeyCount; ++i)
    {
        uint16_t& held = m_held[i];
        if (held == keys[i])
            continue;
        const bool isRelease = held != 0;
        keystroke->virtualKey = isRelease ? held : keys[i];
        keystroke->flags = isRelease ? kReleased : kPressed;
        held = isRelease ? uint16_t{0} : keys[i];
        if (!isRelease)
        {
            m_last = i;
            m_repeatAt = now + kFirstRepeatMs;
        }
        return true;
    }
    if (!m_held[m_last] || static_cast<int32_t>(now - m_repeatAt) < 0)
        return false;
    keystroke->virtualKey = m_held[m_last];
    keystroke->flags = kPressed | kRepeated;
    m_repeatAt = now + kRepeatMs;
    return true;
}
} // namespace platform::pads
