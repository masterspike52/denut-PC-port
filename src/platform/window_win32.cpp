#include "platform/window.h"

#include <windows.h>

#include <shellapi.h>

#include <atomic>
#include <condition_variable>
#include <cwchar>
#include <mutex>
#include <string>
#include <thread>

#include "platform/platform.h"

namespace platform
{
namespace
{
constexpr const wchar_t* kWindowClass = L"denut";
constexpr DWORD kWindowStyle = WS_OVERLAPPEDWINDOW;
constexpr LPARAM kRepeatedKey = 1 << 30;

struct Window
{
    std::mutex mutex;
    std::condition_variable ready;
    bool opened = false;
    HWND handle = nullptr;
    std::atomic<uint64_t> size{0}; // width in the high half
    std::atomic<bool> showsFrameRate{true};
    WINDOWPLACEMENT placement{};   // of the window before it filled the display
};

Window& TheWindow()
{
    static Window window;
    return window;
}

std::wstring Widen(const char* text)
{
    const int length = ::MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    std::wstring wide(static_cast<size_t>(length > 0 ? length : 1), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, text, -1, wide.data(), length);
    wide.pop_back();
    return wide;
}

void ToggleFullScreen(HWND window)
{
    WINDOWPLACEMENT& placement = TheWindow().placement;
    const auto style = static_cast<DWORD>(::GetWindowLongPtrW(window, GWL_STYLE));
    if (!(style & WS_OVERLAPPEDWINDOW))
    {
        ::SetWindowLongPtrW(window, GWL_STYLE, static_cast<LONG_PTR>(style | kWindowStyle));
        ::SetWindowPlacement(window, &placement);
        ::SetWindowPos(window, nullptr, 0, 0, 0, 0,
                       SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        return;
    }
    placement.length = sizeof(placement);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!::GetWindowPlacement(window, &placement) ||
        !::GetMonitorInfoW(::MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    const RECT& area = monitor.rcMonitor;
    ::SetWindowLongPtrW(window, GWL_STYLE, static_cast<LONG_PTR>(style & ~kWindowStyle));
    ::SetWindowPos(window, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                   SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wide, LPARAM narrow)
{
    switch (message)
    {
    case WM_SIZE:
        TheWindow().size = wide == SIZE_MINIMIZED ? 0 : uint64_t{LOWORD(narrow)} << 32 | HIWORD(narrow);
        return 0;
    case WM_CLOSE:
        // The game's threads don't stop for this, so nothing of theirs can be taken down in order.
        ::TerminateProcess(::GetCurrentProcess(), 0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_KEYDOWN:
        if (narrow & kRepeatedKey)
            return 0;
        if (wide == VK_F11)
            ToggleFullScreen(window);
        else if (wide == VK_F3)
            TheWindow().showsFrameRate = !TheWindow().showsFrameRate;
        return 0;
    case WM_SYSKEYDOWN:
        if (wide == VK_RETURN && !(narrow & kRepeatedKey))
        {
            ToggleFullScreen(window);
            return 0;
        }
        break;
    case WM_SYSCHAR:
        if (wide == VK_RETURN) // or it beeps
            return 0;
        break;
    default:
        break;
    }
    return ::DefWindowProcW(window, message, wide, narrow);
}

HWND MakeWindow(const std::wstring& title, uint32_t width, uint32_t height)
{
    ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = WindowProcedure;
    description.hInstance = ::GetModuleHandleW(nullptr);
    description.hCursor = ::LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    description.lpszClassName = kWindowClass;
    if (!::RegisterClassExW(&description))
        return nullptr;

    const UINT dpi = ::GetDpiForSystem();
    RECT area{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    ::AdjustWindowRectExForDpi(&area, kWindowStyle, FALSE, 0, dpi);
    const HWND window = ::CreateWindowExW(0, kWindowClass, title.c_str(), kWindowStyle, CW_USEDEFAULT, CW_USEDEFAULT,
                                          area.right - area.left, area.bottom - area.top, nullptr, nullptr,
                                          description.hInstance, nullptr);
    if (window)
        ::ShowWindow(window, SW_SHOW);
    return window;
}

void RunWindow(const std::wstring& title, uint32_t width, uint32_t height)
{
    Window& state = TheWindow();
    const HWND window = MakeWindow(title, width, height);
    {
        const std::lock_guard lock(state.mutex);
        state.handle = window;
        state.opened = true;
    }
    state.ready.notify_all();
    if (!window)
        return;
    MSG message{};
    while (::GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        ::TranslateMessage(&message);
        ::DispatchMessageW(&message);
    }
}
} // namespace

void* OpenGameWindow(const char* title, uint32_t width, uint32_t height)
{
    Window& window = TheWindow();
    std::thread(RunWindow, Widen(title), width, height).detach();
    std::unique_lock lock(window.mutex);
    window.ready.wait(lock, [&] { return window.opened; });
    return window.handle;
}

void* GameWindow()
{
    Window& window = TheWindow();
    const std::lock_guard lock(window.mutex);
    return window.handle;
}

void GameWindowSize(uint32_t* width, uint32_t* height)
{
    const uint64_t size = TheWindow().size;
    *width = static_cast<uint32_t>(size >> 32);
    *height = static_cast<uint32_t>(size);
}

bool ShowsFrameRate()
{
    return TheWindow().showsFrameRate;
}

uint32_t DisplayRefreshRate()
{
    constexpr uint32_t kUsualRate = 60;
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!::GetMonitorInfoW(::MonitorFromWindow(TheWindow().handle, MONITOR_DEFAULTTONEAREST), &monitor) ||
        !::EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode))
        return kUsualRate;
    return mode.dmDisplayFrequency > 1 ? mode.dmDisplayFrequency : kUsualRate; // 0 and 1 stand for the default
}

bool HasArgument(const char* argument)
{
    int count = 0;
    wchar_t** const arguments = ::CommandLineToArgvW(::GetCommandLineW(), &count);
    if (!arguments)
        return false;
    const std::wstring wanted = Widen(argument);
    bool found = false;
    for (int i = 1; i < count; ++i)
        found |= ::_wcsicmp(arguments[i], wanted.c_str()) == 0;
    ::LocalFree(arguments);
    return found;
}

void FailWithMessage(const char* message)
{
    ::MessageBoxW(TheWindow().handle, Widen(message).c_str(), L"denut", MB_OK | MB_ICONERROR);
    ::TerminateProcess(::GetCurrentProcess(), 1);
    ::ExitProcess(1);
}

void WaitUntilCounter(int64_t counter)
{
    constexpr int64_t kTimerUnits = 10'000'000; // a second of them
    static thread_local const HANDLE timer =
        ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    const int64_t left = counter - QueryCounter();
    if (left <= 0)
        return;
    LARGE_INTEGER due{};
    due.QuadPart = -(left * kTimerUnits / QueryFrequency()); // negative for a time from now
    if (timer && due.QuadPart && ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
        ::WaitForSingleObject(timer, INFINITE);
    while (QueryCounter() < counter)
        ::YieldProcessor();
}
} // namespace platform
