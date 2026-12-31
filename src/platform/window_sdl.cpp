#include "platform/window.h"

#include <pthread.h>
#include <strings.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <utility>

#include "platform/keyboard.h"
#include "platform/main_thread_sdl.h"
#include "platform/platform.h"
#include "platform/storage.h"
#include "platform/ui_input.h"
#include "render/spin.h"

namespace platform
{
namespace
{
constexpr size_t kGameStackBytes = size_t{16} << 20;
constexpr uint32_t kUsualRate = 60;
constexpr float kUsualAspect = 16.0f / 9.0f;

struct Size
{
    int width = 0;
    int height = 0;
};

struct Window
{
    std::mutex mutex;
    std::condition_variable changed;
    bool isReady = false; // SDL has started, or failed to
    bool hasDisplay = false;
    int count = 0;
    char** arguments = nullptr;
    int (*game)() = nullptr;
    int result = 0;
    uint32_t gameThreadId = 0;

    std::atomic<SDL_Window*> handle{nullptr};
    std::atomic<uint64_t> size{0}; // width in the high half
    std::atomic<int64_t> sizedAt{0};
    std::atomic<uint32_t> refreshRate{kUsualRate};
    std::atomic<float> aspect{kUsualAspect};
    std::atomic<bool> showsFrameRate{true};
    std::atomic<bool> isFullScreen{false};
    void (*fullScreenKeyHandler)(bool isFullScreen) = nullptr;
    void (*frameRateKeyHandler)(bool shows) = nullptr;
    float shape = 1.0f; // width over height, as last asked for
    Size later;         // for when it's a window again
};

Window& TheWindow()
{
    static auto* const window = new Window; // the game's threads use it to the very end
    return *window;
}

// Read on the main thread, and kept for all the others.
void NoteDisplay()
{
    Window& window = TheWindow();
    if (const SDL_DisplayMode* const first = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay()); first && first->h > 0)
        window.aspect = static_cast<float>(first->w) / static_cast<float>(first->h);
    if (!window.handle)
        return;
    const SDL_DisplayMode* const mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window.handle));
    const auto rate = mode ? static_cast<uint32_t>(std::lround(mode->refresh_rate)) : 0u;
    window.refreshRate = rate > 1 ? rate : kUsualRate;
}

void NoteSize()
{
    Window& window = TheWindow();
    int width = 0;
    int height = 0;
    if (!(SDL_GetWindowFlags(window.handle) & SDL_WINDOW_MINIMIZED))
        SDL_GetWindowSizeInPixels(window.handle, &width, &height);
    const uint64_t size = uint64_t{static_cast<uint32_t>(width)} << 32 | static_cast<uint32_t>(height);
    if (window.size.exchange(size) != size)
        window.sizedAt = QueryCounter();
}

// The size in the system's units, or the largest of its shape that the display has room for.
Size FitSize(SDL_DisplayID display, SDL_Window* handle, uint32_t width, uint32_t height)
{
    float density = handle ? SDL_GetWindowPixelDensity(handle) : 0.0f;
    if (const SDL_DisplayMode* const mode = SDL_GetDesktopDisplayMode(display); mode && density <= 0.0f)
        density = mode->pixel_density;
    density = density > 0.0f ? density : 1.0f;
    float across = static_cast<float>(width) / density;
    float down = static_cast<float>(height) / density;
    SDL_Rect room{};
    if (SDL_GetDisplayUsableBounds(display, &room))
    {
        constexpr int kUsualTitleBar = 32;
        int top = 0;
        int left = 0;
        int bottom = 0;
        int right = 0;
        if (!handle || !SDL_GetWindowBordersSize(handle, &top, &left, &bottom, &right))
            top = kUsualTitleBar;
        const auto most = [](int whole, int borders) { return static_cast<float>(std::max(whole - borders, 1)); };
        const float fit = std::min({1.0f, most(room.w, left + right) / across, most(room.h, top + bottom) / down});
        across *= fit;
        down *= fit;
    }
    return {static_cast<int>(std::lround(across)), static_cast<int>(std::lround(down))};
}

void ApplySize(SDL_Window* handle, const Size& size)
{
    SDL_SetWindowSize(handle, size.width, size.height);
    SDL_SetWindowPosition(handle, SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(handle)),
                          SDL_WINDOWPOS_CENTERED_DISPLAY(SDL_GetDisplayForWindow(handle)));
}

