#include "game/intro_movie.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <iterator>

#include "assets/content.h"
#include "core/asset_id.h"
#include "core/io/async_core.h"
#include "core/io/async_file_system.h"
#include "core/io/bundle_database.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_file.h"
#include "core/string_util.h"
#include "core/thread_registry.h"
#include "game/asset_bundle.h"
#include "game/display.h"
#include "game/input.h"
#include "game/engine.h"
#include "game/game_globals.h"
#include "game/global_shaders.h"
#include "game/loading_screen.h"
#include "game/movie.h"
#include "game/named_assets.h"
#include "libraries/d3d.h"
#include "libraries/xam.h"
#include "libraries/xmedia.h"
#include "platform/platform.h"

void* g_introMovieThread;                 // 0x82E180F0
platform::Event* g_introSkipAllowedEvent; // 0x82E180F8
void* g_bootUpMovie;                      // 0x82E18108
uint32_t g_bootUpMovieSize;               // 0x82E18110

namespace
{
constexpr char kLogoMovie[] = "aid_xmv_banjox_attractsequence_mgslogo";
constexpr char kBootUpMovie[] = "aid_xmv_banjox_bootupsequence_1";
constexpr uint32_t kIntroMovieProcessor = 2;
constexpr int32_t kPlayerCallAgain = 0x166600E8; // XMedia2Player_RenderNextFrame is called again at once
constexpr int32_t kPlayerEnded = 0x16660026;     // ends playback without presenting the frame
constexpr uint32_t kSkipButtons = 0x1010;        // A and Start
constexpr std::chrono::milliseconds kSkipInterval{5}; // between looks at the pads before there's a movie

std::future<void*> g_logoPlayer;   // the logo movie's player, ready to play; null when it can't be made
std::future<void*> g_bootUpPlayer; // the same for the boot-up movie
uint32_t g_lastButtons[kPadCount]; // the pads' buttons at the boot-up movie's last frame
bool g_wantsSkip;                  // a skip button was pressed, maybe before skipping was allowed
std::future<void> g_movieCleanup;  // of movies that were skipped before they were ready

// Inlined twice: presents frames until the player fails or ends, or the movie is stopped.
void PlayToEnd()
{
    Movie* movie = g_introMovie;
    movie->shouldStop = 0;
    int32_t result;
    do
    {
        do
            result = XMedia2Player_RenderNextFrame(movie->player, nullptr, nullptr);
        while (result == kPlayerCallAgain);
        if (result != kPlayerEnded)
            Display_PresentFrame();
    } while (result >= 0 && result != kPlayerEnded && !movie->shouldStop);

    movie = g_introMovie;
    movie->isStarting = 0;
    movie->isPlaying = 0;
    if (movie->player)
    {
        XMedia2Player_Release(movie->player);
        movie->player = nullptr;
    }
}

// Before there's a device or the game's memory, so the movie is read from its file.
void* PrepareLogoMovie()
{
    const std::string path = assets::Content_GamePath(AssetId_FromName(kLogoMovie, 0));
    void* player = nullptr;
    if (!path.empty() && XMedia2CreateXmvPlayerFromFile(nullptr, path.c_str(), &player) >= 0)
        XMedia2Player_Prepare(player);
    return player;
}

// Loads the boot-up movie and decodes its first frames, on a thread of its own while the logo movie plays.
void* PrepareBootUpMovie()
{
    void* player = nullptr;
    IntroMovie_LoadMovie(kBootUpMovie, &g_bootUpMovie, &g_bootUpMovieSize);
    if (g_bootUpMovie &&
        XMedia2CreateXmvPlayerFromMemory(g_device, g_bootUpMovie, g_bootUpMovieSize, &player) >= 0)
        XMedia2Player_Prepare(player);
    ThreadRegistry_FreeOwnSlot();
    return player;
}

void ReleaseMovies()
{
    for (std::future<void*>* const unused : {&g_logoPlayer, &g_bootUpPlayer})
    {
        void* const player = unused->valid() ? unused->get() : nullptr;
        if (player)
            XMedia2Player_Release(player);
    }
    if (g_bootUpMovie)
        File_ReleaseReadBuffer(g_bootUpMovie);
    g_bootUpMovie = nullptr;
}

// Asks the pads themselves, as their samples are the main thread's until skipping is allowed.
bool IsSkipPressed()
{
    bool isPressed = false;
    for (uint32_t i = 0; i < kPadCount; ++i)
    {
        platform::PadInput input = {};
        platform::GetPadInput(i, &input);
        isPressed = isPressed || (input.buttons & ~g_lastButtons[i] & kSkipButtons);
        g_lastButtons[i] = input.buttons;
    }
    return isPressed;
}
} // namespace

