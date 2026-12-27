#include "game/game_init.h"

#include <initializer_list>
#include <iterator>

#include "core/allocator.h"
#include "core/array.h"
#include "core/asset_id.h"
#include "core/asset_id_list.h"
#include "core/game_callbacks.h"
#include "core/io/asset_database.h"
#include "core/io/async_file_system.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/notify.h"
#include "core/system_clock.h"
#include "core/thread_context.h"
#include "game/asset_bundle.h"
#include "game/audio.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/font_renderer.h"
#include "game/game_flag_names.h"
#include "game/game_globals.h"
#include "game/game_mode.h"
#include "game/game_state.h"
#include "game/havok_setup.h"
#include "game/intro_movie.h"
#include "game/localization.h"
#include "game/profiles.h"
#include "game/resource_sections.h"
#include "game/session.h"
#include "game/system_ui.h"
#include "game/world_info.h"
#include "platform/platform.h"
#include "xui/render.h"

namespace
{
// Thread-slot callbacks take an argument that these two ignore.
constexpr GameCallback kThreadContextReset = [](intptr_t) { ThreadContext_Reset(); };
constexpr GameCallback kJobWorkerLoop = [](intptr_t) { JobWorker_Loop(); };

constexpr uint32_t kSystemUINotificationId = 9;

const char* const kPreloadTextureNames[] = {
    "aid_texture_banjox_ui_charactericons_orangejinjo",
    "aid_texture_banjox_ui_charactericons_pinkjinjo",
    "aid_texture_banjox_ui_charactericons_bluejinjo",
    "aid_texture_banjox_ui_charactericons_yellowjinjo",
    "aid_texture_banjox_ui_charactericons_greenjinjo",
    "aid_texture_banjox_ui_charactericons_redjinjo",
    "aid_texture_banjox_ui_charactericons_policechief",
    "aid_texture_banjox_ui_charactericons_trophythomas",
    "aid_texture_banjox_ui_photosandvideos_myphotos",
    "aid_texture_banjox_ui_photosandvideos_friendsreplays",
    "aid_texture_banjox_ui_photosandvideos_myreplays",
    "aid_texture_banjox_ui_photosandvideos_xboxlivephotos",
};
} // namespace

