#include <atomic>
#include <cstring>
#include <iterator>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/frame_timer.h"
#include "core/io/async_file_system.h"
#include "core/io/content_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/thread_registry.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/asset_bundle.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/challenges.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/game_globals.h"
#include "game/game_mode.h"
#include "game/game_state.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mp_menu.h"
#include "game/mp_options.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/save_queue.h"
#include "game/saving_icon.h"
#include "game/session.h"
#include "game/start_menu.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "platform/platform.h"
#include "platform/platform.h"

int32_t g_storageDatabasesInUse[34];            // 0x82DE9198
uint8_t g_isDlcBundleLoaded;                    // 0x82E18237
uint8_t g_isDlcCorrupt;                         // 0x82E18238
int32_t g_corruptDlcPad = -1;                   // 0x82D9D3F0
int32_t g_storageSceneToClose = -1;             // 0x82D9D3EC
uint8_t g_isStoragePromptDone;                  // 0x82E18234
std::list<SaveLoadRequest*> g_pendingSaveLoads; // 0x82E28C4C
char16_t g_saveDisplayName[128];                // 0x82D8CDF4
char16_t g_saveLoadFailedText[128];             // 0x82D8CCF4

namespace
{
constexpr uint32_t kFirstStorageDatabase = 0x84;
constexpr uint32_t kLastStorageDatabase = 0xA5;
constexpr uint32_t kNoStorageDatabase = 255;
constexpr int32_t kNoSceneId = -1;
constexpr int32_t kSystemUiDeviceSelector = 6;
constexpr int32_t kSavingIconScene = 104;
constexpr uint32_t kSaveNameSize = 260;
constexpr float kSaveVersion = 1.0f;
constexpr float kSaveInterval = 60.0f;      // seconds after the last save
constexpr float kProgressSaveDelay = 10.0f; // seconds after the last progress
constexpr uint32_t kDefaultsFlag = 0x3D;    // set 1: the counters below have been given their defaults
constexpr uint32_t kCounterBrightness = 242;    // Settings_ApplyBrightnessAndVolumes' g_displayBrightness
constexpr uint32_t kCounterContrast = 243;    // and its g_displayContrast
constexpr uint32_t kSpeechVolumeCounter = 244;
constexpr uint32_t kSfxVolumeCounter = 245;
constexpr uint32_t kMusicVolumeCounter = 246;

// The save's first 32 bytes; Player_ApplySaveData checks them against the game state's sizes.
struct SaveHeader
{
    float version;
    uint8_t isValid; // 0x04, set
    uint8_t unk05[3];
    uint32_t flagBytes;         // 0x08, set 0
    uint32_t globalFlagBytes;   // 0x0C, set 1
    uint32_t volatileFlagBytes; // 0x10, set 2
    uint32_t counterCount;      // 0x14
    uint32_t bits100B8Bytes;    // 0x18
    uint32_t bits100BCBytes;    // 0x1C
};

// The flag count of Player_SetFlag's set: 0, 1 or 2.
uint32_t FlagCount(int32_t set)
{
    const GameStateDefinition& state = g_gameStateDefinition;
    return set == 0 ? state.flagCount : (set == 1 ? state.globalFlagCount : state.volatileFlagCount);
}

// Inlined into Player_ProcessFinishedSaveLoads: a counter that changes notes the progress time.
void SetCounter(Profile* profile, uint32_t counter, int32_t value)
{
    if (profile->counters[counter] != value)
    {
        profile->counters[counter] = value;
        Player_NoteProgressTime(profile);
    }
}

// Inlined: takes the first free database id, or 255 when all are taken.
uint32_t TakeStorageDatabase()
{
    for (uint32_t i = 0; i < std::size(g_storageDatabasesInUse); ++i)
    {
        if (!g_storageDatabasesInUse[i])
        {
            g_storageDatabasesInUse[i] = 1;
            return kFirstStorageDatabase + i;
        }
    }
    return kNoStorageDatabase;
}

// Inlined: the guest's sponsor, or the session's first player for 255.
Profile* Sponsor(int32_t index)
{
    return index == static_cast<int32_t>(kNoStorageDatabase) ? g_session.players[0] : Profile_FindLocal(index);
}

// Inlined: hands the request's waiting scene to g_storageSceneToClose.
void GiveUpWaitingScene(PlayerSaveRequest* request)
{
    if (request->waitingScene != kNoSceneId)
    {
        const int32_t scene = request->waitingScene;
        request->waitingScene = kNoSceneId;
        g_storageSceneToClose = scene;
    }
}

UIScene* WaitingScene(int32_t scene)
{
    return UIScene_FromObject(App_FindScene(g_app, static_cast<uint32_t>(scene)));
}

// Inlined twice in Storage_OnDeviceSelectorClosed: mounts a storage database for the request's profile. The caller
// has counted it in mountsRunning.
void MountForRequest(PlayerSaveRequest* request, Profile* profile, uint32_t database)
{
    ContentDatabase storage(static_cast<uint8_t>(database), 4, 2, profile, request->changesSaveDevice, false, g_fileManager);
    auto* data = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(data, 0, sizeof(AssetRequestData));
    data->callbackData = request;
    FileManager_AddDatabase(&storage, Storage_OnDeviceMounted, data);
    IoThread_Kick();
}
} // namespace

// 0x8228DBA0. Unmounts the database a local player's storage was given and frees its id.
void Player_ReleaseStorage(Profile* profile)
{
    if (profile->isGuest || profile->isSignedOut)
        return;
    const uint32_t database = Profile_GetDlcDatabase(profile);
    if (database == kNoStorageDatabase)
        return;

    Profile_SetDlcReady(profile, 0);
    Profile_SetDlcDevice(profile, 0);
    Profile_SetDlcDatabase(profile, kNoStorageDatabase);
    --g_loadedDlcCount;
    IoThread_Kick();
    FileManager_UnmountDatabase(static_cast<uint8_t>(database));
    g_storageDatabasesInUse[database - kFirstStorageDatabase] = 0;
}

// 0x8228DD60. The callback of Profile_MountContent's mount; frees its request data.
void Storage_OnDlcMounted(IoResult* result, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    const uint32_t status = result->status;
    if (status && status != 2)
    {
        g_corruptDlcPad = data->profile->padIndex;
        g_isDlcCorrupt = 1;
    }
    Mem_Free(data);
}

// 0x8228E728. Unless the sponsoring profile's isDlcReady is set, mounts a database for the profile under the first
// free id, or 255 when all are taken.
void Profile_MountContent(Profile* profile)
{
    if (Profile_IsDlcReady(profile))
        return;

    auto* data = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(data, 0, sizeof(AssetRequestData));
    data->profile = profile;

    uint32_t database = kNoStorageDatabase;
    for (uint32_t i = 0; i < std::size(g_storageDatabasesInUse); ++i)
    {
        if (!g_storageDatabasesInUse[i])
        {
            database = kFirstStorageDatabase + i;
            g_storageDatabasesInUse[i] = 1;
            break;
        }
    }

    ContentDatabase storage(static_cast<uint8_t>(database), 4, 2, profile, 0, true, g_fileManager);
    FileManager_AddDatabase(&storage, Storage_OnDlcMounted, data);
}

// 0x8228E318. True while any of g_storageMessageBoxIds, or g_dlcCorruptMessageBoxId, isn't -1.
bool Storage_IsMessageBoxOpen()
{
    for (int32_t value : g_storageMessageBoxIds)
    {
        if (value != -1)
            return true;
    }
    return g_dlcCorruptMessageBoxId != -1;
}

