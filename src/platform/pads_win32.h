#pragma once

#include <windows.h>
#include <xinput.h>

// XInput's functions, which also know PlayStation 4 and 5 controllers. Those count only while there's no XInput pad,
// since programs that make them look like Xbox pads leave the real ones visible.
namespace platform::pads
{
DWORD GetState(DWORD index, XINPUT_STATE* state);
DWORD SetVibration(DWORD index, XINPUT_VIBRATION vibration);
DWORD GetKeystroke(DWORD index, XINPUT_KEYSTROKE* keystroke); // the index can be XUSER_INDEX_ANY
} // namespace platform::pads