// One that's maximized stays so, unless another shape is asked for.
void Resize(SDL_Window* handle, uint32_t width, uint32_t height)
{
    constexpr float kSameShape = 0.01f;
    Window& window = TheWindow();
    const float shape = static_cast<float>(width) / static_cast<float>(height);
    const bool isSameShape = std::fabs(shape / window.shape - 1.0f) < kSameShape;
    window.shape = shape;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(handle);
    const Size size = FitSize(SDL_GetDisplayForWindow(handle), handle, width, height);
    if (flags & SDL_WINDOW_FULLSCREEN)
    {
        window.later = size;
        return;
    }
    if ((flags & SDL_WINDOW_MAXIMIZED) && isSameShape)
        return;
    if (flags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED))
        SDL_RestoreWindow(handle);
    ApplySize(handle, size);
}

void ToggleFullScreen()
{
    Window& window = TheWindow();
    window.isFullScreen = !window.isFullScreen;
    SDL_SetWindowFullscreen(window.handle, window.isFullScreen);
    if (window.fullScreenKeyHandler)
        window.fullScreenKeyHandler(window.isFullScreen);
}

void ToggleFrameRate()
{
    Window& window = TheWindow();
    window.showsFrameRate = !window.showsFrameRate;
    if (window.frameRateKeyHandler)
        window.frameRateKeyHandler(window.showsFrameRate);
}

[[noreturn]] void End(int result)
{
    // The game's threads don't stop for this, so nothing of theirs can be taken down in order.
    FinishDiskWork();
    std::_Exit(result);
}

size_t KeyOf(SDL_Keycode code)
{
    if (code >= SDLK_A && code <= SDLK_Z)
        return keyboard::Find({"abcdefghijklmnopqrstuvwxyz" + (code - SDLK_A), 1});
    if (code >= SDLK_0 && code <= SDLK_9)
        return keyboard::Find({"0123456789" + (code - SDLK_0), 1});
    if (code >= SDLK_F1 && code <= SDLK_F12)
    {
        constexpr const char* kFunctionKeys[] = {"f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12"};
        return keyboard::Find(kFunctionKeys[code - SDLK_F1]);
    }
    struct Named
    {
        SDL_Keycode code;
        const char* name;
    };
    constexpr Named kNamed[] = {
        {SDLK_UP, "up"},         {SDLK_DOWN, "down"},      {SDLK_LEFT, "left"},     {SDLK_RIGHT, "right"},
        {SDLK_SPACE, "space"},   {SDLK_RETURN, "enter"},   {SDLK_ESCAPE, "escape"}, {SDLK_TAB, "tab"},
        {SDLK_LSHIFT, "shift"},  {SDLK_RSHIFT, "shift"},   {SDLK_LCTRL, "ctrl"},    {SDLK_RCTRL, "ctrl"},
        {SDLK_LALT, "alt"},      {SDLK_RALT, "alt"},       {SDLK_INSERT, "insert"}, {SDLK_HOME, "home"},
        {SDLK_END, "end"},       {SDLK_PAGEUP, "page_up"}, {SDLK_MINUS, "minus"},   {SDLK_PAGEDOWN, "page_down"},
        {SDLK_EQUALS, "plus"},   {SDLK_DELETE, "delete"},  {SDLK_COMMA, "comma"},   {SDLK_BACKSPACE, "backspace"},
        {SDLK_PERIOD, "period"},
    };
    for (const Named& key : kNamed)
    {
        if (key.code == code)
            return keyboard::Find(key.name);
    }
    return keyboard::kNoKey;
}

void NoteKey(SDL_Keycode code, bool isDown)
{
    const size_t key = KeyOf(code);
    keyboard::Note(key, isDown);
    if (key != keyboard::kNoKey)
        ui_input::Post({ui_input::Kind::Key, isDown, static_cast<uint32_t>(key)});
}

void NoteText(const char* text)
{
    while (const uint32_t character = SDL_StepUTF8(&text, nullptr))
        ui_input::Post({ui_input::Kind::Character, true, character});
}

void NoteMouseMove(float x, float y)
{
    const float density = SDL_GetWindowPixelDensity(TheWindow().handle);
    ui_input::Post({.kind = ui_input::Kind::MouseMove, .x = x * density, .y = y * density});
}

void NoteMouseButton(const SDL_MouseButtonEvent& button)
{
    if (button.button < SDL_BUTTON_LEFT || button.button > SDL_BUTTON_RIGHT)
        return;
    const uint32_t number = button.button == SDL_BUTTON_LEFT ? 0 : button.button == SDL_BUTTON_RIGHT ? 1 : 2;
    NoteMouseMove(button.x, button.y);
    ui_input::Post({ui_input::Kind::MouseButton, button.down, number});
}

void OnKey(const SDL_KeyboardEvent& key)
{
    if (key.repeat)
        return;
    NoteKey(key.key, true);
    if (key.key == SDLK_F11 || (key.key == SDLK_RETURN && (key.mod & SDL_KMOD_ALT)))
        ToggleFullScreen();
    else if (key.key == SDLK_F3)
        ToggleFrameRate();
}