// 0x8228EEB8. Loads an asset from one of the profile's storage databases and waits for it; null when the
// database id isn't 0x84 to 0xA5 or the storage isn't ready.
void* Storage_LoadAssetSync(const AssetId* id, Profile* profile, int32_t fromSaveDatabase, int32_t fromDlcDatabase, int32_t reload)
{
    constexpr uint32_t kLastStorageDatabase = 0xA5;
    constexpr uint32_t kErrorAlreadyExists = 183;

    void* loaded = nullptr;
    AssetKey key(*id);
    AssetRequestData data = {};
    data.outData = &loaded;
    data.allowsFailure = 1;
    data.id = *id;

    if (!profile)
        profile = g_session.players[0];
    if (profile->isGuest)
        profile = Profile_FindLocal(profile->sponsorPad);

    const uint32_t database = fromSaveDatabase    ? Profile_GetSaveDatabase(profile)
                              : fromDlcDatabase ? Profile_GetDlcDatabase(profile)
                                     : Profile_GetContentDatabase(profile);
    if (static_cast<int32_t>(database) < static_cast<int32_t>(kFirstStorageDatabase) ||
        static_cast<int32_t>(database) > static_cast<int32_t>(kLastStorageDatabase) || profile->isSignedOut)
        return nullptr;
    if (fromSaveDatabase)
    {
        if (!Profile_IsSaveDeviceReady(profile))
            return nullptr;
    }
    else if (!fromDlcDatabase && !Profile_IsContentDeviceReady(profile))
    {
        return nullptr;
    }

    data.event = AssetGet_TakeEvent();
    std::atomic_thread_fence(std::memory_order_release);
    if (AssetRequest_Post(&key, static_cast<uint8_t>(database), 2, static_cast<uint32_t>(reload), 1, nullptr,
                          AssetGet_OnLoaded, &data) != kErrorAlreadyExists)
    {
        IoThread_Kick();
        if (!platform::TryWaitEvent(data.event))
        {
            while (!platform::WaitEventFor(data.event, 1))
                LoadingScreen_KeepAlive();
        }
    }
    g_syncLoadCount.fetch_sub(1);
    return loaded;
}

// 0x8228D578. A thunk.
void Storage_OnDevicesChanged(const uint32_t* param)
{
    Storage_HandleRemovedDevices(param);
}

namespace
{
constexpr int kPhotoAlbumScene = 30;  // the app's scene table buckets Storage_HandleRemovedDevices empties first
constexpr int kReplayAlbumScene = 31;

// Closes the first scene of the app's scene table bucket, if it has one.
void CloseFirstScene(int bucket)
{
    const Array* const entries = g_app->sceneTable->buckets[bucket]->entries;
    if (Array_Count(entries) == 0)
        return;
    const uint32_t sceneId = reinterpret_cast<const SceneTableEntry*>(entries->begin)->id;
    if (sceneId != static_cast<uint32_t>(kNoSceneId))
        App_CloseScene(g_app, &sceneId, 1);
}
} // namespace

// 0x8228D580. For each local player, a removed save or content device detaches the player and asks whether to
// choose another or go on without saving; a removed storage device releases it.
void Storage_HandleRemovedDevices(const uint32_t*)
{
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        Profile* const profile = Session_GetLocalPlayerInSlot(slot, false);
        if (!profile || profile->isGuest || profile->isSignedOut)
            continue;
        const bool contentRemoved = Profile_IsContentDeviceReady(profile) &&
                                    Profile_GetContentDatabase(profile) != 0xFF &&
                                    XamContentGetDeviceState(static_cast<uint32_t>(Profile_GetContentDevice(profile)), nullptr) != 0;
        bool saveRemoved = false;
        if (Profile_IsSaveDeviceReady(profile) && Profile_GetSaveDatabase(profile) != 0xFF &&
            XamContentGetDeviceState(static_cast<uint32_t>(Profile_GetSaveDevice(profile)), nullptr) != 0)
        {
            saveRemoved = true;
            profile->canSave = 0;
        }
        if (Profile_IsDlcReady(profile) && Profile_GetDlcDatabase(profile) != 0xFF)
        {
            uint32_t device = profile->dlcDevice;
            if (profile->isGuest)
            {
                Profile* const sponsor =
                    profile->sponsorPad == 0xFF ? g_session.players[0] : Profile_FindLocal(profile->sponsorPad);
                device = Profile_GetDlcDevice(sponsor);
            }
            if (XamContentGetDeviceState(device, nullptr))
                Player_ReleaseStorage(profile);
        }
        if (!saveRemoved && !contentRemoved)
            continue;

        Profile_UnmountStorage(profile, saveRemoved);
        CloseFirstScene(kPhotoAlbumScene);
        CloseFirstScene(kReplayAlbumScene);
        constexpr uint32_t kLongTextLength = 2048;
        char16_t text[kLongTextLength] = {};
        GameText_GetFrontEnd(saveRemoved ? "storage_removed" : "storage_removedcontent", text, kLongTextLength, 1);
        const int32_t pad = profile->padIndex;
        auto* const request = static_cast<PlayerSaveRequest*>(Mem_Alloc(sizeof(PlayerSaveRequest)));
        request->callback = nullptr;
        request->context = 0;
        request->profile = profile;
        request->waitingScene = kNoSceneId;
        request->forceSelector = 1;
        request->changesSaveDevice = saveRemoved;
        request->mountsRunning = 0;
        request->isAfterDeviceRemoval = 1;
        g_storageBoxState = 1;
        g_storageMessageBoxIds[pad] = MessageBox_ShowYesNo(profile, nullptr, text, "ChooseStorageDevice", Storage_OnChooseDevice,
                                                   request, "continuewithoutsave",
                                                   StorageInserted_OnContinueWithoutSave, request, nullptr, nullptr,
                                                   1);
    }
}

namespace
{
constexpr uint32_t kTextLength = 256;

int32_t ShowNoSpaceMessage(Profile* profile)
{
    char16_t text[kTextLength] = {};
    GameText_GetFrontEnd("storage_nospace", text, kTextLength, 1);
    return MessageBox_ShowYesNo(profile, nullptr, text, "continue", StorageCheck_OnContinueWithoutSave, nullptr, "ChooseStorageDevice",
                                StorageCheck_OnChooseDevice, nullptr, 0, 0, 1);
}
} // namespace

// 0x82288940. Sets the pad's focus scene to -1 and clears the profile's canSave.
bool StorageCheck_OnContinueWithoutSave(void*, Profile* profile)
{
    g_session.focusScenes[profile->padIndex] = -1;
    profile->canSave = 0;
    return true;
}

// 0x82288970. Like StorageCheck_OnContinueWithoutSave, then loads the save.
bool StorageCheck_OnChooseDevice(void*, Profile* profile)
{
    g_session.focusScenes[profile->padIndex] = -1;
    bool transition = false;
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (world && !g_isLoadingPumping)
    {
        const AssetId id = world->assetId;
        transition = Level_IsTransition(&id);
    }
    profile->canSave = 0;
    Profile_ChooseSaveDevice(profile, 1, Session_OnSaveLoaded, !transition, 1);
    return true;
}

// 0x82288840. With a storage that has room for two saves sets canSave, else asks again.
bool StorageCheck_OnConfirm(void*, Profile* profile)
{
    if (Profile_IsSaveDeviceReady(profile))
    {
        if (Storage_HasFreeSpace(profile, Player_GetSaveDataSize() * 2, 1))
            profile->canSave = 1;
        else
            g_session.focusScenes[profile->padIndex] = ShowNoSpaceMessage(profile);
    }
    return true;
}

// 0x82288768. Player_LoadSaveAsync's callback: sets canSave, or asks about the corrupt save.
void StorageCheck_OnSaveLoaded(Profile* profile, uintptr_t, bool ok)
{
    if (ok)
    {
        profile->canSave = 1;
        return;
    }
    constexpr uint32_t kLongTextLength = 2048;
    char16_t text[kLongTextLength] = {};
    GameText_GetFrontEnd("startmenu_multiplayergamesavecorrupted", text, kLongTextLength, 1);
    const int32_t pad = profile->padIndex;
    g_session.focusScenes[pad] = MessageBox_ShowYesNo(profile, nullptr, text, "mpfrontend_yes", StorageCheck_OnConfirm,
                                                      nullptr, "mpfrontend_no", StorageCheck_OnContinueWithoutSave, nullptr, 0, 0, 1);
}

