#include "platform/pads.h"

#include <SDL3/SDL_gamepad.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <mutex>

#include "platform/main_thread_sdl.h"

namespace platform::pads
{
namespace
{
constexpr uint32_t kVibrationMs = 10'000; // it's asked for anew each time it changes, and may stay as it is for long

struct ButtonPair
{
    SDL_GamepadButton native;
    uint16_t button;
};
constexpr ButtonPair kButtons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, kA},
    {SDL_GAMEPAD_BUTTON_EAST, kB},
    {SDL_GAMEPAD_BUTTON_WEST, kX},
    {SDL_GAMEPAD_BUTTON_NORTH, kY},
    {SDL_GAMEPAD_BUTTON_BACK, kBack},
    {SDL_GAMEPAD_BUTTON_TOUCHPAD, kBack},
    {SDL_GAMEPAD_BUTTON_GUIDE, kGuide},
    {SDL_GAMEPAD_BUTTON_START, kStart},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, kLeftThumb},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, kRightThumb},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, kLeftShoulder},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kRightShoulder},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, kUp},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, kDown},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, kLeft},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, kRight},
};

// One of the four players' places.
struct Slot
{
    SDL_Gamepad* pad = nullptr;
    SDL_JoystickID id = 0;
    PadInput state{};
    uint16_t left = 0; // the motors
    uint16_t right = 0;
    Keystrokes keystrokes;
};

struct Pads
{
    std::mutex mutex;
    Slot slots[kMostPads];
};

Pads& ThePads()
{
    static auto* const pads = new Pads; // used to the very end
    return *pads;
}

Slot* Find(Pads& pads, SDL_JoystickID id)
{
    const auto isIt = [&](const Slot& slot) { return slot.pad && slot.id == id; };
    Slot* const found = std::find_if(std::begin(pads.slots), std::end(pads.slots), isIt);
    return found == std::end(pads.slots) ? nullptr : found;
}

PadInput Read(SDL_Gamepad* pad)
{
    PadInput state{};
    for (const ButtonPair& each : kButtons)
        state.buttons |= SDL_GetGamepadButton(pad, each.native) ? each.button : uint16_t{0};
    const auto axis = [&](SDL_GamepadAxis which) { return SDL_GetGamepadAxis(pad, which); };
    const auto upwards = [](int16_t value) { return static_cast<int16_t>(-1 - value); }; // the greatest is down in SDL
    const auto trigger = [](int16_t value) { return static_cast<uint8_t>(std::max<int16_t>(value, 0) >> 7); };
    state.leftTrigger = trigger(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER));
    state.rightTrigger = trigger(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
    state.thumbLX = axis(SDL_GAMEPAD_AXIS_LEFTX);
    state.thumbLY = upwards(axis(SDL_GAMEPAD_AXIS_LEFTY));
    state.thumbRX = axis(SDL_GAMEPAD_AXIS_RIGHTX);
    state.thumbRY = upwards(axis(SDL_GAMEPAD_AXIS_RIGHTY));
    return state;
}

void Update(Slot* slot)
{
    PadInput state = Read(slot->pad);
    state.packetNumber = slot->state.packetNumber;
    if (std::memcmp(&state, &slot->state, sizeof(state)) == 0)
        return;
    ++state.packetNumber;
    slot->state = state;
}

void Add(Pads& pads, SDL_JoystickID id)
{
    const auto isFree = [](const Slot& slot) { return !slot.pad; };
    Slot* const slot = std::find_if(std::begin(pads.slots), std::end(pads.slots), isFree);
    if (Find(pads, id) || slot == std::end(pads.slots))
        return;
    SDL_Gamepad* const pad = SDL_OpenGamepad(id);
    if (!pad)
        return;
    *slot = {};
    slot->pad = pad;
    slot->id = id;
    Update(slot);
}
} // namespace

void TakeEvent(const SDL_Event& event)
{
    if (event.type < SDL_EVENT_GAMEPAD_AXIS_MOTION || event.type > SDL_EVENT_GAMEPAD_UPDATE_COMPLETE)
        return;
    Pads& pads = ThePads();
    const std::lock_guard lock(pads.mutex);
    if (event.type == SDL_EVENT_GAMEPAD_ADDED)
    {
        Add(pads, event.gdevice.which);
        return;
    }
    Slot* const slot = Find(pads, event.gdevice.which); // all of these events have it at the same place
    if (!slot)
        return;
    if (event.type == SDL_EVENT_GAMEPAD_REMOVED)
    {
        SDL_CloseGamepad(slot->pad);
        *slot = {};
        return;
    }
    Update(slot);
}

uint32_t GetState(uint32_t index, PadInput* state)
{
    *state = {};
    if (index >= kMostPads)
        return kPadNotConnected;
    Pads& pads = ThePads();
    const std::lock_guard lock(pads.mutex);
    *state = pads.slots[index].state;
    return pads.slots[index].pad ? 0 : kPadNotConnected;
}

Model ModelOf(uint32_t index)
{
    Pads& pads = ThePads();
    const std::lock_guard lock(pads.mutex);
    switch (index < kMostPads ? SDL_GetGamepadType(pads.slots[index].pad) : SDL_GAMEPAD_TYPE_UNKNOWN)
    {
    case SDL_GAMEPAD_TYPE_PS3:
        return Model::PlayStation3;
    case SDL_GAMEPAD_TYPE_PS4:
        return Model::PlayStation4;
    case SDL_GAMEPAD_TYPE_PS5:
        return Model::PlayStation5;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
        return Model::Switch;
    default:
        return Model::Xbox;
    }
}

uint32_t SetVibration(uint32_t index, uint16_t left, uint16_t right)
{
    if (index >= kMostPads)
        return kPadNotConnected;
    Pads& pads = ThePads();
    const std::lock_guard lock(pads.mutex);
    Slot& slot = pads.slots[index];
    if (!slot.pad)
        return kPadNotConnected;
    if (slot.left != left || slot.right != right)
        SDL_RumbleGamepad(slot.pad, left, right, kVibrationMs);
    slot.left = left;
    slot.right = right;
    return 0;
}

uint32_t GetKeystroke(uint32_t index, Keystroke* keystroke)
{
    Pads& pads = ThePads();
    const std::lock_guard lock(pads.mutex);
    *keystroke = {};
    bool isConnected = false;
    for (uint32_t i = 0; i < kMostPads; ++i)
    {
        Slot& slot = pads.slots[i];
        if (!slot.pad || (index != kAnyUser && index != i))
            continue;
        isConnected = true;
        keystroke->userIndex = static_cast<uint8_t>(i);
        if (slot.keystrokes.Next(slot.state, keystroke))
            return 0;
    }
    return isConnected ? kNoKeystroke : kPadNotConnected;
}
} // namespace platform::pads