// 0x82284378. Once g_introSkipAllowedEvent is set, stops the movie if a skip button was pressed while it played.
// The Xbox forgets a press that comes before the event.
void IntroMovie_CheckForSkip(void* context)
{
    g_wantsSkip = IsSkipPressed() || g_wantsSkip;
    if (!platform::TryWaitEvent(*static_cast<platform::Event**>(context)))
        return;
    Input_Update();
    if (g_wantsSkip)
        g_introMovie->shouldStop = 1;
}

// 0x82284078
void IntroMovie_SignalEvent(IoResult*, void* userData)
{
    platform::SetEvent(*static_cast<platform::Event**>(userData));
}

// 0x82283F78. Reads the installed movie, waiting for it; the Xbox reads GAME:\debug\'s copy.
void IntroMovie_LoadMovie(const char* name, void** data, uint32_t* size)
{
    const std::string path = assets::Content_GamePath(AssetId_FromName(name, 0));
    platform::Event* event = platform::CreateManualResetEvent();
    IoFileDesc desc;
    desc.path = path.c_str();
    IoFile* file = AsyncCore_OpenFile(g_asyncCore, desc, 0);
    File_ReadAll(file, data, size, IntroMovie_SignalEvent, &event, nullptr, nullptr, nullptr);
    platform::WaitEvent(event);
    platform::DestroyEvent(event);
}

// 0x82284080. Plays the logo movie, then the boot-up movie; one press skips both here, but only the second on the Xbox.
// Between them the Xbox signals 0x82E18100 and waits on 0x82E180FC for the main thread to start the music.
uint32_t IntroMovieThread(void*)
{
    // The Xbox also reads the thread id once more when ownerThreadId is already set, and drops it.
    g_device->ownerThreadId = platform::CurrentThreadId();
    XMPOverrideBackgroundMusic();

    Movie* movie = Movie_Create(0);
    g_introMovie = movie;
    std::fill(std::begin(g_lastButtons), std::end(g_lastButtons), ~0u); // one already held isn't a press
    movie->callback1 = IntroMovie_CheckForSkip;
    movie->callback1Context = &g_introSkipAllowedEvent;
    const auto isSkipped = [] { return g_wantsSkip && platform::TryWaitEvent(g_introSkipAllowedEvent); };
    while (g_logoPlayer.wait_for(kSkipInterval) != std::future_status::ready && !isSkipped())
        g_wantsSkip = IsSkipPressed() || g_wantsSkip;
    if (!isSkipped())
    {
        movie->player = g_logoPlayer.get();
        g_bootUpPlayer = std::async(std::launch::async, PrepareBootUpMovie);
    }
    if (movie->player)
    {
        XMedia2Player_SetDevice(movie->player, g_device);
        if (Movie_Start(movie, nullptr))
            PlayToEnd();
        movie = g_introMovie;
    }
    Movie_Destroy(movie);

    if (!isSkipped())
    {
        movie = Movie_Create(0);
        g_introMovie = movie;
        movie->callback1 = IntroMovie_CheckForSkip;
        movie->callback1Context = &g_introSkipAllowedEvent;
        movie->player = g_bootUpPlayer.get();
        if (movie->player && Movie_Start(movie, nullptr))
            PlayToEnd();
        Movie_Destroy(g_introMovie);
    }
    g_introMovie = nullptr;
    XMPRestoreBackgroundMusic();

    if (g_discReadFailed)
    {
        for (;;)
            D3DDevice_Swap(g_device, g_frontBuffers[g_frontBufferIndex], nullptr);
    }
    D3DDevice_ReleaseThread(g_device);
    std::atomic_thread_fence(std::memory_order_seq_cst); // eieio
    g_device->ownerThreadId = 0;
    return 0;
}