// 0x82288558. Session_Update calls it while needsStorageCheck is set; clears that and asksAboutExistingSave.
void Player_CheckStorage(Profile* profile)
{
    if (!Profile_IsSaveDeviceReady(profile))
    {
        profile->canSave = 0;
    }
    else if (Player_HasSaveOnStorage(profile))
    {
        if (profile->asksAboutExistingSave)
        {
            char16_t text[kTextLength] = {};
            GameText_GetFrontEnd("storage_insertedexisting", text, kTextLength, 1);
            void* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
            const int32_t pad = profile->padIndex;
            g_session.focusScenes[pad] =
                MessageBox_ShowWithContext(profile, world, text, "confirm", StorageCheck_OnConfirm, nullptr,
                                           "continuewithoutsave", StorageCheck_OnContinueWithoutSave, nullptr, "ChooseStorageDevice",
                                           StorageCheck_OnChooseDevice, nullptr, 1);
        }
        else if (!g_demoFlag[0])
        {
            Player_LoadSaveAsync(profile, 0, StorageCheck_OnSaveLoaded, 0);
        }
    }
    else
    {
        if (Profile_IsSaveDeviceReady(profile))
        {
            if (Storage_HasFreeSpace(profile, Player_GetSaveDataSize() * 2, 1))
            {
                profile->canSave = 1;
                Player_ApplyProfileSettingFlags(profile);
                profile->needsStorageCheck = 0;
                profile->asksAboutExistingSave = 0;
                return;
            }
            g_session.focusScenes[profile->padIndex] = ShowNoSpaceMessage(profile);
        }
        profile->canSave = 0;
        Player_ApplyProfileSettingFlags(profile);
    }
    profile->needsStorageCheck = 0;
    profile->asksAboutExistingSave = 0;
}

// 0x8228D880. A guest waits for its sponsor to choose a device; anyone else queues the device selector with a
// waiting box up. A profile with isSignedOut set gets the callback straight away.
void Profile_ChooseSaveDevice(Profile* profile, int32_t forceSelector, PlayerSaveCallback callback, uintptr_t context, int32_t changesSaveDevice)
{
    constexpr uint32_t kLongTextLength = 2048;
    if (profile->isSignedOut)
    {
        if (callback)
            callback(context, profile);
        return;
    }

    auto* request = static_cast<PlayerSaveRequest*>(Mem_Alloc(sizeof(PlayerSaveRequest)));
    request->callback = callback;
    request->context = context;
    request->waitingScene = kNoSceneId;
    request->profile = profile;
    request->forceSelector = forceSelector;
    request->changesSaveDevice = changesSaveDevice;
    request->mountsRunning = 0;
    request->isAfterDeviceRemoval = 0;

    if (!profile->isGuest)
    {
        char16_t text[kLongTextLength] = {};
        if (g_gameText)
        {
            GameText_GetFrontEnd("storage_waitforstorage", text, kLongTextLength, 1);
            request->waitingScene = static_cast<int32_t>(MessageBox_ShowWithoutButtons(profile, nullptr, text));
        }
        if (g_app)
            ++WaitingScene(request->waitingScene)->hideCount;
        Profile_UnmountStorage(profile, changesSaveDevice);
        if (changesSaveDevice)
            profile->isSaveDeviceSettled = 0;
        SaveQueue_RequestSave(profile, forceSelector, request, changesSaveDevice);
        return;
    }

    char16_t waiting[kLongTextLength] = {};
    GameText_GetFrontEnd("storage_waitforsponsor", waiting, kLongTextLength, 1);
    void* world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    request->waitingScene = static_cast<int32_t>(MessageBox_ShowWithoutButtons(profile, world, waiting));
    ++WaitingScene(request->waitingScene)->hideCount;

    // The sponsor's name is narrow, so every "%s" past the first character becomes "%S".
    char16_t format[kLongTextLength] = {};
    GameText_GetFrontEnd("storage_sponsorchangedevice", format, kLongTextLength, 1);
    for (size_t i = 1; format[i - 1]; ++i)
    {
        if (format[i - 1] == u'%' && format[i] == u's')
            format[i] = u'S';
    }
    char16_t text[kLongTextLength] = {};
    WString_Printf(text, kLongTextLength, format, Sponsor(profile->sponsorPad)->userName.c_str());

    const int32_t sponsor = profile->sponsorPad;
    world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    const int32_t scene = MessageBox_ShowYesNo(Sponsor(sponsor), world, text, "ChooseStorageDevice",
                                               Storage_OnSponsorChooseDevice, request, "cancel",
                                               StorageInserted_OnContinueWithoutSave, request,
                                               StorageInserted_OnContinueWithoutSave, request, 1);
    // The Xbox stores it for sponsor 255 too, past the end of the array.
    if (sponsor >= 0 && sponsor < static_cast<int32_t>(std::size(g_sponsorStorageBoxIds)))
        g_sponsorStorageBoxIds[sponsor] = scene;
}

// 0x8228DC50. Unmounts the profile's content database, and with detachesSaveDevice set its save one too unless
// they're the same.
void Profile_UnmountStorage(Profile* profile, int32_t detachesSaveDevice)
{
    if (profile->isGuest || profile->isSignedOut)
        return;
    const uint32_t content = Profile_GetContentDatabase(profile);
    const bool shared = Profile_GetSaveDatabase(profile) == content;
    const uint32_t database = Profile_GetContentDatabase(profile);
    if (database != kNoStorageDatabase)
    {
        Profile_SetContentDeviceReady(profile, 0);
        Profile_SetContentDevice(profile, 0);
        Profile_SetContentDatabase(profile, kNoStorageDatabase);
        IoThread_Kick();
        FileManager_UnmountDatabase(static_cast<uint8_t>(database));
        g_storageDatabasesInUse[database - kFirstStorageDatabase] = 0;
    }
    if (!detachesSaveDevice || shared)
        return;
    const uint32_t save = Profile_GetSaveDatabase(profile);
    if (save == kNoStorageDatabase)
        return;
    Profile_SetSaveDeviceReady(profile, 0);
    Profile_SetSaveDevice(profile, 0);
    Profile_SetSaveDatabase(profile, kNoStorageDatabase);
    IoThread_Kick();
    FileManager_UnmountDatabase(static_cast<uint8_t>(save));
    g_storageDatabasesInUse[save - kFirstStorageDatabase] = 0;
}

// 0x8228DD98. The save queue's callback once the device selector closes: mounts the chosen device's databases,
// or without a device asks whether to go on without saving.
void Storage_OnDeviceSelectorClosed(void* arg, Profile* profile)
{
    auto* request = static_cast<PlayerSaveRequest*>(arg);
    Profile_MountContent(profile);
    if (Profile_IsContentDeviceReady(profile))
    {
        // Port only: both mounts are counted before the first starts. The Xbox counts each as it starts, so a first
        // one that ends early frees the request under the second.
        request->mountsRunning += request->changesSaveDevice ? 2 : 1;
        if (request->changesSaveDevice)
        {
            Profile_SetSaveDevice(profile, Profile_GetContentDevice(profile));
            Profile_SetSaveDeviceReady(profile, 1);
            const uint32_t save = TakeStorageDatabase();
            Profile_SetSaveDatabase(profile, save);
            MountForRequest(request, profile, save);
        }
        const uint32_t content = TakeStorageDatabase();
        Profile_SetContentDatabase(profile, content);
        MountForRequest(request, profile, content);
        return;
    }

    if (request->changesSaveDevice)
    {
        Profile_SetSaveDevice(profile, Profile_GetContentDevice(profile));
        Profile_SetSaveDeviceReady(profile, 0);
    }
    constexpr uint32_t kLongTextLength = 2048;
    char16_t text[kLongTextLength] = {};
    GameText_GetFrontEnd(request->changesSaveDevice ? "storage_cancelsavedevice" : "storage_cancelsavedevicecontent", text,
                         kLongTextLength, 1);
    const int32_t pad = profile->padIndex;
    if (request->waitingScene != kNoSceneId)
    {
        const uint32_t scene = static_cast<uint32_t>(request->waitingScene);
        App_CloseScene(g_app, &scene, 1);
        request->waitingScene = kNoSceneId;
    }
    g_storageMessageBoxIds[pad] = MessageBox_ShowYesNo(profile, nullptr, text, "continue",
                                               StorageInserted_OnContinueWithoutSave, request,
                                               "ChooseStorageDevice", Storage_OnChooseDevice, request, nullptr, nullptr, 1);
}

// 0x8228E368. "ChooseStorageDevice": detaches and queues the device selector again.
bool Storage_OnChooseDevice(void* arg, Profile* owner)
{
    auto* request = static_cast<PlayerSaveRequest*>(arg);
    g_storageMessageBoxIds[owner->padIndex] = kNoSceneId;
    Profile_UnmountStorage(owner, request->changesSaveDevice);
    SaveQueue_RequestSave(owner, 1, request, request->changesSaveDevice);
    GiveUpWaitingScene(request);
    g_isStoragePromptDone = 1;
    return true;
}

