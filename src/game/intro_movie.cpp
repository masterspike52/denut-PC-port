#include "game/intro_movie.h"

#include <atomic>

#include "assets/content.h"
#include "core/asset_id.h"
#include "core/io/async_core.h"
#include "core/io/async_file_system.h"
#include "core/io/bundle_database.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/io/io_file.h"
#include "core/string_util.h"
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

void* g_introMovieThread;                  // 0x82E180F0
platform::Event* g_introSkipAllowedEvent;  // 0x82E180F8
platform::Event* g_introMusicStartedEvent; // 0x82E180FC
platform::Event* g_logoMovieDoneEvent;     // 0x82E18100
void* g_logoMovie;                         // 0x82E18104
void* g_bootUpMovie;                       // 0x82E18108
uint32_t g_logoMovieSize;                  // 0x82E1810C
uint32_t g_bootUpMovieSize;                // 0x82E18110

namespace
{
constexpr uint32_t kIntroMovieProcessor = 2;
constexpr int32_t kPlayerCallAgain = 0x166600E8; // Game_util_82A67B00 is called again at once
constexpr int32_t kPlayerEnded = 0x16660026;     // ends playback without presenting the frame
constexpr uint32_t kSkipButtons = 0x1010;

// Inlined twice: presents frames until the player fails or ends, or the movie is stopped.
void PlayToEnd()
{
    Movie* movie = g_introMovie;
    movie->shouldStop = 0;
    int32_t result;
    do
    {
        do
            result = Game_util_82A67B00(movie->player, nullptr, nullptr);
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

// Inlined twice: makes the movie's player from the loaded data and starts it.
bool StartMovie(Movie* movie, void* data, uint32_t size)
{
    if (XMedia2CreateXmvPlayerFromMemory(g_device, data, size, &movie->player) < 0)
        return false;
    return Movie_Start(movie, nullptr) != nullptr;
}
} // namespace

// 0x82284378. Once g_introSkipAllowedEvent is set, stops the movie when a pad's latest sample has a 0x1010 button down.
void IntroMovie_CheckForSkip(void* context)
{
    if (!platform::TryWaitEvent(*static_cast<platform::Event**>(context)))
        return;
    Input_Update();
    for (ControllerPad* pad : g_controllerPads)
    {
        if (pad->padState.samples[pad->padState.latestIndex].pressed & kSkipButtons)
            g_introMovie->shouldStop = 1;
    }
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

// 0x82284080. Plays the logo movie, signals g_logoMovieDoneEvent and waits on g_introMusicStartedEvent.
// Then plays the boot-up movie, which IntroMovie_CheckForSkip can stop.
uint32_t IntroMovieThread(void*)
{
    // The Xbox also reads the thread id once more when ownerThreadId is already set, and drops it.
    g_device->ownerThreadId = platform::CurrentThreadId();
    XMPOverrideBackgroundMusic();

    Movie* movie = Movie_Create(0);
    g_introMovie = movie;
    if (g_logoMovie)
    {
        if (StartMovie(movie, g_logoMovie, g_logoMovieSize))
            PlayToEnd();
        movie = g_introMovie;
    }
    Movie_Destroy(movie);
    g_introMovie = nullptr;
    platform::SetEvent(g_logoMovieDoneEvent);
    platform::WaitEvent(g_introMusicStartedEvent);

    movie = Movie_Create(0);
    g_introMovie = movie;
    movie->callback1 = IntroMovie_CheckForSkip;
    movie->callback1Context = &g_introSkipAllowedEvent;
    if (movie->player)
        Common_util_82A67DC0(movie->player, 1, IntroMovie_CheckForSkip, &g_introSkipAllowedEvent);
    if (g_bootUpMovie)
    {
        if (StartMovie(g_introMovie, g_bootUpMovie, g_bootUpMovieSize))
            PlayToEnd();
    }
    Movie_Destroy(g_introMovie);
    g_introMovie = nullptr;
    XMPRestoreBackgroundMusic();

    if (g_discReadFailed)
    {
        for (;;)
            D3DDevice_Swap_822554F8(g_device, g_frontBuffers[g_frontBufferIndex], nullptr);
    }
    D3DDevice_ReleaseThread(g_device);
    std::atomic_thread_fence(std::memory_order_seq_cst); // eieio
    g_device->ownerThreadId = 0;
    return 0;
}

// 0x82283E78. The logo movie loads before the thread starts; the boot-up movie loads while it plays.
void IntroMovie_Start()
{
    std::atomic_thread_fence(std::memory_order_seq_cst); // eieio
    g_device->ownerThreadId = 0;

    g_introSkipAllowedEvent = platform::CreateManualResetEvent();
    g_introMusicStartedEvent = platform::CreateManualResetEvent();
    g_logoMovieDoneEvent = platform::CreateManualResetEvent();
    g_introMovieThread = platform::CreateGameThread(IntroMovieThread, nullptr, nullptr);
    IntroMovie_LoadMovie("aid_xmv_banjox_attractsequence_mgslogo", &g_logoMovie, &g_logoMovieSize);
    if (g_introMovieThread)
    {
        platform::SetThreadPriority(g_introMovieThread, 0);
        platform::SetThreadProcessor(g_introMovieThread, kIntroMovieProcessor);
        platform::ResumeGameThread(g_introMovieThread);
    }
    IntroMovie_LoadMovie("aid_xmv_banjox_bootupsequence_1", &g_bootUpMovie, &g_bootUpMovieSize);
}

// 0x822F6C30. AsyncCore_ReleaseBuffer with owner 0, inlined.
void Frontend_FinishIntro_helper(void* buffer)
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
    platform::DestroyEvent(g_introMusicStartedEvent);
    g_introMusicStartedEvent = nullptr;
    if (g_logoMovie)
    {
        Frontend_FinishIntro_helper(g_logoMovie);
        g_logoMovie = nullptr;
    }
    if (g_bootUpMovie)
    {
        Frontend_FinishIntro_helper(g_bootUpMovie);
        g_bootUpMovie = nullptr;
    }

    // The Xbox also reads the thread id once more when ownerThreadId is already set, and drops it.
    g_device->ownerThreadId = platform::CurrentThreadId();
    D3DDevice_AcquireThread(g_device);
    g_mainThreadOwnsDevice = 1;

    const AssetId bundle = AssetId_FromName("aid_bundle_banjox_ui_frontend_startscreen", 0);
    AssetId id = AssetId_FromName("aid_streambundle_banjox_ui_frontend_startscreen", 0);
    UsesStr_aid_bundle_banjox_common(&bundle);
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