// 0x8223AD58
void Game_Init()
{
    Display_Init();

    g_redGamma = 1.0f;
    g_greenGamma = 1.0f;
    g_blueGamma = 1.0f;
    g_masterGamma = 1.0f;
    GammaRamp_Update();
    if (g_displayBrightness != 1.0f || g_displayContrast != 1.0f)
    {
        g_displayBrightness = 1.0f;
        g_displayContrast = 1.0f;
        GammaRamp_Update();
    }

    g_lastLoadingPumpTime = 0;
    g_isLoadingPumping = 0;

    const uint32_t language = platform::GetLanguage();
    const uint32_t locale = platform::GetLocale();
    Localization_Init(language, locale, (platform::GetGameRegion() >> 8) & 0xFF);

    if (!g_memory.initialized)
        Memory_Init();

    g_animAllocator = new DefaultAllocator;
    g_ioAllocator = new HeapAllocator;
    g_fileAllocator = new FileAllocator;

    // Guarded static at 0x82E2B678; its atexit handler puts the base vtable back.
    static GameSystemClock s_systemClock;
    g_systemClock = &s_systemClock;

    for (int i = 0; i < kNotifyChannelCount; ++i)
    {
        NotifyChannel& channel = g_notifyChannels[i];
        channel.listener = platform::CreateNotificationListener(kNotifyChannelAreas[i]);
        channel.prev = nullptr;
        channel.next = nullptr;
    }
    g_notifyChannelsReady = true;

    auto* node = static_cast<NotifyNode*>(Mem_Alloc(sizeof(NotifyNode)));
    g_systemUINotifyNode = node;
    node->prev = nullptr;
    node->next = nullptr;
    NotifyLink* last = &g_notifyChannels[0];
    while (last->next)
        last = last->next;
    last->next = node;
    node->prev = last;
    node->next = nullptr;
    node->callback = SystemUI_OnNotify;
    node->notificationId = kSystemUINotificationId;
    node->callbackArg = 0;

    g_systemUIOpenCount = 0;
    g_systemUIPausedGameplay = 0;
    g_systemUIState = 0;
    g_systemUIBlockers = 0;

    AsyncFileSystem_Init();

    // Main thread (slot 0) and workers 4 and 5 reset their thread context and run the job loop.
    for (int slot : {0, 4, 5})
    {
        g_gameCallbacks[kCallbackThreadStart + slot] = kThreadContextReset;
        g_gameCallbacks[kCallbackThreadLoop + slot] = kJobWorkerLoop;
    }

    // The Xbox build installs Havok's allocator hooks and builds an hkMemory here (0x82DF1D1C).
    // That setup belongs to the physics replacement; only the init call stays.
    Havok_Init();

    FileSystem_Init();
    AssetDatabase_Mount("debug\\", kAssetDatabaseDebug, "GAME:\\");
    AssetDatabase_Mount("", kAssetDatabaseUpdate, "UPDATE:\\");
    ResourceSections_Register();
    IntroMovie_Start();

    g_gameStateDefinition.counterCount = 247;
    g_gameStateDefinition.counterNames = g_gameCounterNames;
    g_gameStateDefinition.clearsFlags = 1;
    g_gameStateDefinition.unk0C = 1;
    g_gameStateDefinition.clearsVolatileFlags = 1;
    g_gameStateDefinition.flagCount = 1817;
    g_gameStateDefinition.flagNames = g_gameFlagNames;
    g_gameStateDefinition.globalFlagCount = 274;
    g_gameStateDefinition.globalFlagNames = g_globalFlagNames;
    g_gameStateDefinition.volatileFlagCount = 2;
    g_gameStateDefinition.volatileFlagNames = g_volatileFlagNames;

    g_vibrationOffFlag = 64;

    uint32_t worldSum = 0;
    for (int i = 1; i < kWorldInfoCount; ++i)
        worldSum += g_worldInfo[i].collectableCount;
    g_collectableBitCount = worldSum;

    uint32_t sum = 0;
    for (int i = 1; i <= 5; ++i)
        sum += kProgressSetSizes[i];
    g_progressBitCount = sum;

    g_session.joinBoxScene = -1;
    Session_Reset();
    g_session.lostLocalProfile = 0;
    for (Profile*& player : g_session.promptedPlayers)
        player = nullptr;
    g_session.listener = platform::CreateNotificationListener(1);
    g_session.joinBoxOpen = 0;
    g_session.systemUIVisible = 0;
    g_session.banjoProfile = nullptr;
    g_session.kazooieProfile = nullptr;
    g_session.notificationsMoved = 0;
    for (int32_t& sceneId : g_session.focusScenes)
        sceneId = -1;
    Session_Update();

    g_liveObjectCount = 0;
    dword_82DE8228 = 0;
    dword_82DE8224 = 0;

    Camera_Init(&g_mainCamera, "Default camMain Camera", 0);
    dword_82E1B6D0 = 0;
    g_viewIsStale = 1;
    if (g_isWidescreen == 0)
        g_mainCamera.aspectMode = 0;

    CameraSystem_Init();
    g_gameName = "banjox";
    Engine_Init();

    g_isPadLost = 0;
    g_hasPadLeft = 1;
    g_gameplayPauseCount = 0;
    g_gameMode = 0;
    Game_SetMode(3);

    g_pauseBlockCount = 0;
    g_pauseRequests = 0;
    g_gameplayState = 0;

    Hooks_Call(43, 0);

    XuiSetFontRenderer(UISystem_Get());
    platform::EnableScreenSaver(true);

    AssetId bundleId = AssetId_FromName("aid_bundle_banjox_ui_frontend_startscreen", 0);
    AssetId streamBundleId = AssetId_FromName("aid_streambundle_banjox_ui_frontend_startscreen", 0);
    // The Xbox lets the logo movie end before Music_Init, and the boot-up movie waits for that. Here the movies' sound
    // doesn't need it, so all of this loads while the logo plays.
    AssetBundle_LoadStream(nullptr, &streamBundleId, true);
    Music_Init();
    AssetBundle_Load(nullptr, &bundleId, true, false, false);
    Audio_Update();

    AssetIdList* const locTextList = AssetIdList_Create(32);
    AssetIdList* listArg = locTextList;
    AssetDatabase_FindByType(AssetType_LocText, kAssetDatabaseAny, &listArg);
    for (uint32_t i = 0; i < Array_Count(locTextList->array); ++i)
        Asset_Request(static_cast<const AssetId*>(Array_At(locTextList->array, i)), nullptr, 3, nullptr, 1, nullptr,
                      nullptr);
    Mem_Free(locTextList->array);
    Mem_Free(locTextList);

    AssetId textureIds[std::size(kPreloadTextureNames)];
    for (size_t i = 0; i < std::size(kPreloadTextureNames); ++i)
        textureIds[i] = AssetId_FromName(kPreloadTextureNames[i], 0);
    for (const AssetId& id : textureIds)
        Asset_Request(&id, nullptr, 3, nullptr, 1, nullptr, nullptr);
}