// 0x8228E3E8. Ends the request without a device: runs its callback and frees it.
bool StorageInserted_OnContinueWithoutSave(void* arg, Profile* owner)
{
    auto* request = static_cast<PlayerSaveRequest*>(arg);
    g_storageMessageBoxIds[owner->padIndex] = kNoSceneId;
    if (request)
    {
        if (request->changesSaveDevice)
            owner->isSaveDeviceSettled = 1;
        if (request->callback)
            request->callback(request->context, request->profile);
        GiveUpWaitingScene(request);
        Mem_Free(request);
    }
    g_storageBoxState = 0;
    g_isStoragePromptDone = 1;
    return true;
}

// 0x8228E4A8
bool StorageInserted_OnContinue(void* data, Profile* owner)
{
    g_storageMessageBoxIds[owner->padIndex] = kNoSceneId;
    owner->canSave = 1;
    if (data)
        Mem_Free(data);
    g_storageBoxState = 0;
    return true;
}

// 0x8228E500. A mount of Storage_OnDeviceSelectorClosed's has finished; the last one ends the request.
void Storage_OnDeviceMounted(IoResult*, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    auto* request = static_cast<PlayerSaveRequest*>(data->callbackData);
    if (!request)
    {
        g_isStoragePromptDone = 1;
        Mem_Free(data);
        return;
    }
    if (request->changesSaveDevice)
        request->profile->isSaveDeviceSettled = 1;
    if (!--request->mountsRunning)
    {
        if (request->isAfterDeviceRemoval && request->changesSaveDevice && request->profile)
            g_checksNewStorage[request->profile->padIndex] = 1;
        else
            g_storageBoxState = 0;
        if (request->callback)
            request->callback(request->context, request->profile);
        GiveUpWaitingScene(request);
        Mem_Free(request);
        g_isStoragePromptDone = 1;
    }
    Mem_Free(data);
}

// 0x8228E5F8. "ChooseStorageDevice" for a guest: queues the device selector for it.
bool Storage_OnSponsorChooseDevice(void* arg, Profile* owner)
{
    auto* request = static_cast<PlayerSaveRequest*>(arg);
    if (Profile_GetContentDatabase(owner) != kNoStorageDatabase)
        Profile_UnmountStorage(owner, request->changesSaveDevice);
    --WaitingScene(request->waitingScene)->hideCount;
    SaveQueue_RequestSave(owner, request->forceSelector, request, request->changesSaveDevice);
    return true;
}

// 0x8228E688. Opens the system UI's state 6 for a profile with isAlive set, unless a sign-out is pending.
bool DlcCorrupt_OnYes(void*, Profile* owner)
{
    if (!g_isSignOutPending && owner->isAlive)
    {
        g_marketplaceRequest.profile = owner;
        g_marketplaceRequest.entryPoint = 0;
        g_marketplaceRequest.offerIdHigh = -1;
        g_marketplaceRequest.offerIdLow = 0;
        g_marketplaceRequest.contentCategories = -1;
        if (g_systemUIState != kSystemUiDeviceSelector)
            SystemUI_SetState(kSystemUiDeviceSelector);
    }
    g_dlcCorruptMessageBoxId = -1;
    return true;
}

// 0x8228E710
bool DlcCorrupt_OnNo(void*, Profile*)
{
    g_dlcCorruptMessageBoxId = -1;
    return true;
}

// 0x8228B2E0. A guest looks in its sponsor's storage; false for a profile without a storage database.
bool Storage_FindAssetsByType(AssetIdList* list, uint32_t type, Profile* profile)
{
    uint32_t database = kNoStorageDatabase;
    if (profile)
    {
        if (profile->isGuest)
            profile = Profile_FindLocal(profile->sponsorPad);
        if (profile->isSignedOut || !Profile_IsContentDeviceReady(profile))
            return false;
        database = static_cast<uint8_t>(Profile_GetContentDatabase(profile));
        if (database < kFirstStorageDatabase || database > kLastStorageDatabase)
            return false;
    }
    AssetIdList* found = list;
    AssetDatabase_FindByType(type, static_cast<uint8_t>(database), &found);
    return true;
}

// 0x8228D208. Loads the DLC bundle once its package is listed, asks about corrupt DLC, rebuilds the menus once a
// storage prompt is done, and asks the players whose storage was inserted whether to use the save on it.
void Storage_Update()
{
    constexpr uint32_t kUpdateTextLength = 256;
    if (g_dlcPackageFound)
    {
        if (!g_isDlcBundleLoaded && g_session.hasFirstPlayer)
        {
            const AssetId id = AssetId_FromName("aid_bundle_banjoxdlc_dlccommon", 0);
            AssetBundle_Load(nullptr, &id, true, true, false);
            g_isDlcBundleLoaded = 1;
        }
        g_dlcPackageFound = false;
        ++g_loadedDlcCount;
    }

    if (g_isDlcCorrupt)
    {
        char16_t text[kUpdateTextLength] = {};
        GameText_GetFrontEnd("storage_dlccorrupt", text, kUpdateTextLength, 1);
        Profile* const owner = g_corruptDlcPad == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(g_corruptDlcPad);
        g_dlcCorruptMessageBoxId = MessageBox_ShowYesNo(owner, nullptr, text, "mpfrontend_yes", DlcCorrupt_OnYes, nullptr,
                                              "mpfrontend_no", DlcCorrupt_OnNo, nullptr, nullptr, nullptr, 1);
        g_isDlcCorrupt = 0;
        g_corruptDlcPad = -1;
    }

    if (g_isStoragePromptDone)
    {
        if (g_storageSceneToClose != kNoSceneId)
        {
            const uint32_t scene = static_cast<uint32_t>(g_storageSceneToClose);
            App_CloseScene(g_app, &scene, 1);
            g_storageSceneToClose = kNoSceneId;
        }
        FrontEnd_Get();
        FrontEnd_RebuildMenus();
        CloseFirstScene(kPhotoAlbumScene);
        CloseFirstScene(kReplayAlbumScene);
        FrontEnd_OnMenusRebuilt();
        g_isStoragePromptDone = 0;
    }

    for (int32_t pad = 0; pad < 4; ++pad)
    {
        if (!g_checksNewStorage[pad])
            continue;
        if (Profile* const profile = Profile_FindLocal(pad))
        {
            if (Player_HasSaveOnStorage(profile))
            {
                char16_t text[kUpdateTextLength] = {};
                GameText_GetFrontEnd("storage_insertedexisting", text, kUpdateTextLength, 1);
                const int32_t owner = profile->padIndex;
                auto* const request = static_cast<PlayerSaveRequest*>(Mem_Alloc(sizeof(PlayerSaveRequest)));
                request->callback = nullptr;
                request->context = 0;
                request->profile = profile;
                request->waitingScene = kNoSceneId;
                request->forceSelector = 1;
                request->changesSaveDevice = 1;
                request->mountsRunning = 0;
                request->isAfterDeviceRemoval = 1;
                g_storageMessageBoxIds[owner] = MessageBox_ShowWithContext(
                    profile, nullptr, text, "continue", StorageInserted_OnContinue, request, "continuewithoutsave",
                    StorageInserted_OnContinueWithoutSave, request, "ChooseStorageDevice", Storage_OnChooseDevice, request, 1);
            }
            else
            {
                g_storageBoxState = 0;
            }
        }
        g_checksNewStorage[pad] = 0;
    }
}

namespace
{
constexpr int32_t kSaveSlots = 3;
constexpr uint32_t kErrorAlreadyExists = 183;
constexpr uint32_t kFlagYAxisInverted = 0x3F;
constexpr uint32_t kFlagVibrationOff = 0x40;

// XPROFILE_GAMER_YAXIS_INVERSION and XPROFILE_OPTION_CONTROLLER_VIBRATION.
constexpr uint32_t kGamerSettingIds[2] = {0x10040002, 0x10040003}; // 0x8210828C

// Inlined: the profile whose storage a guest uses.
Profile* StorageProfile(Profile* profile)
{
    if (!profile)
        profile = g_session.players[0];
    if (profile->isGuest)
        profile = Profile_FindLocal(profile->sponsorPad);
    return profile;
}
} // namespace

