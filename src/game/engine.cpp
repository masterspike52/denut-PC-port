#include "game/engine.h"

#include <cstddef>
#include <cstring>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/game_callbacks.h"
#include "core/io/asset_database.h"
#include "core/io/async_file_system.h"
#include "core/io/dlc_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/inline_array.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/notify.h"
#include "core/profile_timer.h"
#include "core/thread_context.h"
#include "core/thread_registry.h"
#include "game/anim_events.h"
#include "game/asset_bundle.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/draw_context.h"
#include "game/frontend.h"
#include "game/game_globals.h"
#include "game/game_main.h"
#include "game/game_hooks.h"
#include "game/game_mode.h"
#include "game/level_elements.h"
#include "game/localization.h"
#include "game/misc_textures.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/physics_sounds.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/script_commands.h"
#include "game/session.h"
#include "game/text.h"
#include "game/transitions.h"
#include "platform/platform.h"

uint8_t g_isNetworkUp;          // 0x82E108A5
DrawContext* g_drawContexts[3]; // 0x82E19998
int32_t g_consoleLockOwner;     // 0x82DE9800
int32_t g_consoleLockRecursion; // 0x82DE9804
int32_t g_consoleLockEvent;     // 0x82DE9808
int32_t g_consoleLockWaiters;   // 0x82DE980C
uint32_t g_randomSeed;          // 0x82E0B144

uint8_t* g_engineBlock;       // 0x82DE9810
uint8_t* g_engineBlockLimit;  // 0x82DE9814
uint8_t* g_engineBlockCursor; // 0x82DE9818
int32_t dword_82DE981C;

char g_consolePrefix[255];         // 0x82E18408
NotifyNode* g_storageNotifyNode;   // 0x82DE9194
uint8_t g_checksNewStorage[4];     // 0x82DE8AEC
int32_t g_storageMessageBoxIds[4]; // 0x82DE9184
int32_t g_dlcCorruptMessageBoxId;  // 0x82DE9180
uint8_t g_storageBoxState;         // 0x82E18235
int32_t g_loadedDlcCount;          // 0x82E1822C

RecursiveLock g_streamedTextureLock;                                              // 0x82E1B6E0
RecursiveLock g_texturePaintLock;                                                 // 0x82E1B6F0
std::unordered_map<uint32_t, StreamedTexture*> g_streamedTextures;                // 0x82E1B700
std::unordered_map<uint32_t, StreamedTexture*>::iterator g_streamedTextureCursor; // 0x82E1B748
uint8_t g_hasTextureCursor;                                                       // 0x82E1B750
BlockPool* g_streamedTexturePool;                                                 // 0x82E1B754
WorldGridNode** g_viewportGridCells[2];                                           // 0x82E1B764
WorldGridNode** g_leftGridCell;                                                   // 0x82E1B76C
RingQueue* g_textureReleaseQueue;                                                 // 0x82E1B790
uint8_t g_textureFlushCount;                                                      // 0x82E1B794
std::atomic<int32_t> g_textureLoadsInFlight;                                      // 0x82E1B798
std::atomic<int32_t> g_texturePaintThreads;                                       // 0x82E1B79C

void* g_hologramLinesTexture; // 0x82E0BC14


uint32_t g_connectedPads;
int32_t dword_82E0B150;
int32_t dword_82E0B154;
ControllerPad* g_controllerPads[kPadCount]; // 0x82E0B158

CameraList g_viewportCameraLists[2]; // 0x82E18298
Camera* g_viewportCameras[2];        // 0x82E182A8
uint8_t g_isViewportUsed[2];         // 0x82E18400
CameraEffectLink g_cameraEffects;    // 0x82DE97CC
int32_t g_screenDrawDepth;           // 0x82DE97DC
float flt_82DF0B08;
int32_t dword_82DF0B0C;
Array* dword_82DF0B10;
uint32_t dword_82E185FC;

AchievementQueue g_achievementQueues[4]; // 0x82E17130
PresenceRecord g_presenceRecords[4];     // 0x82E1AB00

int32_t g_firstMessageBoxId;  // 0x82E1024C
int32_t g_secondMessageBoxId; // 0x82E10250
int32_t g_thirdMessageBoxId;  // 0x82E10254