void IntroMovie_PrepareLogo()
{
    assets::Content_ReadAhead({AssetId_FromName(kLogoMovie, 0), AssetId_FromName(kBootUpMovie, 0)});
    g_logoPlayer = std::async(std::launch::async, PrepareLogoMovie);
}

// 0x82283E78. The Xbox loads both movies here, the logo's before the thread starts; the port has begun on it already,
// and the thread sees to the other.
void IntroMovie_Start()
{
    std::atomic_thread_fence(std::memory_order_seq_cst); // eieio
    g_device->ownerThreadId = 0;

    g_introSkipAllowedEvent = platform::CreateManualResetEvent();
    g_introMovieThread = platform::CreateGameThread(IntroMovieThread, nullptr, nullptr);
    if (g_introMovieThread)
    {
        platform::SetThreadPriority(g_introMovieThread, platform::kGamePriority);
        platform::SetThreadProcessor(g_introMovieThread, kIntroMovieProcessor);
        platform::ResumeGameThread(g_introMovieThread);
    }
}

// 0x822F6C30. AsyncCore_ReleaseBuffer with owner 0, inlined.
void File_ReleaseReadBuffer(void* buffer)
{
    AsyncCore_ReleaseBuffer(g_asyncCore, buffer, 0);
}

// 0x82283640
void Frontend_FinishIntro()
{
    if (g_loadingScreenReady)
        return;

    platform::SetEvent(g_introSkipAllowedEvent);
    platform::WaitGameThread(g_introMovieThread);
    platform::DestroyEvent(g_introSkipAllowedEvent);
    g_introSkipAllowedEvent = nullptr;
    platform::CloseGameThread(g_introMovieThread);
    g_introMovieThread = nullptr;
    if (g_logoPlayer.valid() || g_bootUpPlayer.valid())
    {
        g_movieCleanup = std::async(std::launch::async, [] {
            ReleaseMovies();
            ThreadRegistry_FreeOwnSlot();
        });
    }
    else
    {
        ReleaseMovies();
    }

    // The Xbox also reads the thread id once more when ownerThreadId is already set, and drops it.
    g_device->ownerThreadId = platform::CurrentThreadId();
    D3DDevice_AcquireThread(g_device);
    g_mainThreadOwnsDevice = 1;

    const AssetId bundle = AssetId_FromName("aid_bundle_banjox_ui_frontend_startscreen", 0);
    AssetId id = AssetId_FromName("aid_streambundle_banjox_ui_frontend_startscreen", 0);
    BundleDatabase_DeactivateById(&bundle);
    BundleSlots_Release(&bundle);
    BundleSlots_Release(&id);

    if (NamedAssets_Find("gamma_params", &id))
    {
        if (void* asset = Asset_Get(&id, 0))
        {
            const float* params = static_cast<const float*>(asset);
            g_redGamma = params[0];
            g_greenGamma = params[1];
            g_blueGamma = params[2];
            g_masterGamma = params[3];
            g_displayBrightness = params[4];
            g_displayContrast = params[5];
            GammaRamp_Update();
            Asset_Release(asset);
        }
    }

    char name[128];
    for (int i = 0; i < kGlobalVertexShaderCount; ++i)
    {
        String_Printf(name, sizeof(name), "globalVertexShader_%s", kGlobalVertexShaderNames[i]);
        NamedAssets_Find(name, &id);
        void* asset = Asset_Get(&id, 0);
        g_vertexShaders[i] = D3DDevice_CreateVertexShader(asset);
        Asset_Release(asset);
    }
    for (int i = 0; i < kGlobalPixelShaderCount; ++i)
    {
        String_Printf(name, sizeof(name), "globalPixelShader_%s", kGlobalPixelShaderNames[i]);
        NamedAssets_Find(name, &id);
        void* asset = Asset_Get(&id, 0);
        g_pixelShaders[i] = D3DDevice_CreatePixelShader(asset);
        Asset_Release(asset);
    }
    g_shadersMade = 1;

    if (!g_vertexDeclarationsMade)
    {
        for (VertexDeclarationEntry& entry : g_vertexDeclarations)
            entry.declaration = D3DDevice_CreateVertexDeclaration(entry.elements);
        g_vertexDeclarationsMade = 1;
    }
    g_loadingScreenReady = 1;
}