// 0x824E89A8. Looks for save slot 0, then slot 1, in the profile's save database.
bool Player_HasSaveOnStorage(Profile* profile)
{
    AssetId id;
    if (Player_GetSaveSlotAssetId(0, &id) && Storage_ContainsAsset(&id, profile, true, false))
        return true;
    return Player_GetSaveSlotAssetId(1, &id) && Storage_ContainsAsset(&id, profile, true, false);
}

// 0x824E8A48. A first load sets the brightness and volume counters to their defaults, whether or not it worked.
bool Player_LoadSaveSync(Profile* profile)
{
    if (g_demoFlag[0])
        return true;
    bool loaded = Player_LoadSaveSlotSync(profile, 0);
    if (!loaded)
        loaded = Player_LoadSaveSlotSync(profile, 1);
    if (!(profile->globalFlags->data[kDefaultsFlag >> 3] & (1 << (kDefaultsFlag & 7))))
    {
        SetCounter(profile, kCounterBrightness, 50);
        SetCounter(profile, kCounterContrast, 50);
        SetCounter(profile, kSfxVolumeCounter, 100);
        SetCounter(profile, kMusicVolumeCounter, 100);
        SetCounter(profile, kSpeechVolumeCounter, 100);
        Player_SetFlag(profile, 1, kDefaultsFlag, true);
    }
    if (g_session.hasFirstPlayer && g_session.players[0] == profile)
        Settings_ApplyBrightnessAndVolumes(profile);
    return loaded;
}

// 0x824E8B88
void Player_ResetForNewGame(Profile* profile)
{
    // 0x82146028: the counters a new game keeps.
    static constexpr uint32_t kKeptCounters[25] = {1,    2,    3,    4,    0x4A, 8,    9,    10,   11,
                                                   0x4D, 0x4E, 0x4F, 0x50, 0x51, 0x52, 0x53, 0x54, 0x56,
                                                   0x57, 0x58, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6};
    // The set 1 flags that give their set 0 flag on a new game.
    static constexpr struct
    {
        uint32_t from;
        uint32_t to;
    } kCarriedFlags[] = {{0x10E, 0x703}, {0x110, 0x705}, {0x10D, 0x702}, {0x10C, 0x701}, {0x10B, 0x700},
                         {0x10F, 0x704}, {0x111, 0x706}, {0x7D, 0x4ED},  {0x7E, 0x4EE},  {0x7F, 0x4EF},
                         {0x80, 0x4F0},  {0x81, 0x4F1},  {0x82, 0x4F2},  {0x83, 0x4F3}};

    std::memset(profile->progressFlags->data, 0, profile->progressFlags->size);
    std::memset(profile->collectedNotes->data, 0, profile->collectedNotes->size);
    int32_t kept[std::size(kKeptCounters)];
    for (size_t i = 0; i < std::size(kKeptCounters); ++i)
        kept[i] = profile->counters[kKeptCounters[i]];
    std::memset(profile->counters, 0, 4 * g_gameStateDefinition.counterCount);
    Player_NoteProgressTime(profile);
    for (size_t i = 0; i < std::size(kKeptCounters); ++i)
        SetCounter(profile, kKeptCounters[i], kept[i]);

    ProfileVolatileData* const set0 = profile->flags;
    const uint8_t bits = set0->data[131];
    const bool keep1049 = (bits >> 1) & 1;
    const bool keep1050 = (bits >> 2) & 1;
    if (g_gameStateDefinition.clearsFlags)
        std::memset(set0->data, 0, set0->size);
    if (g_gameStateDefinition.clearsVolatileFlags)
        std::memset(profile->volatileFlags->data, 0, profile->volatileFlags->size);
    if (keep1049)
        Player_SetFlag(profile, 0, 0x419, true);
    if (keep1050)
        Player_SetFlag(profile, 0, 0x41A, true);
    for (const auto& flag : kCarriedFlags)
    {
        if (profile->globalFlags->data[flag.from >> 3] & (1 << (flag.from & 7)))
            Player_SetFlag(profile, 0, flag.to, true);
    }
    Player_SetFlag(profile, 0, 0x25, true);
    g_returnsToFrontend = 1;
}

// 0x824E8F30. The bit sets in bytes, rounded up, and the counters plus eight words.
uint32_t Player_GetSaveDataSize()
{
    const GameStateDefinition& state = g_gameStateDefinition;
    return ((state.volatileFlagCount + 7) >> 3) + ((state.globalFlagCount + 7) >> 3) +
           ((state.flagCount + 7) >> 3) + ((g_progressBitCount + 7) >> 3) + ((g_collectableBitCount + 7) >> 3) +
           4 * (state.counterCount + 8);
}

// 0x824E8FE8
bool Player_GetSaveSlotAssetId(int32_t slot, AssetId* id)
{
    const AssetId ids[kSaveSlots] = {AssetId_FromName("aid_misc_banjox_gamesave_save0", 0),
                                     AssetId_FromName("aid_misc_banjox_gamesave_save1", 0),
                                     AssetId_FromName("aid_misc_banjox_gamesave_save2", 0)};
    *id = ids[slot];
    return true;
}

