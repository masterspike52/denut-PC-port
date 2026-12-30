#include <cmath>
#include <string_view>

#include "game/engine.h"
#include "game/input.h"
#include "game/profiles.h"
#include "game/session.h"
#include "platform/keyboard.h"
#include "scripting/script_game.h"
#include "scripting/script_lua.h"

namespace scripting
{
namespace
{
struct Button
{
    const char* name;
    uint32_t bit; // PadSample::buttons
};
constexpr Button kButtons[] = {
    {"a", 0x1000},          {"b", 0x2000},           {"x", 0x4000},     {"y", 0x8000},
    {"left_bumper", 0x100}, {"right_bumper", 0x200}, {"back", 0x20},    {"start", 0x10},
    {"up", 0x1},            {"down", 0x2},           {"left", 0x4},     {"right", 0x8},
    {"left_stick", 0x40},   {"right_stick", 0x80},   {"left_trigger", 0x10000}, {"right_trigger", 0x20000},
};

struct Buttons
{
    uint32_t held;
    uint32_t pressed;
    uint32_t released;
};
Buttons s_buttons;
platform::keyboard::Keys s_keys;
platform::keyboard::Keys s_pressedKeys;
platform::keyboard::Keys s_releasedKeys;

// The first player's, or before there's one the first that's there.
const PadSample* LatestSample()
{
    int32_t pad = 0;
    if (g_session.hasFirstPlayer && g_session.players[0])
    {
        pad = g_session.players[0]->padIndex;
    }
    else
    {
        while (pad < kPadCount && !(g_connectedPads >> pad & 1))
            ++pad;
    }
    if (pad < 0 || pad >= kPadCount || !g_controllerPads[pad] || !(g_connectedPads >> pad & 1))
        return nullptr;
    const PadState& state = g_controllerPads[pad]->padState;
    return &state.samples[state.latestIndex];
}

uint32_t CheckButton(lua_State* state)
{
    const std::string_view name = CheckText(state, 1);
    for (const Button& button : kButtons)
    {
        if (button.name == name)
            return button.bit;
    }
    luaL_error(state, "a pad has no button '%s'", lua_tostring(state, 1));
    return 0;
}

template <uint32_t Buttons::*kWhich>
int TestButton(lua_State* state)
{
    lua_pushboolean(state, (s_buttons.*kWhich & CheckButton(state)) != 0);
    return 1;
}

int PadConnected(lua_State* state)
{
    lua_pushboolean(state, LatestSample() != nullptr);
    return 1;
}

int Stick(lua_State* state)
{
    static const char* const kSides[] = {"left", "right", nullptr};
    const int side = luaL_checkoption(state, 1, "left", kSides);
    const PadSample* const sample = LatestSample();
    lua_pushnumber(state, sample ? (side ? sample->rightX : sample->leftX) : 0.0f);
    lua_pushnumber(state, sample ? (side ? sample->rightY : sample->leftY) : 0.0f);
    return 2;
}

int Trigger(lua_State* state)
{
    static const char* const kSides[] = {"left", "right", nullptr};
    const int side = luaL_checkoption(state, 1, nullptr, kSides);
    const PadSample* const sample = LatestSample();
    lua_pushnumber(state, sample ? (side ? sample->rightTrigger : sample->leftTrigger) : 0.0f);
    return 1;
}

size_t CheckKey(lua_State* state)
{
    const size_t key = platform::keyboard::Find(CheckText(state, 1));
    if (key == platform::keyboard::kNoKey)
        luaL_error(state, "there is no key '%s'", lua_tostring(state, 1));
    return key;
}

template <platform::keyboard::Keys* kKeys>
int TestKey(lua_State* state)
{
    lua_pushboolean(state, kKeys->test(CheckKey(state)));
    return 1;
}

constexpr Property kPadProperties[] = {{"connected", PadConnected, nullptr}, {}};
constexpr luaL_Reg kPadFunctions[] = {
    {"down", TestButton<&Buttons::held>},
    {"pressed", TestButton<&Buttons::pressed>},
    {"released", TestButton<&Buttons::released>},
    {"stick", Stick},
    {"trigger", Trigger},
    {nullptr, nullptr},
};
constexpr Property kNoProperties[] = {{}};
constexpr luaL_Reg kKeyFunctions[] = {
    {"down", TestKey<&s_keys>},
    {"pressed", TestKey<&s_pressedKeys>},
    {"released", TestKey<&s_releasedKeys>},
    {nullptr, nullptr},
};
} // namespace

void Input_Take()
{
    const PadSample* const sample = LatestSample();
    const uint32_t held = sample ? sample->buttons : 0;
    s_buttons = {held, held & ~s_buttons.held, s_buttons.held & ~held};
    const platform::keyboard::Keys before = s_keys;
    platform::keyboard::Take(&s_keys, &s_pressedKeys);
    s_releasedKeys = (before | s_pressedKeys) & ~s_keys;
}

int32_t Input_PressedButtons(const char** names, int32_t most)
{
    int32_t count = 0;
    for (const Button& button : kButtons)
    {
        if ((s_buttons.pressed & button.bit) && count < most)
            names[count++] = button.name;
    }
    return count;
}

int32_t Input_PressedKeys(const char** names, int32_t most)
{
    int32_t count = 0;
    for (size_t key = 0; key < platform::keyboard::KeyCount() && s_pressedKeys.any(); ++key)
    {
        if (s_pressedKeys[key] && count < most)
            names[count++] = platform::keyboard::Name(key);
    }
    return count;
}

void OpenPad(lua_State* state)
{
    PushSpace(state, kPadProperties, kPadFunctions, "denut.pad");
}

void OpenKeys(lua_State* state)
{
    PushSpace(state, kNoProperties, kKeyFunctions, "denut.keys");
}
} // namespace scripting