void OnEvent(const SDL_Event& event)
{
    Window& window = TheWindow();
    switch (event.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        End(0);
    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
        if (const Size size = std::exchange(window.later, {}); size.width)
            ApplySize(window.handle, size);
        break;
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
    case SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED:
    case SDL_EVENT_DISPLAY_DESKTOP_MODE_CHANGED:
        NoteDisplay();
        break;
    case SDL_EVENT_KEY_DOWN:
        OnKey(event.key);
        break;
    case SDL_EVENT_KEY_UP:
        NoteKey(event.key.key, false);
        break;
    case SDL_EVENT_TEXT_INPUT:
        NoteText(event.text.text);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        NoteMouseMove(event.motion.x, event.motion.y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        NoteMouseButton(event.button);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        ui_input::Post({.kind = ui_input::Kind::MouseWheel, .y = event.wheel.y});
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        keyboard::LetGo();
        ui_input::Post({ui_input::Kind::FocusLost});
        break;
    default:
        break;
    }
}

// As they happen: while the border is dragged, some systems keep the main thread to themselves.
bool OnSizeEvent(void*, SDL_Event* event)
{
    switch (event->type)
    {
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_MAXIMIZED:
        if (TheWindow().handle)
            NoteSize();
        break;
    default:
        break;
    }
    return true;
}

void* RunGameThread(void*)
{
    Window& window = TheWindow();
    TakeThreadId(window.gameThreadId);
    window.result = window.game();
    SDL_Event over{};
    over.type = SDL_EVENT_USER;
    if (!sdl::HasStarted() || !SDL_PushEvent(&over))
        End(window.result);
    return nullptr;
}

bool StartGameThread()
{
    pthread_attr_t attributes;
    pthread_t thread{};
    ::pthread_attr_init(&attributes);
    ::pthread_attr_setstacksize(&attributes, kGameStackBytes);
    ::pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    const bool isMade = ::pthread_create(&thread, &attributes, RunGameThread, nullptr) == 0;
    ::pthread_attr_destroy(&attributes);
    return isMade;
}
} // namespace

namespace sdl
{
bool HasStarted()
{
    Window& window = TheWindow();
    std::unique_lock lock(window.mutex);
    window.changed.wait(lock, [&] { return window.isReady; });
    return window.hasDisplay;
}

void OnMainThread(const std::function<void()>& work)
{
    const auto run = [](void* raw) { (*static_cast<const std::function<void()>*>(raw))(); };
    SDL_RunOnMainThread(run, const_cast<std::function<void()>*>(&work), true);
}
} // namespace sdl

void ui_input::WantText(bool isWanted)
{
    static std::atomic<bool> s_isWanted{false};
    const auto apply = [](void*)
    {
        if (SDL_Window* const window = TheWindow().handle)
            s_isWanted ? SDL_StartTextInput(window) : SDL_StopTextInput(window);
    };
    if (s_isWanted.exchange(isWanted) != isWanted)
        SDL_RunOnMainThread(apply, nullptr, false);
}

int RunGame(int count, char** arguments, int (*game)())
{
    Window& window = TheWindow();
    window.count = count;
    window.arguments = arguments;
    window.game = game;
    window.gameThreadId = GiveUpThreadId();
    if (!StartGameThread())
        return 1;
    SDL_SetAppMetadata("denut", nullptr, "denut");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); // as Windows has it
    const bool hasDisplay = SDL_Init(SDL_INIT_VIDEO);
    if (hasDisplay)
    {
        SDL_InitSubSystem(SDL_INIT_GAMEPAD); // one can also be plugged in later
        SDL_AddEventWatch(OnSizeEvent, nullptr);
        NoteDisplay();
    }
    {
        const std::lock_guard lock(window.mutex);
        window.isReady = true;
        window.hasDisplay = hasDisplay;
    }
    window.changed.notify_all();
    while (!hasDisplay)
        ::pause(); // the game ends the process itself, once it has said what's missing
    SDL_Event event{};
    while (SDL_WaitEvent(&event))
    {
        if (event.type == SDL_EVENT_USER)
            break;
        pads::TakeEvent(event);
        OnEvent(event);
    }
    End(window.result);
}