// 0x824E8570. Applies each finished load and runs its callback; a slot 0 save that doesn't apply falls back to
// slot 1. A first load sets the brightness and volume counters to their defaults.
void Player_ProcessFinishedSaveLoads()
{
    for (auto it = g_pendingSaveLoads.begin(); it != g_pendingSaveLoads.end();)
    {
        SaveLoadRequest* request = *it;
        if (request->isFinished != 1)
        {
            ++it;
            continue;
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        it = g_pendingSaveLoads.erase(it);

        Profile* profile = request->profile;
        const bool applied = request->saveData && Player_ApplySaveData(profile, request->saveData, request->saveSize);
        const auto box = static_cast<uint32_t>(request->loadingBox);
        App_CloseScene(g_app, &box, 1);
        if (applied)
        {
            if (!(profile->globalFlags->data[kDefaultsFlag >> 3] & (1 << (kDefaultsFlag & 7))))
            {
                SetCounter(profile, kCounterBrightness, 50);
                SetCounter(profile, kCounterContrast, 50);
                SetCounter(profile, kSfxVolumeCounter, 100);
                SetCounter(profile, kMusicVolumeCounter, 100);
                SetCounter(profile, kSpeechVolumeCounter, 100);
                Player_SetFlag(profile, 1, kDefaultsFlag, true);
            }
            if (g_session.hasFirstPlayer && g_session.players[0] == profile)
                Settings_ApplyBrightnessAndVolumes(profile);
            request->callback(request->profile, request->context, true);
        }
        else if (!request->slot)
        {
            Player_LoadSaveAsync(request->profile, 1, request->callback, request->context);
        }
        else
        {
            request->callback(request->profile, request->context, false);
        }
        if (request->saveData)
            Asset_Release(request->saveData);
        Mem_Free(request);
    }
}

// 0x824E8838. Writes the player's progress to save slot 0 and keeps a copy for AutoSave_Update to write to
// slot 1. A save that fails to start still counts as in flight, so no later one starts.
bool Player_SaveGame(Profile* player)
{
    if (!player->canSave)
        return false;
    if (g_savesInFlight.load() > 0 || player->isGuest || player->isSignedOut)
        return false;
    MultiplayerOptions_WriteCounters(MultiplayerOptions_Get());
    char16_t name[kSaveNameSize] = {};
    WString_CopyN(name, kSaveNameSize, g_saveDisplayName, kSaveNameSize - 1);
    AssetId id;
    Player_GetSaveSlotAssetId(0, &id);
    const uint32_t size = Player_GetSaveDataSize();
    auto* data = static_cast<uint8_t*>(Mem_Alloc(size));
    void* copy = Mem_Alloc(size);
    std::memset(data, 0, size);
    if (Player_WriteSaveData(player, data))
        std::memcpy(copy, data, size);
    auto* backup = static_cast<SaveBackup*>(Mem_Alloc(sizeof(SaveBackup)));
    backup->saveCopy = copy;
    backup->profile = player;
    if (!Storage_SaveAssetAsync(&id, name, reinterpret_cast<uintptr_t>(data), Player_FetchSaveData,
                                Player_OnSaveWritten, backup, player, true))
    {
        Mem_Free(data);
        Mem_Free(copy);
        Mem_Free(backup);
    }
    ++g_savesInFlight;
    player->hasUnsavedProgress = 0;
    player->firstUnsavedTime = Time_SinceStartup();
    return true;
}

// 0x824E9070. Writes the flag set's bits from bit 1 on into out and returns the bytes written.
uint32_t Player_WriteSaveFlagBits(Profile* profile, int32_t set, uint8_t* out)
{
    const uint32_t count = FlagCount(set);
    const uint32_t bytes = (count + 7) >> 3;
    ProfileVolatileData* bits = BitArray_Create(8 * bytes);
    const ProfileVolatileData* flags = (&profile->flags)[set];
    std::memset(bits->data, 0, bits->size);
    for (uint32_t i = 1; i < count; ++i)
    {
        if (flags->data[i >> 3] & (1 << (i & 7)))
            bits->data[i >> 3] |= static_cast<uint8_t>(1 << (i & 7));
    }
    std::memcpy(out, bits->data, bytes);
    Mem_Free(bits);
    return bytes;
}

// 0x824E9148. The save: a 32-byte header (version 1.0, a set byte and the section sizes), the three flag sets,
// the counters, then the two bit sets of g_collectableBitCount and g_progressBitCount bits.
bool Player_WriteSaveData(Profile* profile, uint8_t* out)
{
    const GameStateDefinition& state = g_gameStateDefinition;
    auto* header = reinterpret_cast<SaveHeader*>(out);
    header->isValid = 1;
    header->version = kSaveVersion;
    header->flagBytes = (state.flagCount + 7) >> 3;
    header->globalFlagBytes = (state.globalFlagCount + 7) >> 3;
    header->counterCount = state.counterCount;
    header->bits100BCBytes = (g_progressBitCount + 7) >> 3;
    header->bits100B8Bytes = (g_collectableBitCount + 7) >> 3;
    header->volatileFlagBytes = (state.volatileFlagCount + 7) >> 3;

    uint8_t* cursor = out + sizeof(SaveHeader);
    cursor += Player_WriteSaveFlagBits(profile, 0, cursor);
    cursor += Player_WriteSaveFlagBits(profile, 1, cursor);
    cursor += Player_WriteSaveFlagBits(profile, 2, cursor);
    std::memcpy(cursor, profile->counters, 4 * state.counterCount);
    cursor += 4 * header->counterCount;

    const uint32_t bytesB8 = (g_collectableBitCount + 7) >> 3;
    ProfileVolatileData* bits = BitArray_Create(8 * bytesB8);
    std::memset(bits->data, 0, bits->size);
    std::memcpy(bits->data, profile->collectedNotes->data, profile->collectedNotes->size);
    std::memcpy(cursor, bits->data, bytesB8);
    cursor += bytesB8;
    Mem_Free(bits);

    const uint32_t bytesBC = (g_progressBitCount + 7) >> 3;
    bits = BitArray_Create(8 * bytesBC);
    if (bits)
    {
        std::memset(bits->data, 0, bits->size);
        std::memcpy(bits->data, profile->progressFlags->data, profile->progressFlags->size);
    }
    std::memcpy(cursor, bits->data, bytesBC);
    Mem_Free(bits);
    return true;
}

// 0x824E9380. Reads the flag set's bits from data, bytes long; false when they're too few for the set.
bool Player_ReadSaveFlagBits(Profile* profile, int32_t set, const uint8_t* data, uint32_t bytes)
{
    const uint32_t count = FlagCount(set);
    if (static_cast<int32_t>(8 * bytes) < static_cast<int32_t>(count))
        return false;
    ProfileVolatileData* bits = BitArray_Create(count);
    std::memcpy(bits->data, data, (count + 7) >> 3);
    std::memcpy((&profile->flags)[set]->data, bits->data, bits->size);
    Mem_Free(bits);
    return true;
}

namespace
{
// The flags Player_ApplySaveData sets in sets 1 and 0 for each of the profile's otherTitleSaves.
struct OtherTitleFlags
{
    uint32_t set1;
    uint32_t set0;
};
constexpr OtherTitleFlags kOtherTitleFlags[] = {
    {0x10E, 0x703}, {0x110, 0x705}, {0x10D, 0x702}, {0x10C, 0x701}, {0x10B, 0x700}, {0x10F, 0x704}, {0x111, 0x706},
    {0x7D, 0x4ED},  {0x7E, 0x4EE},  {0x7F, 0x4EF},  {0x80, 0x4F0},  {0x81, 0x4F1},  {0x82, 0x4F2},  {0x83, 0x4F3}};
constexpr uint32_t kAchievementWhatsThatSmell = 41;

// Inlined twice: copies a bit set's bytes from the save into bits, through a set of its own.
void ReadSaveBits(ProfileVolatileData* bits, const uint8_t* data, uint32_t count)
{
    ProfileVolatileData* read = BitArray_Create(count);
    std::memcpy(read->data, data, (count + 7) >> 3);
    std::memset(bits->data, 0, bits->size);
    std::memcpy(bits->data, read->data, read->size);
    Mem_Free(read);
}
} // namespace

// 0x824E9410. Applies a save Player_WriteSaveData wrote when its header matches the game state's sizes. The set 1
// flags of the other titles' saves are overwritten by the save's set 1, and the size check skips the last bit set.
bool Player_ApplySaveData(Profile* profile, const void* data, uint32_t size)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    SaveHeader header;
    std::memcpy(&header, bytes, sizeof(header));
    if (header.version != kSaveVersion || !header.isValid)
        return false;
    if (Player_GetSaveDataSize() > size)
        return false;
    const GameStateDefinition& state = g_gameStateDefinition;
    if (header.globalFlagBytes != (state.globalFlagCount + 7) >> 3 || header.flagBytes != (state.flagCount + 7) >> 3 ||
        header.volatileFlagBytes != (state.volatileFlagCount + 7) >> 3 ||
        header.bits100B8Bytes != (g_collectableBitCount + 7) >> 3 || header.counterCount != state.counterCount ||
        header.bits100BCBytes != (g_progressBitCount + 7) >> 3)
        return false;

    const uint8_t* cursor = bytes + sizeof(SaveHeader);
    Player_ReadSaveFlagBits(profile, 0, cursor, header.flagBytes);
    cursor += header.flagBytes;
    for (uint32_t i = 0; i < std::size(kOtherTitleFlags); ++i)
    {
        if (!profile->otherTitleSaves[i])
            continue;
        Player_SetFlag(profile, 1, kOtherTitleFlags[i].set1, true);
        Player_SetFlag(profile, 0, kOtherTitleFlags[i].set0, true);
    }
    Player_ReadSaveFlagBits(profile, 1, cursor, header.globalFlagBytes);
    cursor += header.globalFlagBytes;
    Player_ReadSaveFlagBits(profile, 2, cursor, header.volatileFlagBytes);
    cursor += header.volatileFlagBytes;
    if (state.counterCount == header.counterCount)
        std::memcpy(profile->counters, cursor, 4 * state.counterCount);
    cursor += 4 * header.counterCount;

    ReadSaveBits(profile->collectedNotes, cursor, g_collectableBitCount);
    cursor += header.bits100B8Bytes;
    ReadSaveBits(profile->progressFlags, cursor, g_progressBitCount);
    if (bytes + size < cursor)
        return false;

    Achievements_QueueFlagged(profile);
    if (profile->globalFlags->data[kAchievementWhatsThatSmell >> 3] & (1 << (kAchievementWhatsThatSmell & 7)))
        profile->hasDevAchievement = 1;
    if (profile->hasDevAchievement)
        Player_AwardAchievement(profile, kAchievementWhatsThatSmell);
    if (g_session.hasFirstPlayer && g_session.players[0]->profileKey == profile->profileKey)
        MultiplayerOptions_ReadCounters(MultiplayerOptions_Get());
    return true;
}

// 0x824E92F8. The save's fetch: saveData is the save data itself.
bool Player_FetchSaveData(uintptr_t saveData, void** data, uint32_t* size)
{
    *data = reinterpret_cast<void*>(saveData);
    *size = Player_GetSaveDataSize();
    return true;
}

// 0x824E9330. A save is written: the slot 0 one hands its copy over for slot 1, and the slot 1 one ends the save.
void Player_OnSaveWritten(IoResult*, void* userData)
{
    if (!userData)
    {
        --g_savesInFlight;
        return;
    }
    auto* backup = static_cast<SaveBackup*>(userData);
    backup->profile->hasBackupToWrite = 1;
    backup->profile->backupSave = backup->saveCopy;
    Mem_Free(backup);
}

