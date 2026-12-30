#include <cstdlib>
#include <thread>

#include "assets/content.h"
#include "core/thread_registry.h"
#include "game/game_main.h"
#include "game/graphics_options.h"
#include "game/intro_movie.h"
#include "guide/host.h"
#include "online/client.h"
#include "platform/platform.h"
#include "platform/window.h"
#include "render/renderer.h"
#include "scripting/scripts.h"

namespace
{
constexpr int kNotInstalled = 3;

int Game()
{
    platform::StartClock();
    platform::SetCurrentThreadPriority(platform::kGamePriority);
    GraphicsOptions_Load();
    std::thread(render::ReadAhead).detach();
    // Takes the longest, so it's begun ahead of all else; Direct3D_CreateDevice waits for it.
    std::thread(render::Start).detach();
    if (!assets::Content_Open())
    {
        platform::ShowProblem("The content folder next to denut is missing: run denut_install first.");
        std::_Exit(kNotInstalled); // as the graphics may still be starting
    }
    guide::Start();
    online::Start();
    scripting::Start();
    IntroMovie_PrepareLogo();
    // On the Xbox, static constructors reach Mem_Alloc first, which registers this thread as slot 0.
    ThreadRegistry_Init();
    return GameMain();
}
} // namespace

// Port entry point, replacing the XAPI/CRT start routine (0x826F46F0).
int main(int count, char** arguments)
{
    return platform::RunGame(count, arguments, Game);
}
