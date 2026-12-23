#include "platform/pads_win32.h"

#include <cfgmgr32.h>
#include <hidsdi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace platform::pads
{
namespace
{
constexpr USHORT kSony = 0x054C;
constexpr USHORT kDualSense = 0x0CE6;
constexpr USHORT kDualSenseEdge = 0x0DF2;
constexpr USHORT kDualShock4[] = {0x05C4, 0x09CC, 0x0BA0}; // the last is its wireless adapter
constexpr USAGE kGenericDesktop = 1;
constexpr USAGE kGamepad = 5;
constexpr USHORT kUsbReportSize = 64; // over Bluetooth they are longer
constexpr auto kSearchInterval = std::chrono::seconds(2);

constexpr uint8_t kPlainReport = 0x01;
constexpr uint8_t kDualShockFullReport = 0x11;
constexpr uint8_t kDualSenseFullReport = 0x31;
constexpr uint8_t kCalibrationReport = 0x05; // asking for it makes them send full reports over Bluetooth
constexpr DWORD kCalibrationSize = 41;
constexpr size_t kBluetoothOutputSize = 78; // of which the last four bytes are a checksum

constexpr uint8_t kTouchpadClick = 2;
constexpr WORD kShoulderButtons[8] = {XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0,
                                      XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB,
                                      XINPUT_GAMEPAD_RIGHT_THUMB}; // the two in the middle are the triggers
constexpr WORD kFaceButtons[4] = {XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_Y};
constexpr WORD kUp = XINPUT_GAMEPAD_DPAD_UP;
constexpr WORD kDown = XINPUT_GAMEPAD_DPAD_DOWN;
constexpr WORD kLeft = XINPUT_GAMEPAD_DPAD_LEFT;
constexpr WORD kRight = XINPUT_GAMEPAD_DPAD_RIGHT;
constexpr WORD kDirections[8] = {kUp, kUp | kRight, kRight, kDown | kRight, kDown, kDown | kLeft, kLeft, kUp | kLeft};

struct ButtonKey
{
    WORD button;
    WORD key;
};
constexpr ButtonKey kButtonKeys[] = {
    {XINPUT_GAMEPAD_A, VK_PAD_A},
    {XINPUT_GAMEPAD_B, VK_PAD_B},
    {XINPUT_GAMEPAD_X, VK_PAD_X},
    {XINPUT_GAMEPAD_Y, VK_PAD_Y},
    {XINPUT_GAMEPAD_RIGHT_SHOULDER, VK_PAD_RSHOULDER},
    {XINPUT_GAMEPAD_LEFT_SHOULDER, VK_PAD_LSHOULDER},
    {XINPUT_GAMEPAD_DPAD_UP, VK_PAD_DPAD_UP},
    {XINPUT_GAMEPAD_DPAD_DOWN, VK_PAD_DPAD_DOWN},
    {XINPUT_GAMEPAD_DPAD_LEFT, VK_PAD_DPAD_LEFT},
    {XINPUT_GAMEPAD_DPAD_RIGHT, VK_PAD_DPAD_RIGHT},
    {XINPUT_GAMEPAD_START, VK_PAD_START},
    {XINPUT_GAMEPAD_BACK, VK_PAD_BACK},
    {XINPUT_GAMEPAD_LEFT_THUMB, VK_PAD_LTHUMB_PRESS},
    {XINPUT_GAMEPAD_RIGHT_THUMB, VK_PAD_RTHUMB_PRESS},
};
// From right, counterclockwise.
constexpr WORD kLeftStickKeys[8] = {VK_PAD_LTHUMB_RIGHT, VK_PAD_LTHUMB_UPRIGHT, VK_PAD_LTHUMB_UP,
                                    VK_PAD_LTHUMB_UPLEFT, VK_PAD_LTHUMB_LEFT, VK_PAD_LTHUMB_DOWNLEFT,
                                    VK_PAD_LTHUMB_DOWN, VK_PAD_LTHUMB_DOWNRIGHT};
constexpr WORD kRightStickKeys[8] = {VK_PAD_RTHUMB_RIGHT, VK_PAD_RTHUMB_UPRIGHT, VK_PAD_RTHUMB_UP,
                                     VK_PAD_RTHUMB_UPLEFT, VK_PAD_RTHUMB_LEFT, VK_PAD_RTHUMB_DOWNLEFT,
                                     VK_PAD_RTHUMB_DOWN, VK_PAD_RTHUMB_DOWNRIGHT};
constexpr size_t kButtonKeyCount = std::size(kButtonKeys);
constexpr size_t kKeyCount = kButtonKeyCount + 4; // and the two triggers and sticks
constexpr float kStickPressed = 16384.0f;
constexpr float kPi = 3.14159265f;
constexpr ULONGLONG kFirstRepeatMs = 400;
constexpr ULONGLONG kRepeatMs = 100;

struct Device
{
    HANDLE file = INVALID_HANDLE_VALUE;
    std::wstring path;
    bool isDualSense = false;
    bool isBluetooth = false;
    USHORT inputSize = 0;
    USHORT outputSize = 0;
};

// One of the four players' places. A key stays the same while it's held, for sticks until the direction changes.
struct Slot
{
    bool isConnected = false;
    std::wstring path;
    XINPUT_STATE state{};
    XINPUT_VIBRATION vibration{};
    WORD heldKeys[kKeyCount]{};
    size_t lastKey = 0;
    ULONGLONG repeatAt = 0;
};

struct Pads
{
    std::mutex mutex;
    Slot slots[XUSER_MAX_COUNT];
    std::atomic<bool> hasXInputPad{false};
};

uint32_t Checksum(const uint8_t* data, size_t size)
{
    constexpr uint8_t kOutputHeader = 0xA2; // Bluetooth's, which counts too
    uint32_t sum = ~0u;
    const auto add = [&](uint8_t byte)
    {
        sum ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            sum = sum >> 1 ^ (sum & 1 ? 0xEDB88320u : 0);
    };
    add(kOutputHeader);
    std::for_each(data, data + size, add);
    return ~sum;
}

SHORT AxisOf(uint8_t value, bool isVertical)
{
    const int axis = value * 257 - 32768; // up is the least here and the greatest in XInput
    return static_cast<SHORT>(isVertical ? -1 - axis : axis);
}

// False for reports of anything else.
bool ReadReport(const Device& device, const uint8_t* report, XINPUT_GAMEPAD* pad)
{
    size_t sticks = 1;
    size_t triggers = 8;
    size_t buttons = 5;
    if (device.isDualSense && (report[0] == kDualSenseFullReport || (report[0] == kPlainReport && !device.isBluetooth)))
    {
        sticks = report[0] == kDualSenseFullReport ? 2 : 1;
        triggers = sticks + 4;
        buttons = sticks + 7;
    }
    else if (!device.isDualSense && report[0] == kDualShockFullReport)
    {
        sticks = 3;
        triggers = 10;
        buttons = 7;
    }
    else if (report[0] != kPlainReport)
    {
        return false;
    }

    *pad = {};
    pad->sThumbLX = AxisOf(report[sticks], false);
    pad->sThumbLY = AxisOf(report[sticks + 1], true);
    pad->sThumbRX = AxisOf(report[sticks + 2], false);
    pad->sThumbRY = AxisOf(report[sticks + 3], true);
    pad->bLeftTrigger = report[triggers];
    pad->bRightTrigger = report[triggers + 1];
    if (const uint32_t direction = report[buttons] & 0xF; direction < std::size(kDirections))
        pad->wButtons = kDirections[direction];
    for (size_t i = 0; i < std::size(kFaceButtons); ++i)
    {
        if (report[buttons] & 0x10 << i)
            pad->wButtons |= kFaceButtons[i];
    }
    for (size_t i = 0; i < std::size(kShoulderButtons); ++i)
    {
        if (report[buttons + 1] & 1 << i)
            pad->wButtons |= kShoulderButtons[i];
    }
    if (report[buttons + 2] & kTouchpadClick)
        pad->wButtons |= XINPUT_GAMEPAD_BACK;
    return true;
}

void SendVibration(const Device& device, const XINPUT_VIBRATION& vibration)
{
    const auto strong = static_cast<uint8_t>(vibration.wLeftMotorSpeed >> 8);
    const auto weak = static_cast<uint8_t>(vibration.wRightMotorSpeed >> 8);
    std::vector<uint8_t> report(std::max<size_t>(device.outputSize, kBluetoothOutputSize));
    size_t flags = 1;
    if (device.isBluetooth)
    {
        report[0] = device.isDualSense ? kDualSenseFullReport : kDualShockFullReport;
        report[device.isDualSense ? 2 : 1] = device.isDualSense ? 0x10 : 0xC0; // says that it's meant for the pad
        flags = 3;
    }
    else
    {
        report[0] = device.isDualSense ? 0x02 : 0x05;
    }
    report[flags] = device.isDualSense ? 3 : 1; // only the motors are to change
    const size_t motors = flags + (device.isDualSense ? 2 : 3);
    report[motors] = weak;
    report[motors + 1] = strong;
    if (device.isBluetooth)
    {
        constexpr size_t kSummed = kBluetoothOutputSize - sizeof(uint32_t);
        const uint32_t sum = Checksum(report.data(), kSummed);
        std::memcpy(report.data() + kSummed, &sum, sizeof(sum));
    }
    DWORD written = 0;
    ::WriteFile(device.file, report.data(), device.outputSize, &written, nullptr);
}

// Runs until the pad is unplugged or switched off.
void ReadPad(Pads& pads, Device device, Slot& slot)
{
    std::vector<uint8_t> report(std::max<size_t>(device.inputSize, kBluetoothOutputSize));
    XINPUT_VIBRATION sent{};
    DWORD read = 0;
    while (::ReadFile(device.file, report.data(), device.inputSize, &read, nullptr))
    {
        XINPUT_GAMEPAD pad;
        if (!ReadReport(device, report.data(), &pad))
            continue;
        XINPUT_VIBRATION wanted;
        {
            const std::lock_guard lock(pads.mutex);
            if (std::memcmp(&slot.state.Gamepad, &pad, sizeof(pad)))
                ++slot.state.dwPacketNumber;
            slot.state.Gamepad = pad;
            wanted = slot.vibration;
        }
        if (std::memcmp(&wanted, &sent, sizeof(sent)))
            SendVibration(device, wanted);
        sent = wanted;
    }
    ::CloseHandle(device.file);
    const std::lock_guard lock(pads.mutex);
    slot = {};
}

bool Open(const wchar_t* path, Device* device)
{
    const HANDLE file = ::CreateFileW(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                      OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    HIDD_ATTRIBUTES attributes{sizeof(attributes)};
    HIDP_CAPS caps{};
    PHIDP_PREPARSED_DATA parsed = nullptr;
    if (::HidD_GetAttributes(file, &attributes) && ::HidD_GetPreparsedData(file, &parsed))
    {
        ::HidP_GetCaps(parsed, &caps);
        ::HidD_FreePreparsedData(parsed);
    }
    const USHORT product = attributes.ProductID;
    const bool isDualSense = product == kDualSense || product == kDualSenseEdge;
    const bool isKnown = attributes.VendorID == kSony &&
                         (isDualSense || std::find(std::begin(kDualShock4), std::end(kDualShock4), product) !=
                                             std::end(kDualShock4));
    if (!isKnown || caps.UsagePage != kGenericDesktop || caps.Usage != kGamepad)
    {
        ::CloseHandle(file);
        return false;
    }
    *device = {file, path, isDualSense, caps.InputReportByteLength != kUsbReportSize, caps.InputReportByteLength,
               caps.OutputReportByteLength};
    if (device->isBluetooth)
    {
        std::vector<uint8_t> calibration(std::max<size_t>(caps.FeatureReportByteLength, kCalibrationSize));
        calibration[0] = kCalibrationReport;
        ::HidD_GetFeature(file, calibration.data(), static_cast<ULONG>(calibration.size()));
    }
    return true;
}

// Every HID device's name; Sony's have the maker's number in them, however they're connected.
std::vector<std::wstring> SonyPaths()
{
    std::vector<std::wstring> paths;
    GUID hid;
    ::HidD_GetHidGuid(&hid);
    ULONG size = 0;
    std::vector<wchar_t> names;
    if (::CM_Get_Device_Interface_List_SizeW(&size, &hid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS)
        return paths;
    names.resize(size_t{size} + 1);
    if (::CM_Get_Device_Interface_ListW(&hid, nullptr, names.data(), size, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) !=
        CR_SUCCESS)
        return paths;
    for (const wchar_t* name = names.data(); *name; name += std::wcslen(name) + 1)
    {
        std::wstring path = name;
        std::transform(path.begin(), path.end(), path.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        if (path.find(L"vid_054c") != std::wstring::npos || path.find(L"vid&0002054c") != std::wstring::npos)
            paths.push_back(std::move(path));
    }
    return paths;
}

void Search(Pads& pads)
{
    bool hasXInputPad = false;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        XINPUT_STATE state;
        hasXInputPad = hasXInputPad || ::XInputGetState(i, &state) == ERROR_SUCCESS;
    }
    pads.hasXInputPad = hasXInputPad;

    for (const std::wstring& path : SonyPaths())
    {
        Slot* place = nullptr;
        {
            const std::lock_guard lock(pads.mutex);
            const auto isIt = [&](const Slot& slot) { return slot.isConnected && slot.path == path; };
            if (std::any_of(std::begin(pads.slots), std::end(pads.slots), isIt))
                continue;
            place = std::find_if(std::begin(pads.slots), std::end(pads.slots),
                                 [](const Slot& slot) { return !slot.isConnected; });
        }
        Device device;
        if (place == std::end(pads.slots) || !Open(path.c_str(), &device))
            continue;
        {
            const std::lock_guard lock(pads.mutex);
            *place = {};
            place->isConnected = true;
            place->path = path;
        }
        std::thread(ReadPad, std::ref(pads), std::move(device), std::ref(*place)).detach();
    }
}

// Never freed, since the threads use it for as long as the game runs.
Pads& ThePads()
{
    static Pads* const pads = []
    {
        auto* const made = new Pads;
        Search(*made);
        std::thread(
            [made]
            {
                for (;;)
                {
                    std::this_thread::sleep_for(kSearchInterval);
                    Search(*made);
                }
            })
            .detach();
        return made;
    }();
    return *pads;
}

WORD StickKey(SHORT x, SHORT y, const WORD (&keys)[8])
{
    const auto across = static_cast<float>(x);
    const auto up = static_cast<float>(y);
    if (std::hypot(across, up) < kStickPressed)
        return 0;
    const auto eighth = static_cast<int>(std::lround(std::atan2(up, across) * 4.0f / kPi));
    return keys[eighth & 7];
}

// What has changed since the last time, one key a call, as XInput does it.
bool NextKeystroke(Slot& slot, XINPUT_KEYSTROKE* keystroke)
{
    const XINPUT_GAMEPAD& pad = slot.state.Gamepad;
    WORD keys[kKeyCount] = {};
    for (size_t i = 0; i < kButtonKeyCount; ++i)
        keys[i] = pad.wButtons & kButtonKeys[i].button ? kButtonKeys[i].key : 0;
    keys[kButtonKeyCount] = pad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? VK_PAD_LTRIGGER : 0;
    keys[kButtonKeyCount + 1] = pad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ? VK_PAD_RTRIGGER : 0;
    keys[kButtonKeyCount + 2] = StickKey(pad.sThumbLX, pad.sThumbLY, kLeftStickKeys);
    keys[kButtonKeyCount + 3] = StickKey(pad.sThumbRX, pad.sThumbRY, kRightStickKeys);

    const ULONGLONG now = ::GetTickCount64();
    for (size_t i = 0; i < kKeyCount; ++i)
    {
        WORD& held = slot.heldKeys[i];
        if (held == keys[i])
            continue;
        const bool isRelease = held != 0;
        keystroke->VirtualKey = isRelease ? held : keys[i];
        keystroke->Flags = isRelease ? XINPUT_KEYSTROKE_KEYUP : XINPUT_KEYSTROKE_KEYDOWN;
        held = isRelease ? WORD{0} : keys[i];
        if (!isRelease)
        {
            slot.lastKey = i;
            slot.repeatAt = now + kFirstRepeatMs;
        }
        return true;
    }
    if (!slot.heldKeys[slot.lastKey] || now < slot.repeatAt)
        return false;
    keystroke->VirtualKey = slot.heldKeys[slot.lastKey];
    keystroke->Flags = XINPUT_KEYSTROKE_KEYDOWN | XINPUT_KEYSTROKE_REPEAT;
    slot.repeatAt = now + kRepeatMs;
    return true;
}
} // namespace

DWORD GetState(DWORD index, XINPUT_STATE* state)
{
    Pads& pads = ThePads();
    if (pads.hasXInputPad || index >= XUSER_MAX_COUNT)
        return ::XInputGetState(index, state);
    const std::lock_guard lock(pads.mutex);
    const Slot& slot = pads.slots[index];
    *state = slot.state;
    return slot.isConnected ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD SetVibration(DWORD index, XINPUT_VIBRATION vibration)
{
    Pads& pads = ThePads();
    if (pads.hasXInputPad || index >= XUSER_MAX_COUNT)
        return ::XInputSetState(index, &vibration);
    const std::lock_guard lock(pads.mutex);
    Slot& slot = pads.slots[index];
    slot.vibration = vibration;
    return slot.isConnected ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD GetKeystroke(DWORD index, XINPUT_KEYSTROKE* keystroke)
{
    Pads& pads = ThePads();
    if (pads.hasXInputPad)
        return ::XInputGetKeystroke(index, 0, keystroke);
    const std::lock_guard lock(pads.mutex);
    *keystroke = {};
    bool isConnected = false;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i)
    {
        Slot& slot = pads.slots[i];
        if (!slot.isConnected || (index != XUSER_INDEX_ANY && index != i))
            continue;
        isConnected = true;
        keystroke->UserIndex = static_cast<BYTE>(i);
        if (NextKeystroke(slot, keystroke))
            return ERROR_SUCCESS;
    }
    return isConnected ? ERROR_EMPTY : ERROR_DEVICE_NOT_CONNECTED;
}
} // namespace platform::pads