// 0x822649E8. Saves each player a minute after their last save, or ten seconds after their last progress, except
// on the main menu; writes each finished save's copy to slot 1, then applies finished loads.
void AutoSave_Update()
{
    for (int32_t i = 0; i < g_session.playerCount; ++i)
    {
        Profile* player = g_session.players[i];
        if (!player)
            continue;
        if (player->hasUnsavedProgress && g_savesInFlight.load() <= 0 && player->canSave && !player->isGuest && !player->isSignedOut)
        {
            const GameWorld* world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
            bool save = false;
            if (!world || !Movie_SameAsset(&g_mainMenuSceneId, world))
            {
                save = Time_SinceStartup() - player->firstUnsavedTime >= kSaveInterval ||
                       Time_SinceStartup() - player->lastProgressTime >= kProgressSaveDelay;
            }
            if (save)
                Player_SaveGame(player);
        }
        if (player->hasBackupToWrite && player->canSave && !player->isGuest && !player->isSignedOut)
        {
            char16_t name[kSaveNameSize] = {};
            WString_CopyN(name, kSaveNameSize, g_saveDisplayName, kSaveNameSize - 1);
            AssetId id;
            Player_GetSaveSlotAssetId(1, &id);
            void* data = player->backupSave;
            if (!Storage_SaveAssetAsync(&id, name, reinterpret_cast<uintptr_t>(data), Player_FetchSaveData,
                                        Player_OnSaveWritten, nullptr, player, true))
                Mem_Free(data);
            player->hasBackupToWrite = 0;
            player->backupSave = nullptr;
        }
    }
    Player_ProcessFinishedSaveLoads();
}

// 0x824E9990
bool Player_LoadSaveSlotSync(Profile* profile, int32_t slot)
{
    AssetId id;
    if (!Player_GetSaveSlotAssetId(slot, &id))
        return false;
    void* const data = Storage_LoadAssetSync(&id, profile, 1, 0, 0);
    if (!data)
        return false;
    const bool applied = Player_ApplySaveData(profile, data, Asset_GetSize(data));
    Asset_Release(data);
    return applied;
}

// 0x824E9A28. Starts loading the slot's save with a "Loading" box up; false when the slot has no asset id.
bool Player_LoadSaveAsync(Profile* profile, int32_t slot, PlayerLoadCallback callback, uintptr_t context)
{
    AssetId id;
    if (!Player_GetSaveSlotAssetId(slot, &id))
        return false;
    auto* request = static_cast<SaveLoadRequest*>(Mem_Alloc(sizeof(SaveLoadRequest)));
    request->isFinished = 0;
    request->profile = profile;
    request->slot = slot;
    request->callback = callback;
    request->context = context;
    if (Storage_LoadAssetAsync(&id, nullptr, Player_OnSaveLoadComplete, request, profile, true))
    {
        request->loadingBox = static_cast<int32_t>(MessageBox_ShowWithoutButtons(profile, nullptr, u"Loading"));
        ++WaitingScene(request->loadingBox)->hideCount;
        Player_AddPendingSaveLoad(&request);
    }
    else
    {
        Mem_Free(request);
    }
    return true;
}

// 0x824E9B18. Keeps the loaded data unless the load failed, then marks the request done.
void Player_OnSaveLoadComplete(IoResult* result, void* userData)
{
    auto* request = static_cast<SaveLoadRequest*>(userData);
    if (result->status)
    {
        request->saveData = nullptr;
        request->saveSize = 0;
    }
    else
    {
        request->saveData = result->buffer;
        request->saveSize = result->size;
    }
    std::atomic_thread_fence(std::memory_order_release);
    request->isFinished = 1;
}

// 0x824E9B50
void Player_AddPendingSaveLoad(SaveLoadRequest** request)
{
    g_pendingSaveLoads.push_back(*request);
}

// 0x8228F978. Posts AssetRequest_PostRemove's request for the asset to the profile's content database, or its
// sponsor's for a guest, and waits for it; nothing without an id, a profile or a ready database.
void Storage_RemoveAssetSync(const AssetId* id, Profile* profile)
{
    if (!*id || !profile)
        return;
    const AssetKey key(*id);
    AssetRequestData data = {};
    if (profile->isGuest)
        profile = Profile_FindLocal(profile->sponsorPad);
    const uint32_t database = Profile_GetContentDatabase(profile);
    if (database < kFirstStorageDatabase || database > kLastStorageDatabase || profile->isSignedOut ||
        !Profile_IsContentDeviceReady(profile))
        return;
    data.event = AssetGet_TakeEvent();
    AssetRequest_PostRemove(&key, static_cast<uint8_t>(database), &data);
    IoThread_Kick();
    platform::WaitEvent(data.event);
    g_syncLoadCount.fetch_sub(1);
}

// 0x8228FA80. Whether the device has room for two saves, plus size bytes when onSaveDevice is clear.
bool Storage_HasFreeSpace(Profile* profile, uint32_t size, int32_t onSaveDevice)
{
    const uint32_t device = onSaveDevice ? static_cast<uint32_t>(Profile_GetSaveDevice(profile))
                                : static_cast<uint32_t>(Profile_GetContentDevice(profile));
    XDeviceData data;
    XamContentGetDeviceData(device, &data);
    uint32_t needed = 0;
    if (!onSaveDevice)
        needed = XContentCalculateSize(size, 0);
    needed += 2 * XContentCalculateSize(Player_GetSaveDataSize(), 0);
    return needed <= static_cast<uint32_t>(data.freeBytes);
}

// 0x82286D58. Mirrors the Y-axis inversion and vibration profile settings into progress flags 0x3F and 0x40.
void Player_ApplyProfileSettingFlags(Profile* profile)
{
    uint32_t size = 0;
    XUserReadProfileSettings(0, static_cast<uint32_t>(profile->padIndex), 2, kGamerSettingIds, &size, nullptr, nullptr);
    void* const results = Mem_Alloc(size);
    if (!XUserReadProfileSettings(0, static_cast<uint32_t>(profile->padIndex), 2, kGamerSettingIds, &size, results,
                                  nullptr))
    {
        if (XUserProfileSetting_IsPositive(results, 0))
            Player_SetFlag(profile, 1, kFlagYAxisInverted, true);
        else
            Player_ClearProgressBit(profile, 1, kFlagYAxisInverted);
        if (XUserProfileSetting_IsPositive(results, 1))
            Player_ClearProgressBit(profile, 1, kFlagVibrationOff);
        else
            Player_SetFlag(profile, 1, kFlagVibrationOff, true);
    }
    if (results)
        Mem_Free(results);
}

// 0x82286E48. Gamma from counters 242 and 243 (0 to 100 maps to 0.75 to 1.25), then the Sfx, Music and Speech
// volumes once the audio managers are up.
void Settings_ApplyBrightnessAndVolumes(Profile* profile)
{
    const float gamma0 = static_cast<float>(profile->counters[kCounterBrightness]) * 0.01f * 0.5f + 0.75f;
    if (g_displayBrightness != gamma0)
    {
        g_displayBrightness = gamma0;
        GammaRamp_Update();
    }
    const float gamma1 =
        static_cast<float>(static_cast<uint32_t>(profile->counters[kCounterContrast])) * 0.01f * 0.5f + 0.75f;
    if (g_displayContrast != gamma1)
    {
        g_displayContrast = gamma1;
        GammaRamp_Update();
    }
    if (!g_audioReady)
        return;
    g_sfxVolume = static_cast<float>(static_cast<uint32_t>(profile->counters[kSfxVolumeCounter])) * 0.01f;
    Audio_FadeCategory("Sfx", g_sfxVolume, 0.0f);
    if (!g_audioReady)
        return;
    g_musicVolume = static_cast<float>(static_cast<uint32_t>(profile->counters[kMusicVolumeCounter])) * 0.01f;
    Audio_FadeCategory("Music", g_musicVolume, 0.0f);
    if (!g_audioReady)
        return;
    g_speechVolume = static_cast<float>(static_cast<uint32_t>(profile->counters[kSpeechVolumeCounter])) * 0.01f;
    Audio_FadeCategory("Speech", g_speechVolume, 0.0f);
}

