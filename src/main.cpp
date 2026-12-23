#include <cstdio>

#include "assets/content.h"
#include "core/thread_registry.h"
#include "game/game_main.h"
#include "platform/platform.h"

namespace
{
constexpr int kNotInstalled = 3;
}

// Port entry point, replacing the XAPI/CRT start routine (0x826F46F0).
int main()
{
    if (!assets::Content_Open())
    {
        std::fputs("The content folder next to denut.exe is missing: run denut_install first.\n", stderr);
        return kNotInstalled;
    }
    platform::StartClock();
    // On the Xbox, static constructors reach Mem_Alloc first, which registers this thread as slot 0.
    ThreadRegistry_Init();
    return GameMain();
}
