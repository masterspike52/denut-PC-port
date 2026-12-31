#include "game/loading_screen.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <vector>

#include "core/notify.h"
#include "core/thread_registry.h"
#include "game/app.h"
#include "game/audio.h"
#include "game/font_renderer.h"
#include "game/game_main.h"
#include "game/game_mode.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/saving_icon.h"
#include "game/transitions.h"
#include "libraries/d3d.h"
#include "libraries/font_cache.h"
#include "platform/platform.h"
#include "platform/window.h"
#include "render/picture_rate.h"
#include "render/renderer.h"

int32_t g_backgroundSkipsColourClear; // 0x82E180D4
int32_t g_keepAliveBlockCount;        // 0x82E180E8
int32_t g_isKeepAliveRunning;         // 0x82E180EC
int32_t g_loadingScreenReady;
volatile int32_t g_mainThreadOwnsDevice; // 0x82E18118
uint8_t g_discReadFailed;                // 0x82E1823A
int32_t g_klungoPongScenes;              // 0x82E19A38
App* g_app;                              // 0x82E19A60
uint8_t g_isUpdatingUi;                  // 0x82E19AB8
int32_t g_isStartingTransition;          // 0x82E19FA4
uint8_t g_isUpdatingTransitions;         // 0x82E19FBC

namespace
{
constexpr uint32_t kServiceIntervalMs = 33; // of all but the pictures
constexpr uint32_t kMostPicturesPerSecond = 100;
constexpr float kMaxFrameTime = 0.2f;
constexpr double kSecondsAhead = 0.25;   // longer than any one step of loading takes
constexpr uint32_t kPicturesPerCall = 2; // while there are fewer ahead, so that loading goes on between them
constexpr uint32_t kSparePictures = 3;   // of those that can be kept, for the ones just shown

struct LaterCue
{
    uint32_t cue;
    uint32_t workspace;
    int64_t at;
};

int64_t s_pictureTime = 0;   // when the last picture is shown, by platform::QueryCounter
int64_t s_drawnFor = 0;      // the same of a picture ahead while it's drawn, else 0
int64_t s_loadsUntil = 0;    // no picture is drawn ahead before then
std::vector<LaterCue> s_laterCues;

struct Pace
{
    uint32_t blanks; // of the display, for each picture
    int64_t interval;
};

// A whole number of blanks each, or they'd be shown for different times.
Pace PaceNow()
{
    static const bool isCapped = platform::HasArgument("-30fps");
    static uint32_t refreshRate = 0;
    static int64_t askNext = 0;
    const int64_t now = platform::QueryCounter();
    if (!refreshRate || now >= askNext)
    {
        refreshRate = std::max(platform::DisplayRefreshRate(), 1u);
        askNext = now + platform::QueryFrequency();
    }
    const uint32_t cap = isCapped ? 30 : render::g_mostPicturesPerSecond.load();
    const uint32_t most = cap ? std::min(cap, kMostPicturesPerSecond) : kMostPicturesPerSecond;
    const uint32_t blanks = std::max((refreshRate + most - 1 - most / 20) / most, 1u); // 61 Hz still counts as 60
    return {blanks, platform::QueryFrequency() * blanks / refreshRate};
}

int64_t LongestAhead(const Pace& pace)
{
    const uint32_t kept = render::PicturesAhead();
    const int64_t room = kept > kSparePictures ? (kept - kSparePictures) * pace.interval : 0;
    return std::min(room, static_cast<int64_t>(kSecondsAhead * static_cast<double>(platform::QueryFrequency())));
}

void PlayLaterCues()
{
    if (s_laterCues.empty())
        return;
    const int64_t now = platform::QueryCounter();
    std::erase_if(s_laterCues,
                  [&](const LaterCue& later)
                  {
                      if (later.at > now)
                          return false;
                      Audio_PlayCueHash(&later.cue, later.workspace, 1.0f);
                      return true;
                  });
}

// The resolve and swap that end each loading-screen frame, on the D3D device's front buffer.
void PresentFrontBuffer(uint32_t blanks)
{
    D3DDevice_Resolve(g_device, 0, nullptr, g_frontBuffers[g_frontBufferIndex], nullptr, 0, 0, nullptr, 1.0f,
                      0, nullptr);
    Display_SetPresentPreset(0);
    D3DDevice_SynchronizeToPresentationInterval(g_device, 0);
    if (s_drawnFor)
        D3DDevice_SwapAhead(g_device, g_frontBuffers[g_frontBufferIndex], blanks, s_drawnFor);
    else
        D3DDevice_Swap(g_device, g_frontBuffers[g_frontBufferIndex], nullptr);
    Display_SetPresentPreset(7);
}

void DrawPicture(float frameTime, uint32_t blanks)
{
    if (void* fontCache = UISystem_Get()->fontCache)
        FontCache_Update(fontCache);
    Display_BeginFrame(63);
    if (!g_isUpdatingUi)
    {
        g_isUpdatingUi = 1;
        if (g_app)
            LoadingScreen_PumpUi(g_app);
        g_isUpdatingUi = 0;
    }
    Transitions_Update(frameTime);
    Transitions_Draw();
    Display_ResolveSceneTextures();
    Render_RestoreSceneColourAndDepth();
    if (!g_klungoPongScenes && g_app)
        App_DrawScenes(g_app, 0, 0);
    PresentFrontBuffer(blanks);
}

// The pictures that are due, and while the wall covers the screen, some of those that will be. However long those take,
// loading then gets half as long, or it would only go one step further with each of them.
void DrawPictures()
{
    const Pace pace = PaceNow();
    const int64_t now = platform::QueryCounter();
    if (now < s_loadsUntil && LoadingScreen_RunsAhead())
        return;
    for (uint32_t i = 0; i < kPicturesPerCall; ++i)
    {
        const bool isAhead = LoadingScreen_RunsAhead();
        const int64_t due = s_pictureTime + pace.interval;
        if (due > (isAhead ? now + LongestAhead(pace) : now))
            return;
        const int64_t at = now - due < pace.interval ? due : now; // a little late doesn't move those after it
        const float passed = static_cast<float>(static_cast<double>(at - s_pictureTime) /
                                                static_cast<double>(platform::QueryFrequency()));
        const float step = static_cast<float>(static_cast<double>(pace.interval) /
                                              static_cast<double>(platform::QueryFrequency()));
        s_drawnFor = isAhead ? at : 0;
        DrawPicture(passed > kMaxFrameTime ? step : passed, pace.blanks); // the first one follows none
        s_drawnFor = 0;
        s_pictureTime = at;
        g_lastLoadingPumpTime = static_cast<int32_t>(platform::TickCount());
        if (!isAhead)
            return;
        const int64_t done = platform::QueryCounter();
        s_loadsUntil = done + std::min(done - now, pace.interval) / 2;
    }
}
} // namespace