// 0x82288488. Whether the setting's value is above zero, by the type in its id; other types are false.
bool XUserProfileSetting_IsPositive(const void* results, uint32_t index)
{
    const XUserProfileSetting& setting = static_cast<const XUserReadProfileSettingResult*>(results)->settings[index];
    switch (setting.settingId >> 28)
    {
    case 1:
        return setting.value.i32 > 0;
    case 2: // the Xbox tests the int64's low word
        return static_cast<int32_t>(reinterpret_cast<const uint64_t&>(setting.value)) > 0;
    case 3:
        return setting.value.f64 > 0.0;
    case 5:
        return setting.value.f32 > 0.0f;
    case 6:
        return *setting.value.binary.data != 0;
    default:
        return false;
    }
}

// 0x8228F1D0. Whether one of the profile's storage databases holds the asset: the save one with saveDatabase set, the
// DLC one with inDlcDatabase set, else the content one.
bool Storage_ContainsAsset(const AssetId* id, Profile* profile, bool saveDatabase, bool inDlcDatabase)
{
    const AssetKey key(*id);
    if (profile->isSignedOut || (inDlcDatabase && !Profile_IsDlcReady(profile)))
        return false;
    if (saveDatabase)
    {
        if (!Profile_IsSaveDeviceReady(profile))
            return false;
        return FileManager_Contains(&key, static_cast<uint8_t>(Profile_GetSaveDatabase(profile)));
    }
    if (inDlcDatabase)
        return FileManager_Contains(&key, static_cast<uint8_t>(Profile_GetDlcDatabase(profile)));
    if (!Profile_IsContentDeviceReady(profile))
        return false;
    return FileManager_Contains(&key, static_cast<uint8_t>(Profile_GetContentDatabase(profile)));
}

// 0x8228ED60. Posts a load from the profile's save or content database; false when that isn't ready.
bool Storage_LoadAssetAsync(const AssetId* id, void** out, void (*callback)(IoResult*, void*), void* userData,
                            Profile* profile, bool saveDatabase)
{
    const AssetKey key(*id);
    auto* data = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(data, 0, sizeof(AssetRequestData));
    data->outData = out;
    data->callback = callback;
    data->callbackData = userData;
    data->allowsFailure = 1;
    data->id = *id;

    profile = StorageProfile(profile);
    const uint32_t database =
        saveDatabase ? Profile_GetSaveDatabase(profile) : Profile_GetContentDatabase(profile);
    const bool ready = saveDatabase ? Profile_IsSaveDeviceReady(profile) : Profile_IsContentDeviceReady(profile);
    if (static_cast<int32_t>(database) < static_cast<int32_t>(kFirstStorageDatabase) ||
        static_cast<int32_t>(database) > static_cast<int32_t>(kLastStorageDatabase) || profile->isSignedOut || !ready)
    {
        Mem_Free(data);
        return false;
    }
    if (AssetRequest_Post(&key, static_cast<uint8_t>(database), -1, 0, 1, nullptr, AssetRequest_OnLoaded, data) !=
        kErrorAlreadyExists)
        IoThread_Kick();
    if (!ThreadRegistry_GetSlot(platform::CurrentThreadId()))
        LoadingScreen_KeepAlive();
    return true;
}

// 0x8228F550. A save is written: runs its callback, frees its file and lets the saving icon close.
void Storage_OnAsyncSaveWritten(IoResult* result, void* userData)
{
    auto* data = static_cast<AssetRequestData*>(userData);
    if (data->callback)
        data->callback(result, data->callbackData);
    delete data->file;
    Mem_Free(data);
    --g_savingIconHolds;
}

// 0x8228F5C8. Writes what fetch gives for fetchArg to the profile's save or content database, named by tag.
// The saving icon stays up until the write completes.
bool Storage_SaveAssetAsync(const AssetId* id, const char16_t* tag, uintptr_t fetchArg, AssetDataFetch fetch,
                            IoCallback callback, void* userData, Profile* profile, bool saveDatabase)
{
    if (!*id)
        return false;
    const AssetKey key(*id);
    if (!g_session.hasFirstPlayer)
        return false;
    profile = StorageProfile(profile);
    const auto database = static_cast<uint8_t>(saveDatabase ? Profile_GetSaveDatabase(profile)
                                                             : Profile_GetContentDatabase(profile));
    if (profile->isSignedOut)
        return false;
    if (!(saveDatabase ? Profile_IsSaveDeviceReady(profile) : Profile_IsContentDeviceReady(profile)))
        return false;

    auto* data = static_cast<AssetRequestData*>(Mem_Alloc(sizeof(AssetRequestData)));
    std::memset(data, 0, sizeof(AssetRequestData));
    data->fetch = fetch;
    data->callback = callback;
    data->callbackData = userData;
    const int32_t owner = saveDatabase ? Profile_GetSaveDevice(profile) : Profile_GetContentDevice(profile);
    const ContentFileDesc desc(tag, id, nullptr, static_cast<uint32_t>(owner), 0, profile, nullptr);
    data->file = new AssetFileDesc(desc);

    if (!g_savingIconHolds)
    {
        if (g_savingIconScene == -1)
        {
            g_savingIconScene = static_cast<int32_t>(App_OpenScene(g_app, kSavingIconScene, nullptr,
                                                                Player_SlotFromController(profile), 0, 0, 0, 0, 0));
        }
        SavingIcon_ShowText();
        g_savingIconOpen = 1;
        g_savingIconOpenTime = Time_SinceStartup();
    }
    ++g_savingIconHolds;
    AssetRequest_PostAdd(&key, data->file, database, fetchArg, Storage_OnAsyncSaveWritten, data);
    IoThread_Kick();
    return true;
}

// 0x8228F288. A synchronous save is written: wakes its waiter and lets the saving icon close.
void Storage_OnSaveWritten(IoResult*, void* userData)
{
    platform::SetEvent(static_cast<AssetRequestData*>(userData)->event);
    --g_savingIconHolds;
}

// 0x8228F2C0. Storage_SaveAssetAsync to the profile's content database, waiting until the write completes.
bool Storage_SaveAssetSync(const AssetId* id, const char16_t* tag, uintptr_t fetchArg, AssetDataFetch fetch,
                           Profile* profile)
{
    if (!*id)
        return false;
    AssetRequestData data;
    std::memset(&data, 0, sizeof(data));
    data.fetch = fetch;
    const AssetKey key(*id);
    if (!g_session.hasFirstPlayer)
        return false;
    profile = StorageProfile(profile);
    const uint32_t database = Profile_GetContentDatabase(profile);
    if (static_cast<int32_t>(database) < static_cast<int32_t>(kFirstStorageDatabase) ||
        static_cast<int32_t>(database) > static_cast<int32_t>(kLastStorageDatabase) || profile->isSignedOut ||
        !Profile_IsContentDeviceReady(profile))
        return false;

    data.event = AssetGet_TakeEvent();
    const ContentFileDesc desc(tag, id, nullptr, static_cast<uint32_t>(Profile_GetContentDevice(profile)), 0, profile, nullptr);
    AssetFileDesc file(desc);
    if (!g_savingIconHolds)
    {
        if (g_savingIconScene == -1)
        {
            g_savingIconScene = static_cast<int32_t>(App_OpenScene(g_app, kSavingIconScene, nullptr,
                                                                Player_SlotFromController(profile), 0, 0, 0, 0, 0));
        }
        SavingIcon_ShowText();
        g_savingIconOpen = 1;
        g_savingIconOpenTime = Time_SinceStartup();
    }
    ++g_savingIconHolds;
    AssetRequest_PostAdd(&key, &file, static_cast<uint8_t>(database), fetchArg, Storage_OnSaveWritten, &data);
    IoThread_Kick();
    platform::WaitEvent(data.event);
    g_syncLoadCount.fetch_sub(1);
    return true;
}

// 0x8228F4A8. Writes what fetch gives for fetchArg under the id to database 0x83, waiting until it's done.
bool Storage_SaveAssetInMemory(const AssetId* id, uintptr_t fetchArg, AssetDataFetch fetch)
{
    AssetRequestData data;
    std::memset(&data, 0, sizeof(data));
    data.fetch = fetch;
    const AssetKey key(*id);
    data.event = AssetGet_TakeEvent();
    AssetRequest_PostAdd(&key, nullptr, kAssetDatabaseDlc, fetchArg, AssetBundle_OnLoaded, &data);
    IoThread_Kick();
    platform::WaitEvent(data.event);
    g_syncLoadCount.fetch_sub(1);
    return true;
}
