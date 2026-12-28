#include "install/gui/window.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "install/gui/canvas_sdl.h"
#include "install/gui/menu.h"
#include "platform/paths.h"

namespace install
{
namespace
{
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

constexpr const char* kTitle = "denut installer";
constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr int kLeastWidth = 854;
constexpr int kLeastHeight = 480;
constexpr int kHiddenMilliseconds = 50;
constexpr int kFrameMilliseconds = 8; // for a display that doesn't make a frame wait

// denut's folder: the program's own, or the one above that a build put it in.
fs::path FindFolder()
{
    const fs::path own = platform::GameFolder();
    std::error_code error;
    for (fs::path place = own;; place = place.parent_path())
    {
        if (fs::is_regular_file(place / "denut", error) || fs::exists(place / "src" / "main.cpp", error))
            return place;
        if (place == place.parent_path())
            return own;
    }
}

// What the user has chosen in the system's dialog, which may say so on any thread.
struct Choice
{
    std::mutex mutex;
    bool isMade = false;
    bool hasFailed = false;
    std::vector<fs::path> paths; // empty when it was cancelled
};

void SDLCALL TakeChoice(void* raw, const char* const* files, int)
{
    const std::unique_ptr<std::shared_ptr<Choice>> choice(static_cast<std::shared_ptr<Choice>*>(raw));
    const std::lock_guard lock((*choice)->mutex);
    for (const char* const* file = files; file && *file; ++file)
        (*choice)->paths.emplace_back(*file);
    (*choice)->hasFailed = !files;
    (*choice)->isMade = true;
}

void Ask(SDL_Window* owner, Menu::Question question, const std::shared_ptr<Choice>& choice)
{
    static constexpr SDL_DialogFileFilter kDiscs[] = {{"Disc images (*.iso)", "iso;ISO"}, {"All files", "*"}};
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_WINDOW_POINTER, owner);
    const char* title = "Choose the folder denut is in";
    SDL_FileDialogType type = SDL_FILEDIALOG_OPENFILE;
    switch (question)
    {
    case Menu::Question::Disc:
        SDL_SetPointerProperty(properties, SDL_PROP_FILE_DIALOG_FILTERS_POINTER,
                               const_cast<SDL_DialogFileFilter*>(kDiscs));
        SDL_SetNumberProperty(properties, SDL_PROP_FILE_DIALOG_NFILTERS_NUMBER, SDL_arraysize(kDiscs));
        title = "Choose the image of the game's disc";
        break;
    case Menu::Question::TitleUpdate:
        title = "Choose title update 3 (the TU_ file)";
        break;
    case Menu::Question::Dlc:
        SDL_SetBooleanProperty(properties, SDL_PROP_FILE_DIALOG_MANY_BOOLEAN, true);
        title = "Choose the DLC package";
        break;
    default:
        type = SDL_FILEDIALOG_OPENFOLDER;
        break;
    }
    SDL_SetStringProperty(properties, SDL_PROP_FILE_DIALOG_TITLE_STRING, title);
    SDL_ShowFileDialogWithProperties(type, TakeChoice, new std::shared_ptr<Choice>(choice), properties);
    SDL_DestroyProperties(properties);
}

class Window
{
public:
    Window() : menu(FindFolder()) {}
    ~Window()
    {
        canvas.reset();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(handle);
    }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool Open()
    {
        if (!SDL_CreateWindowAndRenderer(kTitle, kWidth, kHeight, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
                                         &handle, &renderer))
            return false;
        SDL_SetWindowMinimumSize(handle, kLeastWidth, kLeastHeight);
        hasVerticalSync = SDL_SetRenderVSync(renderer, 1);
        canvas = std::make_unique<SdlCanvas>();
        return canvas->Open(renderer);
    }

    void Run()
    {
        while (isOpen)
        {
            SDL_Event event{};
            const bool isHidden = SDL_GetWindowFlags(handle) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED);
            const int wait = isHidden ? kHiddenMilliseconds : hasVerticalSync ? 0 : kFrameMilliseconds;
            for (bool isThere = SDL_WaitEventTimeout(&event, wait); isThere; isThere = SDL_PollEvent(&event))
                Take(event);
            Step();
            canvas->Begin();
            menu.Draw(*canvas, std::chrono::duration<double>(Clock::now() - start).count());
            canvas->End();
        }
    }

private:
    void Step()
    {
        if (choice)
        {
            input = {}; // the dialog has it
            std::unique_lock lock(choice->mutex);
            if (!choice->isMade)
                return;
            const std::vector<fs::path> paths = std::move(choice->paths);
            const bool hasFailed = choice->hasFailed;
            lock.unlock();
            choice.reset();
            if (hasFailed)
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, kTitle,
                                         "This system has no dialog to choose files with. Started with --help from a "
                                         "terminal, the installer lists how to do it from there.",
                                         handle);
            menu.Answer(asked, paths);
            return;
        }
        asked = menu.Update(std::exchange(input, {}));
        if (asked == Menu::Question::Quit)
        {
            isOpen = false;
        }
        else if (asked != Menu::Question::None)
        {
            choice = std::make_shared<Choice>();
            Ask(handle, asked, choice);
        }
    }

    void Take(const SDL_Event& event)
    {
        const auto place = [&](float x, float y)
        {
            const float density = SDL_GetWindowPixelDensity(handle);
            return canvas->FramePoint(x * density, y * density);
        };
        switch (event.type)
        {
        case SDL_EVENT_KEY_DOWN:
            TakeKey(event.key);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            input.isMouseMoved = true;
            input.mouse = place(event.motion.x, event.motion.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event.button.button != SDL_BUTTON_LEFT)
                break;
            input.isClicked = true;
            input.mouse = place(event.button.x, event.button.y);
            break;
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            menu.Quit(); // the window goes once what's running has stopped
            break;
        default:
            break;
        }
    }

    void TakeKey(const SDL_KeyboardEvent& key)
    {
        if (key.key == SDLK_UP || key.key == SDLK_DOWN)
            input.step = key.key == SDLK_UP ? -1 : 1;
        else if (key.key == SDLK_RETURN || key.key == SDLK_KP_ENTER || key.key == SDLK_SPACE)
            input.isActivated |= !key.repeat; // not while it's held
        else if (key.key == SDLK_ESCAPE)
            input.isLeft = true;
    }

    Menu menu;
    Menu::Input input;
    Menu::Question asked = Menu::Question::None;
    std::shared_ptr<Choice> choice; // while the system's dialog is open
    SDL_Window* handle = nullptr;
    SDL_Renderer* renderer = nullptr;
    std::unique_ptr<SdlCanvas> canvas;
    bool hasVerticalSync = false;
    bool isOpen = true;
    const Clock::time_point start = Clock::now();
};
} // namespace

int RunWindow()
{
    SDL_SetAppMetadata(kTitle, nullptr, "denut");
    bool isOpen = SDL_Init(SDL_INIT_VIDEO);
    if (isOpen)
    {
        Window window;
        isOpen = window.Open();
        if (isOpen)
            window.Run();
    }
    if (!isOpen)
        std::fputs("The installer's window can't be opened. With --help it lists how to do it from here.\n", stderr);
    SDL_Quit();
    return isOpen ? 0 : 1;
}
} // namespace install
