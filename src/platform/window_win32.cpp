#include "platform/window.h"

#include <windows.h>

#include <dxgi.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cwchar>
#include <mutex>
#include <string>
#include <thread>

#include "platform/platform.h"
#include "platform/storage.h"

namespace platform
{
namespace
{
constexpr const wchar_t* kWindowClass = L"denut";
constexpr DWORD kWindowStyle = WS_OVERLAPPEDWINDOW;
constexpr LPARAM kRepeatedKey = 1 << 30;
constexpr UINT kShowWindow = WM_APP;
constexpr UINT kResizeWindow = WM_APP + 1; // to the width and height it comes with
constexpr UINT kFitDisplay = WM_APP + 2;   // isFullScreen has changed

struct Window
{
    std::mutex mutex;
    std::condition_variable ready;
    bool opened = false;
    HWND handle = nullptr;
    std::atomic<uint64_t> size{0}; // width in the high half
    std::atomic<bool> showsFrameRate{true};
    std::atomic<bool> isFullScreen{false}; // as asked for; the window follows with kFitDisplay
    std::atomic<bool> isDragged{false};
    void (*fullScreenKeyHandler)(bool isFullScreen) = nullptr;
    float shape = 1.0f;            // width over height, as last asked for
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

// In the middle of the display, with an inside of that size, or the largest of its shape that there's room for.
RECT PlaceWindow(HMONITOR display, UINT dpi, uint32_t width, uint32_t height)
{
    RECT border{};
    ::AdjustWindowRectExForDpi(&border, kWindowStyle, FALSE, 0, dpi);
    const LONG borderWidth = border.right - border.left;
    const LONG borderHeight = border.bottom - border.top;
    LONG insideWidth = static_cast<LONG>(width);
    LONG insideHeight = static_cast<LONG>(height);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!::GetMonitorInfoW(display, &monitor))
        return {0, 0, insideWidth + borderWidth, insideHeight + borderHeight};
    const RECT& room = monitor.rcWork;
    const LONG mostWidth = room.right - room.left - borderWidth;
    const LONG mostHeight = room.bottom - room.top - borderHeight;
    if (insideWidth > mostWidth)
    {
        insideHeight = ::MulDiv(insideHeight, mostWidth, insideWidth);
        insideWidth = mostWidth;
    }
    if (insideHeight > mostHeight)
    {
        insideWidth = ::MulDiv(insideWidth, mostHeight, insideHeight);
        insideHeight = mostHeight;
    }
    const LONG left = (room.left + room.right - insideWidth - borderWidth) / 2;
    const LONG top = (room.top + room.bottom - insideHeight - borderHeight) / 2;
    return {left, top, left + insideWidth + borderWidth, top + insideHeight + borderHeight};
}

bool FillsDisplay(HWND window)
{
    return !(::GetWindowLongPtrW(window, GWL_STYLE) & kWindowStyle);
}

// One that's maximized stays so, unless another shape is asked for.
void ResizeWindow(HWND window, uint32_t width, uint32_t height)
{
    constexpr float kSameShape = 0.01f;
    Window& state = TheWindow();
    const bool fillsDisplay = FillsDisplay(window);
    const float shape = static_cast<float>(width) / static_cast<float>(height);
    const bool isSameShape = std::fabs(shape / state.shape - 1.0f) < kSameShape;
    state.shape = shape;
    const HMONITOR display = ::MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    const RECT place = PlaceWindow(display, ::GetDpiForWindow(window), width, height);
    if (fillsDisplay || (::IsZoomed(window) && isSameShape))
    {
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        WINDOWPLACEMENT placement = state.placement;
        placement.length = sizeof(placement);
        if (!::GetMonitorInfoW(display, &monitor) ||
            (!fillsDisplay && !::GetWindowPlacement(window, &placement)))
            return;
        // A placement is measured from the corner of the display's free part.
        placement.rcNormalPosition = place;
        ::OffsetRect(&placement.rcNormalPosition, monitor.rcMonitor.left - monitor.rcWork.left,
                     monitor.rcMonitor.top - monitor.rcWork.top);
        if (!isSameShape)
            placement.showCmd = SW_SHOWNORMAL;
        if (fillsDisplay)
            state.placement = placement;
        else
            ::SetWindowPlacement(window, &placement);
        return;
    }
    if (::IsIconic(window) || ::IsZoomed(window))
        ::ShowWindow(window, SW_RESTORE);
    ::SetWindowPos(window, nullptr, place.left, place.top, place.right - place.left, place.bottom - place.top,
                   SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
}

// Fills its display, or is as it was before that, whichever isFullScreen asks for.
void FitDisplay(HWND window)
{
    Window& state = TheWindow();
    WINDOWPLACEMENT& placement = state.placement;
    const auto style = static_cast<DWORD>(::GetWindowLongPtrW(window, GWL_STYLE));
    if (FillsDisplay(window) == state.isFullScreen)
        return;
    if (!state.isFullScreen)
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
    {
        state.isFullScreen = false;
        return;
    }
    const RECT& area = monitor.rcMonitor;
    ::SetWindowLongPtrW(window, GWL_STYLE, static_cast<LONG_PTR>(style & ~kWindowStyle));
    ::SetWindowPos(window, HWND_TOP, area.left, area.top, area.right - area.left, area.bottom - area.top,
                   SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
}

void ToggleFullScreen(HWND window)
{
    Window& state = TheWindow();
    state.isFullScreen = !state.isFullScreen;
    FitDisplay(window);
    if (state.fullScreenKeyHandler)
        state.fullScreenKeyHandler(state.isFullScreen);
}

LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wide, LPARAM narrow)
{
    switch (message)
    {
    case WM_SIZE:
        TheWindow().size = wide == SIZE_MINIMIZED ? 0 : uint64_t{LOWORD(narrow)} << 32 | HIWORD(narrow);
        return 0;
    case WM_ENTERSIZEMOVE:
        TheWindow().isDragged = true;
        return 0;
    case WM_EXITSIZEMOVE:
        TheWindow().isDragged = false;
        return 0;
    case WM_CLOSE:
        // The game's threads don't stop for this, so nothing of theirs can be taken down in order.
        FinishDiskWork();
        ::TerminateProcess(::GetCurrentProcess(), 0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case kShowWindow:
        ::ShowWindow(window, SW_SHOW);
        ::SetForegroundWindow(window);
        return 0;
    case kResizeWindow:
        ResizeWindow(window, static_cast<uint32_t>(wide), static_cast<uint32_t>(narrow));
        return 0;
    case kFitDisplay:
        FitDisplay(window);
        return 0;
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

    TheWindow().shape = static_cast<float>(width) / static_cast<float>(height);
    const RECT place =
        PlaceWindow(::MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY), ::GetDpiForSystem(), width, height);
    const HWND window = ::CreateWindowExW(0, kWindowClass, title.c_str(), kWindowStyle, place.left, place.top,
                                          place.right - place.left, place.bottom - place.top, nullptr, nullptr,
                                          description.hInstance, nullptr);
    RECT inside{};
    if (window)
        FitDisplay(window);
    if (window && ::GetClientRect(window, &inside)) // a hidden window gets no WM_SIZE
        TheWindow().size = uint64_t{static_cast<uint32_t>(inside.right)} << 32 | static_cast<uint32_t>(inside.bottom);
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

int RunGame(int, char**, int (*game)())
{
    return game();
}

void* OpenGameWindow(const char* title, uint32_t width, uint32_t height)
{
    Window& window = TheWindow();
    std::thread(RunWindow, Widen(title), width, height).detach();
    std::unique_lock lock(window.mutex);
    window.ready.wait(lock, [&] { return window.opened; });
    return window.handle;
}

void ShowGameWindow()
{
    static std::atomic<bool> isShown{false};
    if (!isShown.load(std::memory_order_relaxed) && !isShown.exchange(true))
        ::PostMessageW(static_cast<HWND>(GameWindow()), kShowWindow, 0, 0);
}

void ResizeGameWindow(uint32_t width, uint32_t height)
{
    ::PostMessageW(static_cast<HWND>(GameWindow()), kResizeWindow, width, static_cast<LPARAM>(height));
}

void SetGameWindowFullScreen(bool isFullScreen)
{
    TheWindow().isFullScreen = isFullScreen;
    if (void* const window = GameWindow())
        ::PostMessageW(static_cast<HWND>(window), kFitDisplay, 0, 0);
}

bool IsGameWindowFullScreen()
{
    return TheWindow().isFullScreen;
}

void SetFullScreenKeyHandler(void (*handler)(bool isFullScreen))
{
    TheWindow().fullScreenKeyHandler = handler;
}

bool IsGameWindowDragged()
{
    return TheWindow().isDragged;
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

bool WindowSize(void* window, uint32_t* width, uint32_t* height)
{
    RECT client{};
    if (!::GetClientRect(static_cast<HWND>(window), &client))
        return false;
    *width = static_cast<uint32_t>(client.right);
    *height = static_cast<uint32_t>(client.bottom);
    return true;
}

bool ShowsFrameRate()
{
    return TheWindow().showsFrameRate;
}

float MonitorAspect()
{
    const int width = ::GetSystemMetrics(SM_CXSCREEN);
    const int height = ::GetSystemMetrics(SM_CYSCREEN);
    return width > 0 && height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 16.0f / 9.0f;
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

bool WaitForVerticalBlank()
{
    // Each thread that waits has its own.
    static thread_local Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    static thread_local Microsoft::WRL::ComPtr<IDXGIOutput> output;
    static thread_local HMONITOR monitor = nullptr;
    const HMONITOR wanted = ::MonitorFromWindow(TheWindow().handle, MONITOR_DEFAULTTONEAREST);
    if (!output || wanted != monitor || !factory->IsCurrent())
    {
        output.Reset();
        monitor = wanted;
        if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(factory.ReleaseAndGetAddressOf()))))
            return false;
        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0; !output && factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) == S_OK; ++i)
        {
            Microsoft::WRL::ComPtr<IDXGIOutput> each;
            for (UINT j = 0; !output && adapter->EnumOutputs(j, each.ReleaseAndGetAddressOf()) == S_OK; ++j)
            {
                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(each->GetDesc(&desc)) && desc.Monitor == wanted)
                    output = each;
            }
        }
    }
    return output && SUCCEEDED(output->WaitForVBlank());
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

void ShowProblem(const char* message)
{
    if (::GetFileType(::GetStdHandle(STD_ERROR_HANDLE)) != FILE_TYPE_UNKNOWN)
        std::fprintf(stderr, "%s\n", message);
    else
        ::MessageBoxW(nullptr, Widen(message).c_str(), L"denut", MB_OK | MB_ICONERROR);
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
