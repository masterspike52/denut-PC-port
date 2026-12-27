#include "game/movie.h"

#include "assets/content.h"
#include "core/memory.h"
#include "game/display.h"
#include "game/loading_screen.h"
#include "libraries/xmedia.h"

Movie* g_introMovie;           // 0x82E180F4
int32_t g_notDrawingMovie = 1; // 0x82D90BF0

namespace
{
constexpr float kDurationScale = 0.00083333335f; // flt_82109DA4
} // namespace

LevelIntro g_levelIntros[kLevelIntroCount]; // 0x82E1BCC0

// 0x82CEFDA0. The static initialiser that fills the level intro table.
void UsesStr_aid_xmv_banjox_levelintros_banjoland()
{
    g_levelIntros[0] = {AssetId_FromName("aid_xmv_banjox_levelintros_banjoland", 0), 50.0f};
    g_levelIntros[1] = {AssetId_FromName("aid_xmv_banjox_levelintros_cpu", 0), 59.0f};
    g_levelIntros[2] = {AssetId_FromName("aid_xmv_banjox_levelintros_logsolympics", 0), 61.16f};
    g_levelIntros[3] = {AssetId_FromName("aid_xmv_banjox_levelintros_nuttyacres", 0), 58.0f};
    g_levelIntros[4] = {AssetId_FromName("aid_xmv_banjox_levelintros_terrorium", 0), 59.0f};
    g_levelIntros[5] = {AssetId_FromName("aid_xmv_banjoxdlc_levelintros_dlc1", 0), 72.0f};
}

static const bool s_levelIntrosBuilt = (UsesStr_aid_xmv_banjox_levelintros_banjoland(), true);

// 0x8236A1D8. A level intro takes its length from the table, anything else from the player.
void* Movie_Start(Movie* movie, const AssetId* intro)
{
    movie->isStarting = 1;
    if (movie->player)
        Common_util_82A67DC0(movie->player, 1, movie->callback1, movie->callback1Context);
    if (movie->player)
        Common_util_82A67DC0(movie->player, 2, movie->callback2, movie->callback2Context);

    XMediaVideoDescriptor descriptor;
    XMedia2Player_Release_82A67BF8(movie->player, &descriptor);

    float length = 0.0f;
    if (intro)
    {
        for (const LevelIntro& entry : g_levelIntros)
        {
            if (Movie_SameAsset(&entry.movieAsset, intro))
                length = entry.length;
        }
    }
    if (length == 0.0f)
        length = static_cast<float>(descriptor.duration) * kDurationScale;

    movie->length = length;
    return movie->player;
}

// 0x8236A0E0. Opens the installed movie and starts it; null when it isn't there or the player can't be made.
// The Xbox looks for it in the debug folder, then in DebugDLC.
void* Movie_OpenAndStart(Movie* movie, const AssetId* id)
{
    const std::string path = assets::Content_GamePath(*id);
    bool isOpen = false;
    const auto open = [&]
    {
        isOpen = !path.empty() && UsesStr_debug_helper(g_device, path.c_str(), &movie->player) >= 0;
        if (isOpen)
            XMedia2Player_Prepare(movie->player); // or what draws it first would wait for its first picture
    };
    LoadingScreen_RunBeside(open);
    return isOpen ? Movie_Start(movie, id) : nullptr;
}

// 0x82369FE8. The Xbox also keeps the display's rectangle for the player, which here covers the display by itself.
Movie* Movie_Create(int32_t drawnByXui)
{
    auto* movie = static_cast<Movie*>(Mem_AllocZeroed(sizeof(Movie)));
    movie->isDrawnByXui = drawnByXui;
    Display_SetShaderGprPreset(2);
    return movie;
}

// 0x8236A2E0. Has the player draw its next frame with g_notDrawingMovie clear; false without a player, for a movie made
// with an argument, or when the player fails.
bool Movie_RenderFrame(Movie* movie, int32_t flags)
{
    if (movie->isDrawnByXui || !movie->player)
        return false;
    g_notDrawingMovie = 0;
    const int32_t result =
        Game_util_82A67B00(movie->player, reinterpret_cast<void*>(static_cast<intptr_t>(flags)), nullptr);
    g_notDrawingMovie = 1;
    return result >= 0;
}

// 0x8236A078
int32_t Movie_Destroy(Movie* movie)
{
    movie->isStarting = 0;
    movie->isPlaying = 0;
    if (movie->player)
    {
        XMedia2Player_Release(movie->player);
        movie->player = nullptr;
    }
    Mem_Free(movie);
    Display_SetShaderGprPreset(7);
    return 1;
}