namespace
{
constexpr uint32_t kStorageNotificationId = 11;
constexpr uint8_t kAssetDatabaseDebugDlc = 0xA7;

constexpr GameCallback kDoNothing = [](intptr_t) {};
constexpr GameCallback kSplitScreenUpdate = [](intptr_t) { SplitScreen_Update(); };
constexpr GameCallback kResetVolatileState = [](intptr_t) { Game_ResetVolatileState(); };
constexpr GameCallback kRunPendingJobs = [](intptr_t) { Jobs_RunPending(); };
} // namespace

// 0x82284968
void Engine_Init()
{
    // The Xbox build starts XNet, Winsock and XOnline here; the PC has no Xbox Live.
    g_isNetworkUp = 0;

    Render_CreateDefaultTexture();
    for (DrawContext*& context : g_drawContexts)
        context = DrawContext_Create(g_device);

    g_consoleLockOwner = 0;
    g_consoleLockRecursion = 0;
    g_consoleLockEvent = 0;
    g_consoleLockWaiters = 0;

    g_randomSeed = static_cast<uint32_t>(platform::SystemTime());
    Profiler_Calibrate();
    g_lastElapsedCounter = 0;

    const int32_t frameRate = (g_fiftyHzVideo && !g_forceSixtyHz) ? 50 : 60;
    g_frameTime = 1.0f / static_cast<float>(frameRate);
    g_previousFrameTime = g_frameTime;
    const float ticks = g_frameTime * 300.0f;
    g_frameTicks = static_cast<int32_t>(ticks);
    g_frameTickRemainder = ticks - static_cast<float>(g_frameTicks);

    // Dropped: a demo-build-only SetUnhandledExceptionFilter(ReturnZero). The flag (g_demoFlag) is set
    // later, by GameAssetRefs_Load, so the Xbox never takes that branch either.

    const int32_t previousHeapIndex = g_threadHeapIndex[ThreadRegistry_GetSlot(platform::CurrentThreadId())];
    g_threadHeapIndex[ThreadRegistry_GetSlot(platform::CurrentThreadId())] = 2;
    g_engineBlock = static_cast<uint8_t*>(Mem_Alloc(0x400));
    dword_82DE981C = 0;
    g_engineBlockCursor = g_engineBlock;
    g_engineBlockLimit = g_engineBlock + 0x380;
    g_threadHeapIndex[ThreadRegistry_GetSlot(platform::CurrentThreadId())] = previousHeapIndex;

    std::memset(t_threadBlock30, 0, sizeof(t_threadBlock30));

    g_consolePrefix[0] = '\0';
    Localization_BuildTextDir();
    ResourceTypes_Register();

    auto* node = static_cast<NotifyNode*>(Mem_Alloc(sizeof(NotifyNode)));
    g_storageNotifyNode = node;
    node->prev = nullptr;
    node->next = nullptr;
    NotifyLink* last = &g_notifyChannels[0];
    while (last->next)
        last = last->next;
    last->next = node;
    node->prev = last;
    node->next = nullptr;
    node->callback = Storage_OnDevicesChanged;
    node->notificationId = kStorageNotificationId;
    node->callbackArg = 0;

    for (int i = 0; i < 4; ++i)
    {
        g_checksNewStorage[i] = 0;
        g_sponsorStorageBoxIds[i] = -1;
        g_storageMessageBoxIds[i] = -1;
    }
    g_dlcCorruptMessageBoxId = -1;
    g_storageBoxState = 0;
    g_storageBoxesReady = 1;
    // Only the first 64 of the 128 bundle slots are cleared, as on the Xbox.
    std::memset(g_bundleSlots, 0, 0x200);

    {
        DlcDatabase database(kAssetDatabaseDlc, 2, 2);
        FileManager_AddDatabase(&database, nullptr, nullptr);
        IoThread_Kick();
    }
    g_loadedDlcCount = 0;
    AssetDatabase_Mount("DebugDLC\\", kAssetDatabaseDebugDlc, "GAME:\\");

    RecursiveLock_Reset(&g_streamedTextureLock); // the Xbox zeroes both locks as eight words
    RecursiveLock_Reset(&g_texturePaintLock);
    g_streamedTexturePool = BlockPool_Create(1024, sizeof(StreamedTexture)); // 76 bytes on the Xbox
    g_streamedTextureCursor = g_streamedTextures.begin();
    g_hasTextureCursor = 0;
    g_textureReleaseQueue = RingQueue_Create(sizeof(StreamedTextureRequest), 1024); // 8 bytes on the Xbox
    g_textureFlushCount = 0;
    std::memset(g_viewportGridCells, 0, sizeof(g_viewportGridCells));
    g_textureLoadsInFlight = 0;
    g_texturePaintThreads = 0;
    g_leftGridCell = 0;

    CameraSystem_UpdateViewports();
    GameAssetRefs_Load();
    LevelIds_Init();

    // The logo texture is looked up and its id dropped.
    AssetId id;
    NamedAssets_Find("logo_texture", &id);
    Transitions_Init();
    NamedAssets_Find("hologramLines", &id);
    g_hologramLinesTexture = Asset_Get(&id, 0);

    Script_RegisterCameraFunctions();
    Frontend_Init();
    LevelElements_RegisterGameTypes();

    g_animEventTypes[16] = {AnimEvent_OnCameraEvent, nullptr};
    g_animEventTypes[15] = {AnimEvent_OnMessageEvent, nullptr};

    Game_RegisterCallbacks();

    g_connectedPads = 0;
    dword_82E0B150 = 0;
    g_gameCallbacks[15] = kDoNothing;
    g_gameCallbacks[17] = kDoNothing;
    g_gameCallbacks[31] = kSplitScreenUpdate;
    g_gameCallbacks[12] = kResetVolatileState;
    g_gameCallbacks[27] = kRunPendingJobs;
    g_gameCallbacks[28] = kRunPendingJobs;

    dword_82E0B154 = 0;
    for (int i = 0; i < kPadCount; ++i)
    {
        auto* pad = static_cast<ControllerPad*>(Mem_AllocZeroed(sizeof(ControllerPad)));
        g_controllerPads[i] = pad;
        pad->index = i;
        for (auto& record : pad->sticks)
            record.deadZone = 0.2f;
        PadState_Reset(&pad->padState);
    }

    g_connectedPads = 0;
    for (uint32_t i = 0; i < kPadCount; ++i)
    {
        if (platform::PadConnected(i))
            g_connectedPads |= 1u << i;
    }

    Camera_Init(&g_mainCamera, "Default camMain Camera", 0);
    dword_82E1B6D0 = 0;
    g_viewIsStale = 1;
    if (g_isWidescreen == 0)
        g_mainCamera.aspectMode = 0;
    CameraSystem_Init();

    for (int i = 0; i < 2; ++i)
    {
        g_viewportCameraLists[i].previous = nullptr;
        g_viewportCameraLists[i].first = nullptr;
        g_viewportCameras[i] = nullptr;
        g_isViewportUsed[i] = 1;
    }

    g_cameraEffects.previous = nullptr;
    flt_82DF0B08 = 2.0f;
    g_cameraEffects.next = nullptr;
    dword_82DF0B0C = -1;
    g_activeModeBits = 0;
    dword_82E185FC = 0;
    Text_InitFonts();
    g_screenDrawDepth = 0;

    InlineArray_Init(&g_delayedReleases, sizeof(DelayedRelease), 0, 0); // 8 bytes on the Xbox
    MiscTextures_Init();
    PostProcess_CreateBuffers();
    dword_82DF0B10 = Array_Create(32, 4);
    Game_InitFrontEnd();

    for (AchievementQueue& record : g_achievementQueues)
        std::memset(&record, 0, offsetof(AchievementQueue, writingPad));
    for (PresenceRecord& record : g_presenceRecords)
    {
        std::memset(record.entries, 0, sizeof(record.entries));
        record.overlapped = {};
        record.isWriting = 0;
        record.profile = nullptr;
    }

    PhysicsSounds_Load();
    g_firstMessageBoxId = -1;
    g_secondMessageBoxId = -1;
    g_thirdMessageBoxId = -1;

    // The Xbox build also sets 24-bit FPU precision here (_PC_24), which x64 doesn't have.
    platform::FlushDenormals();
}