bool LoadingScreen_RunsAhead()
{
    return g_loadingScreenReady && g_transitionIsLoading && g_transitionCameIn && !g_transitionGoesOut &&
           !g_transitionIsColourFade && g_frameCountdown > 0 && render::PicturesAhead() > kSparePictures;
}

bool LoadingScreen_HasTime(uint32_t milliseconds)
{
    constexpr int64_t kJustNowPerSecond = 500;
    const int64_t ahead = s_pictureTime - platform::QueryCounter();
    if (!LoadingScreen_RunsAhead())
        return -ahead * kJustNowPerSecond < platform::QueryFrequency();
    const Pace pace = PaceNow();
    return ahead >= std::min(LongestAhead(pace) - 2 * pace.interval, platform::QueryFrequency() * milliseconds / 1000);
}

void LoadingScreen_FinishAhead()
{
    constexpr int64_t kFirstFramesPerSecond = 16; // the first of the game's own takes longer than the others
    const int64_t last = platform::QueryCounter() + platform::QueryFrequency() / kFirstFramesPerSecond;
    if (s_pictureTime <= last)
        return;
    render::SkipPicturesAfter(last);
    s_pictureTime = last;
}

void LoadingScreen_PlayCue(uint32_t cue, uint32_t workspace)
{
    if (s_drawnFor)
        s_laterCues.push_back({cue, workspace, s_drawnFor});
    else
        Audio_PlayCueHash(&cue, workspace, 1.0f);
}

// 0x822846C8
bool LoadingScreen_ShouldPump()
{
    if (g_discReadFailed)
        return true;
    if (g_pendingUnloads + g_pendingLoads > 0)
        return Game_IsLoading();
    return g_transitionIsLoading || g_frameCountdown > 0;
}

void LoadingScreen_RunBeside(const std::function<void()>& work)
{
    const bool isMainThread = ThreadRegistry_GetSlot(platform::CurrentThreadId()) == 0;
    if (!isMainThread || g_isKeepAliveRunning || !g_loadingScreenReady || !LoadingScreen_ShouldPump())
    {
        work();
        return;
    }
    const std::future<void> done = std::async(std::launch::async, [&work] {
        work();
        ThreadRegistry_FreeOwnSlot();
    });
    while (done.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready)
        LoadingScreen_KeepAlive();
}

// 0x8220B5E8
void LoadingScreen_KeepAlive()
{
    if (g_isKeepAliveRunning)
        return;
    g_isKeepAliveRunning = 1;

    if (g_discReadFailed)
    {
        for (;;)
        {
            while (!g_mainThreadOwnsDevice)
            {
            }
            D3DDevice_Swap(g_device, g_frontBuffers[g_frontBufferIndex], nullptr);
        }
    }

    PlayLaterCues();
    if (LoadingScreen_ShouldPump() && !g_isStartingTransition && !g_isUpdatingTransitions && !g_isLoadingPumping && !g_keepAliveBlockCount)
    {
        static uint32_t servedAt = 0;
        g_isLoadingPumping = 1;
        const uint32_t now = platform::TickCount();
        if (now - servedAt >= kServiceIntervalMs)
        {
            servedAt = now;
            render::SetLoads(true);
            Notifications_Dispatch();
            SavingIcon_Update();
            MultiplayerLeave_Pump();
            Audio_Update();
            Profiles_PollSignIns();
            platform::YieldThread();
        }
        if (g_loadingScreenReady)
            DrawPictures();
        g_isLoadingPumping = 0;
    }

    g_isKeepAliveRunning = 0;
}