void* OpenGameWindow(const char* title, uint32_t width, uint32_t height)
{
    if (!sdl::HasStarted())
        return nullptr;
    sdl::OnMainThread(
        [&]
        {
            Window& window = TheWindow();
            SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
#ifdef __APPLE__
            flags |= SDL_WINDOW_METAL;
#else
            flags |= SDL_WINDOW_VULKAN;
#endif
            if (window.isFullScreen)
                flags |= SDL_WINDOW_FULLSCREEN;
            window.shape = static_cast<float>(width) / static_cast<float>(height);
            const Size size = FitSize(SDL_GetPrimaryDisplay(), nullptr, width, height);
            SDL_Window* const handle = SDL_CreateWindow(title, size.width, size.height, flags);
            window.handle = handle;
            if (!handle)
                return;
            NoteSize();
            NoteDisplay();
        });
    return TheWindow().handle;
}

void ShowGameWindow()
{
    static std::atomic<bool> isShown{false};
    if (isShown.load(std::memory_order_relaxed) || isShown.exchange(true))
        return;
    const auto show = [](void*)
    {
        SDL_ShowWindow(TheWindow().handle);
        SDL_RaiseWindow(TheWindow().handle);
        NoteDisplay();
    };
    SDL_RunOnMainThread(show, nullptr, false);
}

void ResizeGameWindow(uint32_t width, uint32_t height)
{
    static std::atomic<uint64_t> wanted{0};
    const auto resize = [](void*)
    {
        const uint64_t size = wanted;
        Resize(TheWindow().handle, static_cast<uint32_t>(size >> 32), static_cast<uint32_t>(size));
    };
    wanted = uint64_t{width} << 32 | height;
    if (TheWindow().handle)
        SDL_RunOnMainThread(resize, nullptr, false);
}

void SetGameWindowFullScreen(bool isFullScreen)
{
    const auto fit = [](void*) { SDL_SetWindowFullscreen(TheWindow().handle, TheWindow().isFullScreen); };
    TheWindow().isFullScreen = isFullScreen;
    if (TheWindow().handle)
        SDL_RunOnMainThread(fit, nullptr, false);
}

bool IsGameWindowFullScreen()
{
    return TheWindow().isFullScreen;
}

void SetFullScreenKeyHandler(void (*handler)(bool isFullScreen))
{
    TheWindow().fullScreenKeyHandler = handler;
}

// Systems don't say when the border is let go, so for a moment after each change it still counts as dragged.
bool IsGameWindowDragged()
{
    return QueryCounter() - TheWindow().sizedAt < QueryFrequency() / 5;
}

void* GameWindow()
{
    return TheWindow().handle;
}

void GameWindowSize(uint32_t* width, uint32_t* height)
{
    const uint64_t size = TheWindow().size;
    *width = static_cast<uint32_t>(size >> 32);
    *height = static_cast<uint32_t>(size);
}

bool WindowSize(void* window, uint32_t* width, uint32_t* height) // there's only the one
{
    if (!window)
        return false;
    GameWindowSize(width, height);
    return true;
}

bool ShowsFrameRate()
{
    return TheWindow().showsFrameRate;
}

void SetShowsFrameRate(bool shows)
{
    TheWindow().showsFrameRate = shows;
}

void SetFrameRateKeyHandler(void (*handler)(bool shows))
{
    TheWindow().frameRateKeyHandler = handler;
}

float MonitorAspect()
{
    sdl::HasStarted();
    return TheWindow().aspect;
}

uint32_t DisplayRefreshRate()
{
    return TheWindow().refreshRate;
}

bool WaitForVerticalBlank()
{
    return false; // there's nothing to wait with that all of these systems have
}

bool HasArgument(const char* argument)
{
    const Window& window = TheWindow();
    for (int i = 1; i < window.count; ++i)
    {
        if (::strcasecmp(window.arguments[i], argument) == 0)
            return true;
    }
    return false;
}

void ShowProblem(const char* message)
{
    std::fprintf(stderr, "%s\n", message);
}

void FailWithMessage(const char* message)
{
    std::fprintf(stderr, "%s\n", message);
    if (sdl::HasStarted())
        sdl::OnMainThread(
            [&] { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "denut", message, TheWindow().handle); });
    std::_Exit(1);
}

void CloseGame()
{
    End(0);
}

void WaitUntilCounter(int64_t counter)
{
    const int64_t closeBy = QueryFrequency() / 10'000; // the system can be so late
    const int64_t left = counter - QueryCounter() - closeBy;
    if (left > 0)
        std::this_thread::sleep_for(std::chrono::nanoseconds(left * (1'000'000'000 / QueryFrequency())));
    while (QueryCounter() < counter)
        render::PauseProcessor();
}

void EnableScreenSaver(bool enable)
{
    static std::atomic<bool> isEnabled{true};
    const auto apply = [](void*) { isEnabled ? SDL_EnableScreenSaver() : SDL_DisableScreenSaver(); };
    isEnabled = enable;
    if (sdl::HasStarted())
        SDL_RunOnMainThread(apply, nullptr, false);
}
} // namespace platform
