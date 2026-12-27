#include "install/gui/window.h"

#include <windows.h>
#include <windowsx.h>

#include <shobjidl.h>
#include <wrl/client.h>

#include <chrono>
#include <filesystem>
#include <vector>

#include "install/gui/canvas_win32.h"
#include "install/gui/menu.h"

namespace install
{
namespace
{
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr const wchar_t* kWindowClass = L"denut_install";
constexpr const wchar_t* kTitle = L"denut installer";
constexpr DWORD kStyle = WS_OVERLAPPEDWINDOW;
constexpr int kWidth = 1280; // of the inside, at 96 dpi
constexpr int kHeight = 720;
constexpr int kLeastWidth = 854;
constexpr int kLeastHeight = 480;
constexpr UINT_PTR kFrameTimer = 1; // draws while Windows has the thread, in a dialog or a drag
constexpr UINT kFrameMilliseconds = 15;
constexpr DWORD kHiddenMilliseconds = 50;

// denut's folder: the exe's own, or the one above that a build put it in.
fs::path FindFolder()
{
    std::wstring file(32768, L'\0');
    file.resize(::GetModuleFileNameW(nullptr, file.data(), static_cast<DWORD>(file.size())));
    const fs::path own = fs::path(file).parent_path();
    std::error_code error;
    for (fs::path place = own;; place = place.parent_path())
    {
        if (fs::exists(place / "denut.exe", error) || fs::exists(place / "src" / "main.cpp", error))
            return place;
        if (place == place.parent_path())
            return own;
    }
}

// Empty when the user cancels it.
std::vector<fs::path> Ask(HWND owner, Menu::Question question)
{
    ComPtr<IFileOpenDialog> dialog;
    ComPtr<IShellItemArray> items;
    if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return {};
    FILEOPENDIALOGOPTIONS style = 0;
    dialog->GetOptions(&style);
    style |= FOS_FORCEFILESYSTEM;
    switch (question)
    {
    case Menu::Question::Disc:
    {
        const COMDLG_FILTERSPEC kinds[] = {{L"Disc images (*.iso)", L"*.iso"}, {L"All files", L"*.*"}};
        dialog->SetFileTypes(ARRAYSIZE(kinds), kinds);
        dialog->SetTitle(L"Choose the image of the game's disc");
        break;
    }
    case Menu::Question::TitleUpdate:
        dialog->SetTitle(L"Choose title update 3 (the TU_ file)");
        break;
    case Menu::Question::Dlc:
        style |= FOS_ALLOWMULTISELECT;
        dialog->SetTitle(L"Choose the DLC package");
        break;
    default:
        style |= FOS_PICKFOLDERS;
        dialog->SetTitle(L"Choose the folder denut.exe is in");
        break;
    }
    dialog->SetOptions(style);
    if (FAILED(dialog->Show(owner)) || FAILED(dialog->GetResults(&items)))
        return {};

    std::vector<fs::path> paths;
    DWORD count = 0;
    items->GetCount(&count);
    for (DWORD i = 0; i < count; ++i)
    {
        ComPtr<IShellItem> item;
        PWSTR name = nullptr;
        if (SUCCEEDED(items->GetItemAt(i, &item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)))
        {
            paths.emplace_back(name);
            ::CoTaskMemFree(name);
        }
    }
    return paths;
}

class Window
{
public:
    Window() : menu(FindFolder()) {}

    bool Open()
    {
        ComPtr<IDWriteFactory> text;
        ComPtr<IWICImagingFactory> images;
        if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf())) ||
            FAILED(::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                         reinterpret_cast<IUnknown**>(text.GetAddressOf()))) ||
            FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&images))) ||
            !canvas.Open(text.Get(), images.Get()))
            return false;

        WNDCLASSEXW kind{sizeof(kind)};
        kind.lpfnWndProc = Receive;
        kind.hInstance = ::GetModuleHandleW(nullptr);
        kind.hCursor = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
        kind.lpszClassName = kWindowClass;
        ::RegisterClassExW(&kind);
        const UINT dpi = ::GetDpiForSystem();
        const SIZE size = OuterSize(kWidth, kHeight, dpi);
        RECT room{};
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &room, 0);
        handle = ::CreateWindowExW(0, kWindowClass, kTitle, kStyle, (room.left + room.right - size.cx) / 2,
                                   (room.top + room.bottom - size.cy) / 2, size.cx, size.cy, nullptr, nullptr,
                                   kind.hInstance, this);
        if (!handle || !Frame())
            return false;
        ::ShowWindow(handle, SW_SHOWNORMAL);
        return true;
    }

    void Run()
    {
        while (handle)
        {
            MSG message;
            while (handle && ::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                ::TranslateMessage(&message);
                ::DispatchMessageW(&message);
            }
            if (!handle)
                return;
            Step();
            if (handle && (!Frame() || ::IsIconic(handle) || target->CheckWindowState() & D2D1_WINDOW_STATE_OCCLUDED))
                ::MsgWaitForMultipleObjects(0, nullptr, FALSE, kHiddenMilliseconds, QS_ALLINPUT);
        }
    }

