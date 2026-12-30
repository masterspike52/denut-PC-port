#include "platform/keyboard.h"

#include <iterator>
#include <mutex>

namespace platform::keyboard
{
namespace
{
constexpr const char* kNames[] = {
    "a",      "b",     "c",         "d",      "e",      "f",    "g",    "h",       "i",         "j",     "k",
    "l",      "m",     "n",         "o",      "p",      "q",    "r",    "s",       "t",         "u",     "v",
    "w",      "x",     "y",         "z",      "0",      "1",    "2",    "3",       "4",         "5",     "6",
    "7",      "8",     "9",         "f1",     "f2",     "f3",   "f4",   "f5",      "f6",        "f7",    "f8",
    "f9",     "f10",   "f11",       "f12",    "up",     "down", "left", "right",   "space",     "enter", "escape",
    "tab",    "shift", "ctrl",      "alt",    "insert", "home", "end",  "page_up", "page_down", "minus", "plus",
    "delete", "comma", "backspace", "period",
};
static_assert(std::size(kNames) <= kMostKeys);

struct State
{
    std::mutex lock;
    Keys held;
    Keys pressed;
    bool isWithheld = false;
};

State& TheState()
{
    static State state;
    return state;
}
} // namespace

size_t KeyCount()
{
    return std::size(kNames);
}

size_t Find(std::string_view name)
{
    for (size_t i = 0; i < std::size(kNames); ++i)
    {
        if (name == kNames[i])
            return i;
    }
    return kNoKey;
}

const char* Name(size_t key)
{
    return kNames[key];
}

void Note(size_t key, bool isDown)
{
    if (key >= std::size(kNames))
        return;
    State& state = TheState();
    std::lock_guard guard(state.lock);
    if (isDown && !state.held[key])
        state.pressed.set(key);
    state.held.set(key, isDown);
}

void LetGo()
{
    State& state = TheState();
    std::lock_guard guard(state.lock);
    state.held.reset();
}

void Take(Keys* held, Keys* pressed)
{
    State& state = TheState();
    std::lock_guard guard(state.lock);
    *held = state.isWithheld ? Keys() : state.held;
    *pressed = state.isWithheld ? Keys() : state.pressed;
    state.pressed.reset();
}

void Withhold(bool isWithheld)
{
    State& state = TheState();
    std::lock_guard guard(state.lock);
    state.isWithheld = isWithheld;
    state.pressed.reset();
}
} // namespace platform::keyboard