private:
    static SIZE OuterSize(int width, int height, UINT dpi)
    {
        RECT box = {0, 0, ::MulDiv(width, static_cast<int>(dpi), 96), ::MulDiv(height, static_cast<int>(dpi), 96)};
        ::AdjustWindowRectExForDpi(&box, kStyle, FALSE, 0, dpi);
        return {box.right - box.left, box.bottom - box.top};
    }

    void Step()
    {
        const Menu::Question question = menu.Update(std::exchange(input, {}));
        if (question == Menu::Question::Quit)
        {
            ::DestroyWindow(handle);
            return;
        }
        if (question == Menu::Question::None)
            return;
        ::SetTimer(handle, kFrameTimer, kFrameMilliseconds, nullptr);
        const std::vector<fs::path> paths = Ask(handle, question);
        ::KillTimer(handle, kFrameTimer);
        input = {};
        menu.Answer(question, paths);
    }

    // False when nothing could be drawn; the next one tries again with a new target.
    bool Frame()
    {
        if (!target)
        {
            RECT box{};
            ::GetClientRect(handle, &box);
            const auto size = D2D1::SizeU(static_cast<UINT32>(box.right), static_cast<UINT32>(box.bottom));
            const auto properties =
                D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96.0f, 96.0f);
            if (FAILED(factory->CreateHwndRenderTarget(properties, D2D1::HwndRenderTargetProperties(handle, size),
                                                       &target)))
                return false;
            if (!canvas.SetTarget(target.Get()))
            {
                LoseTarget();
                return false;
            }
        }
        canvas.Begin();
        menu.Draw(canvas, std::chrono::duration<double>(Clock::now() - start).count());
        if (SUCCEEDED(canvas.End()))
            return true;
        LoseTarget();
        return false;
    }

    void LoseTarget()
    {
        canvas.SetTarget(nullptr);
        target.Reset();
    }

    static LRESULT CALLBACK Receive(HWND handle, UINT message, WPARAM first, LPARAM second)
    {
        if (message == WM_NCCREATE)
        {
            auto* const window = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(second)->lpCreateParams);
            ::SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
        }
        auto* const window = reinterpret_cast<Window*>(::GetWindowLongPtrW(handle, GWLP_USERDATA));
        return window ? window->Handle(handle, message, first, second)
                      : ::DefWindowProcW(handle, message, first, second);
    }

    LRESULT Handle(HWND itself, UINT message, WPARAM first, LPARAM second)
    {
        const auto place = [&] {
            return canvas.FramePoint(static_cast<float>(GET_X_LPARAM(second)), static_cast<float>(GET_Y_LPARAM(second)));
        };
        switch (message)
        {
        case WM_KEYDOWN:
            if (first == VK_UP || first == VK_DOWN)
                input.step = first == VK_UP ? -1 : 1;
            else if (first == VK_RETURN || first == VK_SPACE)
                input.isActivated |= !(second & (1 << 30)); // not while it's held
            else if (first == VK_ESCAPE)
                input.isLeft = true;
            return 0;
        case WM_MOUSEMOVE:
            input.isMouseMoved |= second != lastMouse; // Windows also sends these for a mouse that's still
            lastMouse = second;
            input.mouse = place();
            return 0;
        case WM_LBUTTONDOWN:
            input.isClicked = true;
            input.mouse = place();
            return 0;
        case WM_SIZE:
            if (target)
                target->Resize(D2D1::SizeU(LOWORD(second), HIWORD(second)));
            return 0;
        case WM_PAINT:
            ::ValidateRect(itself, nullptr);
            if (target)
                Frame();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_ENTERSIZEMOVE:
            ::SetTimer(itself, kFrameTimer, kFrameMilliseconds, nullptr);
            return 0;
        case WM_EXITSIZEMOVE:
            ::KillTimer(itself, kFrameTimer);
            return 0;
        case WM_TIMER:
            Frame();
            return 0;
        case WM_DPICHANGED:
        {
            const RECT& box = *reinterpret_cast<const RECT*>(second);
            ::SetWindowPos(itself, nullptr, box.left, box.top, box.right - box.left, box.bottom - box.top,
                           SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_GETMINMAXINFO:
        {
            const SIZE least = OuterSize(kLeastWidth, kLeastHeight, ::GetDpiForWindow(itself));
            reinterpret_cast<MINMAXINFO*>(second)->ptMinTrackSize = {least.cx, least.cy};
            return 0;
        }
        case WM_CLOSE:
            menu.Quit(); // the window goes once what's running has stopped
            return 0;
        case WM_DESTROY:
            LoseTarget();
            handle = nullptr;
            return 0;
        default:
            return ::DefWindowProcW(itself, message, first, second);
        }
    }

    Menu menu;
    Menu::Input input;
    LPARAM lastMouse = 0;
    HWND handle = nullptr;
    ComPtr<ID2D1Factory> factory;
    ComPtr<ID2D1HwndRenderTarget> target;
    Direct2dCanvas canvas;
    const Clock::time_point start = Clock::now();
};
} // namespace

int RunWindow()
{
    // An older Windows gives the exe a console when it's started by a double click.
    DWORD owner = 0;
    if (::GetConsoleProcessList(&owner, 1) == 1)
        ::FreeConsole();
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    if (FAILED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return 1;
    bool isOpen = false;
    {
        Window window;
        isOpen = window.Open();
        if (isOpen)
            window.Run();
    }
    ::CoUninitialize();
    if (!isOpen)
        ::MessageBoxW(nullptr, L"The installer's window can't be opened. denut_install.exe --help lists how to do it "
                               L"from a command prompt.", kTitle, MB_ICONERROR);
    return isOpen ? 0 : 1;
}
} // namespace install
