#include "game/pause.h"

#include <string>
#include <utility>
#include <vector>

#include "core/array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/blueprint_save.h"
#include "game/camera.h"
#include "game/challenge_start.h"
#include "game/content_albums.h"
#include "game/during_challenge.h"
#include "game/entity.h"
#include "game/exit_game.h"
#include "game/frontend.h"
#include "game/game_callback3.h"
#include "game/game_hooks.h"
#include "game/game_information.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/live_session.h"
#include "game/load_vehicle_display.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mods_menu.h"
#include "game/mp_level_game.h"
#include "game/mp_menu_stack.h"
#include "game/mp_prompts.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/photo_mode.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/settings_menus.h"
#include "game/system_ui.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_challenges.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kPauseScene = 24;
constexpr int32_t kAudioSettingsScene = 25;
constexpr int32_t kDisplaySettingsScene = 26;
constexpr int32_t kGameInformationScene = 27;
constexpr int32_t kComponentSelectionScene = 29;
constexpr int32_t kPhotoAlbumScene = 30;
constexpr int32_t kReplayAlbumScene = 31;
constexpr int32_t kLoadVehicleScene = 32;
constexpr uint8_t kSharedSlot = 255;
constexpr uint8_t kAnyUser = 255;
constexpr uint8_t kNavigateUser = 253;
constexpr int32_t kTextSize = 256;
constexpr int32_t kLongTextSize = 2048;
constexpr int32_t kCountSize = 32;
constexpr int32_t kNameSize = 17;
constexpr int32_t kKeyboardTextSize = 128;
constexpr int32_t kReplayNameSize = 64;
constexpr int32_t kControllerCount = 4;
constexpr int32_t kPlayerClass = 1;
constexpr int32_t kNoColour = 8;
constexpr int32_t kModeLocal = 3;
constexpr int32_t kConnected = 5;
constexpr int32_t kRestartState = 20;
constexpr float kRestartWait = 3.5f;
constexpr float kSavingBoxTime = 3.0f;
constexpr uint32_t kReplaySaveKind = 3;
constexpr int32_t kNotConnectedMessage = 30;
constexpr int32_t kLeaveReason = 36;

// The frontend sounds.
constexpr int32_t kSelectSound = 0;
constexpr int32_t kBackSound = 1;
constexpr int32_t kMoveSound = 2;
constexpr int32_t kCantSound = 5;
constexpr int32_t kOpenSound = 6;

// The pages, kToolbar's entries.
constexpr int32_t kPageGameSettings = 0;
constexpr int32_t kPagePhotos = 1;
constexpr int32_t kPageControls = 2;
constexpr int32_t kPageMap = 3;
constexpr int32_t kPageGameInformation = 4;
constexpr int32_t kPageDisplay = 5;
constexpr int32_t kPageAudio = 6;
constexpr int32_t kPagePlayers = 7;
constexpr int32_t kPageMods = 8; // not the Xbox's, nor one of kToolbar's

// kGameSettings' entries.
constexpr int32_t kAssignComponents = 0;
constexpr int32_t kChangeVehicle = 1;
constexpr int32_t kBuildVehicle = 2;
constexpr int32_t kRestartJiggyGame = 3;
constexpr int32_t kQuitJiggyGame = 4;
constexpr int32_t kReturnToSdt = 5;
constexpr int32_t kReturnToTitle = 6;
constexpr int32_t kLeaveMatch = 8;
constexpr int32_t kLeaveSeries = 9;
constexpr int32_t kLeaveCarPark = 10;
constexpr int32_t kExitGame = 11; // not the Xbox's, nor one of kGameSettings'

// kPhotos' entries.
constexpr int32_t kTakePhoto = 0;
constexpr int32_t kOpenPhotoAlbum = 1;
constexpr int32_t kSaveVideo = 2;
constexpr int32_t kOpenCinema = 3;

// The first player's counters, Profile::counters's indices.
constexpr int32_t kCounterJiggies = 57;
constexpr int32_t kCounterBlueJinjos = 67;
constexpr int32_t kCounterGreenJinjos = 68;
constexpr int32_t kCounterOrangeJinjos = 69;
constexpr int32_t kCounterPinkJinjos = 70;
constexpr int32_t kCounterRedJinjos = 71;
constexpr int32_t kCounterYellowJinjos = 72;
constexpr int32_t kCounterNotes = 90;
constexpr int32_t kCounterTTTokens = 241;
constexpr int32_t kShowdownJiggies = 34;
constexpr int32_t kFirstWorld = 2;
constexpr int32_t kLastWorld = 7;

// The first player's flags.
constexpr uint32_t kFlagReturnToSdt = 1695;
constexpr uint32_t kFlagBuildVehicle = 1699;

// The player list's keys.
constexpr int32_t kGamercardKey = 0x5803;
constexpr int32_t kMuteKey = 0x5840;

// The voice icons; Profile_GetMuteStateForPad's answers.
constexpr int32_t kVoiceNone = 0;
constexpr int32_t kVoiceQuiet = 1;
constexpr int32_t kVoiceSpeaking = 2;
constexpr int32_t kVoiceMuted = 3;
constexpr int32_t kOnMuteList = 0;
constexpr int32_t kInMuteSet = 1;
constexpr int32_t kNotMuted = 2;

// A menu entry's icon asset and its text key.
struct MenuEntry
{
    const char* icon;
    const char* text;
};

// The toolbar's pages; OnInit reads the text column at 0x82D8B7BC.
const MenuEntry kToolbar[8] = {
    {"pausemenugamesettings", "pause_gamesettings"},
    {"pausemenuphotosandvideos", "pause_photosandvideos"},
    {"pausemenucontrolsettings", "pause_controlsettings"},
    {"pausemenutownmap", "pause_map"},
    {"pausemenugameinformation", "pause_gameinformation"},
    {"pausemenudisplaysettings", "pause_displaysettings"},
    {"pausemenuaudiosettings", "pause_audiosettings"},
    {"pausemenuplayerlist", "pause_playerlist"},
};

const MenuEntry kGameSettings[11] = {
    {"gamesettingsassigncomponents", "pause_assigncomponents"},
    {"gamesettingschangevehicle", "pause_changevehicle"},
    {"gamesettingsbuildvehicle", "pause_buildvehicle"},
    {"gamesettingsrestartjiggygame", "pause_restartjiggygame"},
    {"gamesettingsquitjiggygame", "pause_quitjiggygame"},
    {"gamesettingsreturntosdt", "pause_returntosdt"},
    {"gamesettingsreturntotitlescreen", "pause_returntotitlescreen"},
    {"", "pause_challengeselect"},
    {"gamesettingsmpleavematch", "pause_mpleavematch"},
    {"gamesettingsmpleaveseries", "pause_mpleaveseries"},
    {"gamesettingsmpleavecarpark", "pause_mpleavecarpark"},
};

const MenuEntry kPhotos[4] = {
    {"photosandvideostakephoto", "pause_takephoto"},
    {"photosandvideosopenphotoalbum", "pause_openphotoalbum"},
    {"photosandvideossavevideo", "pause_savevideo"},
    {"photosandvideosopencinema", "pause_opencinema"},
};

// off_82D8B7F8, the controller numbers' textures by pad.
const char16_t* const kControllerTextures[kControllerCount] = {
    u"tex://controller1",
    u"tex://controller2",
    u"tex://controller3",
    u"tex://controller4",
};

// What the album scenes (30 and 31) are opened with.
struct AlbumSceneParams
{
    void (*onClosed)(void* data); // 0x00, called once it closes
    void* context;                // 0x04, its data
    int32_t picksEntry;           // 0x08, set, the scene picks an entry to save over
    int32_t* pickedEntry;         // 0x0C, where it puts the entry
};

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

Profile* UserProfile(uint8_t user)
{
    return user == kAnyUser ? g_session.players[0] : Profile_FindLocal(user);
}

bool FlagSet(uint32_t flag)
{
    const ProfileVolatileData* const flags = g_session.players[0]->flags;
    return (flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

void PlaySound(int32_t sound)
{
    Audio_PlayCueFromTable(g_frontendSounds, sound);
}

// Online, with the UI manager's isInLobby set.
bool OnlineSplit()
{
    return g_isOnline && UIManager_Get()->isInLobby;
}

// A series is on: the menu offers leaving it rather than the game.
bool InSeries()
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    return info->isSeries && info->isSeriesRunning;
}

// The player's avatar in the frontend world.
Entity* Avatar(const Profile* player)
{
    if (!player || player->isAI)
        return nullptr;
    const auto pad = static_cast<uint32_t>(player->padIndex);
    return pad < 4 ? g_uiWorld->players[pad].entity : nullptr;
}

// Whether the player's ride has blocks for ComponentSelection.
bool HasComponents(const Profile* player)
{
    Entity* const avatar = Avatar(player);
    return avatar && Entity_CanAssignComponents(avatar);
}

GameWorld* HolderWorld()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

// The script of the frontend world's level, else of the slot's world.
LevelScript* HolderScript()
{
    GameWorld* const world = g_uiWorld ? g_uiWorld : HolderWorld();
    return world ? &world->level->script : nullptr;
}

int32_t ItemCount(const XuiClassList* list)
{
    return static_cast<int32_t>(Array_Count(list->listItems));
}

void DeleteAllItems(XuiClassList* list)
{
    const int32_t count = ItemCount(list);
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

XuiClassList* ListFromHandle(void* object, void*& listClass, void*& baseClass, const char16_t* name)
{
    if (!listClass)
    {
        listClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<XuiClassList*>(instance);
}

// Pops the pause music off the frontend world's stack.
void PopMusic(Pause* scene)
{
    WorldMusic* const block = g_uiWorld->music;
    if (block && scene->pauseMusic != -1 && block->musicDepth)
        WorldMusic_PopTrack(block, block->musicStack, &block->musicDepth);
}

void SetTitle(Pause* scene)
{
    char16_t text[kTextSize] = {};
    const int32_t page = g_pausePages[XuiList_GetCurrentItem(scene->toolBarList->object)];
    if (page == kPageMods)
        WString_CopyS(text, kTextSize, kModsTitle);
    else
        GameText_GetFrontEnd(kToolbar[page].text, text, kTextSize, 1);
    XuiTextElement_SetText(scene->titleText, text);
}

void SetPlayerListLabels(Pause* scene)
{
    const char* a = nullptr;
    const char* b = nullptr;
    const char* x = nullptr;
    const char* y = nullptr;
    Pause_PlayerList_GetButtonPrompts(scene->playerList, scene->userIndex, &a, &b, &x, &y);
    Pause_SetButtonPrompts(scene, a, b, x, y);
}

void SetNavigation(Pause* scene, int32_t enable)
{
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, enable);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, enable);
}

// Hides the bar and the scene, and stops its buttons, while an album scene is up.
void HideForAlbum(Pause* scene)
{
    ButtonBar_SetShown(scene->buttonBarScene, 0);
    SetNavigation(scene, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->backButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 0);
    XuiElementSetShow(scene->object, 0);
}

void ShowAfterAlbum(Pause* scene)
{
    XuiElementSetShow(scene->object, 1);
    SetNavigation(scene, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->backButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 1);
}

uint32_t OpenAlbum(Pause* scene, int32_t sceneIndex, void (*onClosed)(void*), bool pick, const Profile* player)
{
    const AlbumSceneParams params{onClosed, scene, pick ? 1 : 0, pick ? &scene->replayToReplace : nullptr};
    return App_OpenScene(g_app, sceneIndex, &params, static_cast<uint32_t>(player->padIndex), 0, 0, 0, 0, 0);
}

// Asks for the replay's name; the keyboard's texts default to English.
void ShowReplayKeyboard(Pause* scene, Profile* player)
{
    char16_t title[kKeyboardTextSize] = u"Input Replay Name";
    char16_t box[kKeyboardTextSize] = u"Replay Name";
    GameText_GetFrontEnd("pause_inputreplaytitle", title, kKeyboardTextSize, 0);
    GameText_GetFrontEnd("pause_inputreplayboxtitle", box, kKeyboardTextSize, 0);
    SystemUI_ShowKeyboard(player, g_defaultAlbumNames[2], title, box, g_enteredReplayName, kReplayNameSize,
                          Pause_OnReplayNameEntered, scene);
}

// Closes a settings page's scene and its child; the pointer to it is kept.
void CloseSettingsScene(UIScene* page)
{
    constexpr uint32_t kSceneIdLimit = 0x6B0000;
    const uint32_t child = page->childSceneId;
    if (child != kNoScene && (child & 0xFFFF0000) < kSceneIdLimit)
    {
        UIScene_Destroy(UIScene_FromObject(App_FindScene(page->app, child)), 1);
        page->childSceneId = kNoScene;
    }
    App_CloseScene(page->app, &page->sceneId, 1);
}

void ShowBox(Pause* scene, const char16_t* text, const char* label)
{
    MessageBox_ShowOneButton(g_session.players[0], reinterpret_cast<void*>(scene->ownerWorld), text, label, Pause_OnMessageBoxDismissed,
                             scene);
    g_isPauseMessageOpen = 1;
}

void ShowYesNo(Pause* scene, Profile* player, const char16_t* text, MessageBoxCallback onYes,
               MessageBoxCallback onNo)
{
    MessageBox_ShowYesNo(player, reinterpret_cast<void*>(scene->ownerWorld), text, "confirm", onYes, scene, "cancel", onNo,
                         scene, nullptr, nullptr, 0);
}

MultiplayerSession* ListedParty(const Pause_PlayerList* list)
{
    return list->listsParty ? g_partyParty : g_slaveParty;
}

PausePlayerListEntry MakeEntry(MultiplayerObject* player)
{
    PausePlayerListEntry entry;
    char16_t name[kNameSize] = {};
    String_AsciiToWide(name, NetPlayer_GetName(player).c_str(), kNameSize);
    entry.gamertag = name;
    entry.playerKey = player->key;
    entry.hasGamercard = 1;
    entry.voiceIcon = NetPlayer_GetVoiceIcon(player);
    return entry;
}

bool SameEntries(const std::vector<PausePlayerListEntry>& a, const std::vector<PausePlayerListEntry>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (!NetObjID_Equals(&a[i].playerKey, &b[i].playerKey) || a[i].gamertag != b[i].gamertag || a[i].hasColour != b[i].hasColour)
            return false;
    }
    return true;
}

const AssetId* VoiceIcon(const Pause_PlayerList* list, int32_t voice)
{
    switch (voice)
    {
    case kVoiceQuiet: return &list->voiceIcon;
    case kVoiceSpeaking: return &list->voiceSpeakingIcon;
    case kVoiceMuted: return &list->muteIcon;
    default: return nullptr;
    }
}
} // namespace

int32_t g_pausePageCount;         // 0x82E10458
int32_t g_pausePages[8];          // 0x82E1045C
int32_t g_pauseGameSettingCount;  // 0x82E1048C
int32_t g_pauseGameSettings[11];  // 0x82E10490
int32_t g_pausePhotoEntryCount;   // 0x82E104C4
int32_t g_pausePhotoEntries[4];   // 0x82E104C8
int32_t g_isPauseMessageOpen = 1; // 0x82D8B808
Profile* g_pausePhotoModePlayer;  // 0x82E1A8E8
uintptr_t g_pausePhotoModeWorld;  // 0x82E1A8EC
int32_t g_isReplayAlbumOpen;      // 0x82E1A8F4
char16_t g_enteredReplayName[64]; // 0x82E1A868

void* g_pauseClass;                     // 0x82E10488
void* g_pauseBaseClass;                 // 0x82E10484
void* g_pauseToolBarListClass;          // 0x82E10480
void* g_pauseToolBarListBaseClass;      // 0x82E1047C
void* g_pauseGameSettingsListClass;     // 0x82E104C0
void* g_pauseGameSettingsListBaseClass; // 0x82E104BC
void* g_pausePhotosListClass;           // 0x82E104DC
void* g_pausePhotosListBaseClass;       // 0x82E104D8
void* g_pausePlayerListClass;           // 0x82E104E4
void* g_pausePlayerListBaseClass;       // 0x82E104E0

// 0x8258B5C8
ControlSettings* ControlSettings_FromHandle(void* object)
{
    return static_cast<ControlSettings*>(ListFromHandle(object, g_controlSettingsClass, g_controlSettingsBaseClass, u"ControlSettings"));
}

// 0x8258B640
int32_t Pause_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new Pause();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x8258B6C0. Notify 4 goes to Pause_OnSelectionChanged, and the lists' text asks get a placeholder.
int32_t Pause::ProcessMessage(XuiMessage* message)
{
    constexpr uint32_t kMessageNotify = 14;
    constexpr uint32_t kMessageListText = 2015;
    constexpr int32_t kNotifyFocusMoved = 4;
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return Pause_OnSelectionChanged(this, notify->source, static_cast<const int32_t*>(notify->payload));
    }
    if (message->id == 0)
    {
        message->isHandled = 0;
        return 0;
    }
    if (message->id == kMessageListText)
    {
        auto* const data = static_cast<XuiListTextData*>(message->payload);
        if (!data->column && data->isItem)
        {
            data->text = u"TEST STRING";
            message->isHandled = 1;
        }
        return 0;
    }
    return UIScene::ProcessMessage(message);
}

// 0x8258B748
int32_t Pause_GameSettingsMenuList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new Pause_GameSettingsMenuList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8258B7C8
int32_t Pause_PhotosAndVideosMenuList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new Pause_PhotosAndVideosMenuList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8258B848
int32_t Pause_ToolBarList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new Pause_ToolBarList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8258B8C8
int32_t Pause_PlayerList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new Pause_PlayerList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x8258B948. Picks the pages for the game: online the players' page stands in for the map and game information.
Pause::Pause() : UIScene(kPauseScene)
{
    Profile* const owner = Owner(this);
    AssetId id = 0;
    if (NamedAssets_Find("controllernumbers", &id))
    {
        controllerNumbersAsset = Asset_Get(&id, 0);
        for (int32_t i = 0; i < kControllerCount; ++i)
            XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(controllerNumbersAsset), kControllerTextures[i], &controllerTextures[i], i);
    }
    skipsDisabledControls = 1;
    g_pausePageCount = 0;
    GameWorld* const world = g_uiWorld;
    const bool garage = Movie_SameAsset(&g_garageLevelId, world) && !g_isOnline;
    int32_t count = 0;
    if (g_isOnline)
    {
        hasGameSettingsPage = OnlineSplit() ? (HasComponents(owner) || World_CanBuildVehicle(world)) : 1;
        if (hasGameSettingsPage)
        {
            g_pausePages[count++] = kPageGameSettings;
            firstPage = kPageGameSettings;
        }
        else
        {
            firstPage = kPagePlayers;
        }
        g_pausePages[count++] = kPagePlayers;
    }
    else
    {
        // The Xbox reads the owner's storage and guest flags without checking it's there.
        const bool photos = owner && !owner->isSignedOut && !owner->isGuest;
        hasGameSettingsPage = garage ? (HasComponents(Owner(this)) || World_CanBuildVehicle(world)) : 1;
        if (hasGameSettingsPage)
        {
            g_pausePages[count++] = kPageGameSettings;
            firstPage = kPageGameSettings;
        }
        else
        {
            firstPage = photos ? kPagePhotos : kPageControls;
        }
        if (!garage)
            g_pausePages[count++] = kPageGameInformation;
        if (photos)
            g_pausePages[count++] = kPagePhotos;
    }
    g_pausePages[count++] = kPageControls;
    g_pausePages[count++] = kPageDisplay;
    g_pausePages[count++] = kPageAudio;
    g_pausePages[count++] = kPageMods;
    g_pausePageCount = count;
}

// 0x8258BE08. Lets the game and the timer go, closes its child scenes and boxes, and pops its music.
void Pause::OnDestroy()
{
    isClosing = 1;
    if (holdsGamePaused)
    {
        if (g_uiPauseHolds > 0 && --g_uiPauseHolds == 0)
            Worlds_Resume();
        if (g_isOnline && holdsMultiplayerTimer)
        {
            PausableTimer_Run(Multiplayer_GetPlayTimer());
            holdsMultiplayerTimer = 0;
        }
        holdsGamePaused = 0;
    }
    if (holdsMapScene)
    {
        if (MapScene* const map = IngameView_GetMapScene(g_app->layoutStack, Owner(this)))
            --map->hideCount;
        holdsMapScene = 0;
    }
    if (photoAlbumScene != kNoScene)
    {
        App_CloseScene(g_app, &photoAlbumScene, 1);
        photoAlbumScene = kNoScene;
    }
    if (replayAlbumScene != kNoScene)
    {
        App_CloseScene(g_app, &replayAlbumScene, 1);
        replayAlbumScene = kNoScene;
    }
    if (savingBoxScene != kNoScene)
    {
        const uint32_t box = savingBoxScene;
        App_CloseScene(g_app, &box, 0);
        savingBoxScene = kNoScene;
    }
    if (g_uiWorld)
        PopMusic(this);
    g_pauseMenuClosing = 0;
    pauseMusic = -1;
    g_pauseScene = kNoScene;
    for (void*& texture : controllerTextures)
    {
        if (texture)
        {
            XuiTextureCache_Release(texture, 1);
            texture = nullptr;
        }
    }
    if (controllerNumbersAsset)
    {
        Asset_Release(controllerNumbersAsset);
        controllerNumbersAsset = nullptr;
    }
    if (buttonBarScene != kNoScene)
    {
        const uint32_t bar = buttonBarScene;
        App_CloseScene(g_app, &bar, 1);
        buttonBarScene = kNoScene;
    }
    g_pauseScene = kNoScene;
    g_pauseMenuClosing = 0;
}

// 0x8258C010. Finds its parts, fills the toolbar and counts, opens the first page and holds the game paused; online
// only while every player is local, holding the multiplayer timer too.
int32_t Pause::OnInit(const void*)
{
    Profile* const first = g_session.players[0];
    XuiElementGetChildById(object, u"toolBarList", &toolBarListControl);
    XuiElementGetChildById(object, u"aButton", &aButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"startButton", &startButton);
    XuiElementGetChildById(object, u"leftButton", &leftButton);
    XuiElementGetChildById(object, u"rightButton", &rightButton);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"noteText", &noteText);
    XuiElementGetChildById(object, u"jiggyText", &jiggyText);
    XuiElementGetChildById(object, u"ttText", &ttText);
    XuiElementGetChildById(object, u"redJinjoText", &jinjoTexts[0]);
    XuiElementGetChildById(object, u"greenJinjoText", &jinjoTexts[1]);
    XuiElementGetChildById(object, u"blueJinjoText", &jinjoTexts[2]);
    XuiElementGetChildById(object, u"yellowJinjoText", &jinjoTexts[3]);
    XuiElementGetChildById(object, u"pinkJinjoText", &jinjoTexts[4]);
    XuiElementGetChildById(object, u"orangeJinjoText", &jinjoTexts[5]);
    XuiElementGetChildById(object, u"redJinjoIcon", &jinjoIcons[0]);
    XuiElementGetChildById(object, u"greenJinjoIcon", &jinjoIcons[1]);
    XuiElementGetChildById(object, u"blueJinjoIcon", &jinjoIcons[2]);
    XuiElementGetChildById(object, u"yellowJinjoIcon", &jinjoIcons[3]);
    XuiElementGetChildById(object, u"pinkJinjoIcon", &jinjoIcons[4]);
    XuiElementGetChildById(object, u"orangeJinjoIcon", &jinjoIcons[5]);
    XuiElementGetChildById(object, u"noteIcon", &noteIcon);
    XuiElementGetChildById(object, u"jiggyIcon", &jiggyIcon);
    XuiElementGetChildById(object, u"ttIcon", &ttIcon);
    XuiElementGetChildById(object, u"gameSettingsList", &gameSettingsList);
    XuiElementGetChildById(object, u"photosAndVideosList", &photosAndVideosList);
    XuiElementGetChildById(object, u"controlSettingsList", &controlSettingsControl);
    XuiElementGetChildById(object, u"subtitleText", &subtitleText);
    XuiElementGetChildById(object, u"subSubtitleText", &subSubtitleText);
    XuiElementGetChildById(object, u"subtitleBackdrop", &subtitleBackdrop);
    XuiElementGetChildById(object, u"toolBarBackdrop", &toolBarBackdrop);
    XuiElementGetChildById(object, u"map", &mapControl);
    XuiElementGetChildById(object, u"backdrop", &backdrop);
    XuiElementGetChildById(object, u"mainCogs", &mainCogs);
    XuiElementGetChildById(object, u"pausedText", &pausedText);
    XuiElementGetChildById(object, u"controllerNumberIcon", &controllerNumberIcon);
    XuiElementGetChildById(object, u"dummyButton", &dummyButton);
    XuiElementGetChildById(object, u"playerList", &playerListControl);
    XuiElementGetChildById(object, u"mapIndicatorGroup", &mapIndicatorGroup);
    XuiElementGetChildById(object, u"mapPlayerArrow", &mapPlayerArrow);
    XuiElementGetChildById(object, u"mapNorthArrow", &mapNorthArrow);
    XuiSend_XM_GET_BOUNDS(mapControl, &mapWidth, &mapHeight);
    Vec4 position{};
    XuiElementGetPosition(mapControl, &position);
    mapCentreX = mapWidth * 0.5f + position.x;
    mapCentreY = mapHeight * 0.5f + position.y;
    pauseMusic = -1;

    toolBarList = static_cast<Pause_ToolBarList*>(ListFromHandle(toolBarListControl, g_pauseToolBarListClass, g_pauseToolBarListBaseClass, u"Pause_ToolBarList"));
    toolBarList->itemCount = g_pausePageCount;
    XuiClassList_InsertItemsAtTop(toolBarList, g_pausePageCount);
    SetTitle(this);
    Pause_ShowCollectedCounts(this);
    playerList = static_cast<Pause_PlayerList*>(ListFromHandle(playerListControl, g_pausePlayerListClass, g_pausePlayerListBaseClass, u"Pause_PlayerList"));
    controlSettings = ControlSettings_FromHandle(controlSettingsControl);
    // The Xbox indexes the textures by the slot, reading past them for the shared slot.
    XuiFigure_SetTexture(controllerNumberIcon, userIndex < kControllerCount ? kControllerTextures[userIndex] : u"");
    char16_t caption[kTextSize] = {};
    GameText_GetFrontEnd("pause_pausecaption", caption, kTextSize, 1);
    XuiTextElement_SetText(pausedText, caption);
    buttonBarScene = ButtonBar_Open(first, 4, 0);
    Pause_SetButtonPrompts(this, "select", "resumegame", "", "");
    XuiElementSetShow(mainCogs, 0);
    XuiElementSetShow(backdrop, 0);
    SetNavigation(this, 1);
    if (g_isOnline)
    {
        for (void* const icon : jinjoIcons)
            XuiElementSetShow(icon, 0);
        XuiElementSetShow(noteIcon, 0);
        XuiElementSetShow(jiggyIcon, 0);
        XuiElementSetShow(ttIcon, 0);
        for (void* const text : jinjoTexts)
            XuiElementSetShow(text, 0);
        XuiElementSetShow(noteText, 0);
        XuiElementSetShow(jiggyText, 0);
        XuiElementSetShow(ttText, 0);
    }
    Pause_SetPage(this, firstPage);

    if (g_isOnline)
    {
        PartyNetObjects* const objects = g_slaveParty->netObjects;
        if (MultiplayerObjectMaps_Get(objects->objectsByClass, kPlayerClass).size() ==
            MultiplayerObjectMaps_Get(objects->localObjectsByClass, kPlayerClass).size())
        {
            UI_AddPauseHold();
            if (Multiplayer_GetPlayTimer()->state == 1)
            {
                PausableTimer* const timer = Multiplayer_GetPlayTimer();
                timer->holdTime = SystemClock_GetInstance()->GetMilliseconds();
                timer->state = 2;
                holdsMultiplayerTimer = 1;
            }
            holdsGamePaused = 1;
        }
    }
    else
    {
        UI_AddPauseHold();
        holdsGamePaused = 1;
    }
    return 1;
}

// 0x8258C7C0. Keeps the players' page and a replay save's box up to date.
void Pause::Update(float frameTime)
{
    // The pages change here and not at the press, as that comes from inside the scene that closes.
    const bool opensGraphics = std::exchange(wantsGraphics, 0) && currentPage == kPageDisplay && !isClosing;
    if (opensGraphics)
    {
        showsGraphics = 1;
        Pause_SetPage(this, kPageGameInformation);
    }
    else if (showsGraphics && gameInformation->wantsBack && !isClosing)
    {
        PlaySound(kBackSound);
        Pause_SetPage(this, kPageDisplay);
        showsGraphics = 0;
    }
    else if (currentPage == kPageMods && gameInformation->wantsBack && !isClosing)
    {
        PlaySound(kBackSound);
        PauseMenu_Close(Owner(this), 0);
        return;
    }

    if (currentPage == kPagePlayers)
        Pause_PlayerList_Refresh(playerList);
    else if (currentPage == kPagePhotos)
        Pause_UpdateReplaySaveStatus(this, frameTime);
}

// 0x8258C7E8. Pushes the pause music once and holds up the owner's map scene; it doesn't call
// UIScene::OnTransitionIn, only its focus half.
void Pause::OnTransitionIn()
{
    if (pauseMusic == -1)
        pauseMusic = Audio_PushMusicFromTable(g_frontendSounds, g_uiWorld);
    if (MapScene* const map = IngameView_GetMapScene(g_app->layoutStack, Owner(this)))
        ++map->hideCount;
    if (usesSceneStacks)
        UIScene_RegisterFocus(this);
    holdsMapScene = 1;
    g_isPauseMessageOpen = 0;
}

// 0x8258C8A8
void Pause::OnTransitionOut(bool)
{
    if (holdsMapScene)
    {
        if (MapScene* const map = IngameView_GetMapScene(g_app->layoutStack, Owner(this)))
            --map->hideCount;
        holdsMapScene = 0;
    }
    if (usesSceneStacks)
        UIScene_UnregisterFocus(this);
}

// 0x8258C948. Back or start closes the menu outside a held replay, left and right turn the page, and the rest goes
// to the page.
int32_t Pause::OnPressing(void* source, int32_t key, uint8_t user)
{
    if (g_isPauseMessageOpen)
        return 1;
    if (source == backButton && showsGraphics)
    {
        GameInformation_GoBackInGraphics(gameInformation);
        return 1;
    }
    if ((source == backButton || source == startButton) && !isBackBlocked && XuiControlIsEnabled(toolBarListControl))
    {
        const LevelScript* const script = Level_CurrentScript();
        if (!(script && script->isReplay) || (script && script->isPlayingBack))
        {
            PlaySound(kBackSound);
            PauseMenu_Close(Owner(this), 0);
        }
        return 1;
    }
    if (source == leftButton && XuiControlIsEnabled(toolBarListControl) && !isMovingSlider)
    {
        const int32_t current = XuiList_GetCurrentItem(toolBarListControl);
        if (current > 0)
        {
            XuiList_SetCurrentItem(toolBarListControl, current - 1);
            Pause_SetPage(this, g_pausePages[XuiList_GetCurrentItem(toolBarListControl)]);
        }
        return 1;
    }
    if (source == rightButton && XuiControlIsEnabled(toolBarListControl) && !isMovingSlider)
    {
        const int32_t current = XuiList_GetCurrentItem(toolBarListControl);
        if (current < static_cast<int32_t>(XuiList_GetItemCount(toolBarListControl)) - 1)
        {
            XuiList_SetCurrentItem(toolBarListControl, current + 1);
            Pause_SetPage(this, g_pausePages[XuiList_GetCurrentItem(toolBarListControl)]);
        }
        return 1;
    }
    switch (currentPage)
    {
    case kPageGameSettings:
        return Pause_HandleGameSettingsPagePress(this, source, user);
    case kPagePhotos:
        return Pause_HandlePhotosPagePress(this, source);
    case kPageControls:
        if (source == controlSettingsControl)
            ControlSettings_ToggleSelected(controlSettings);
        return 1;
    case kPageMap:
        return 1;
    case kPageGameInformation:
    case kPageMods:
        return 0;
    case kPageDisplay:
        return Pause_HandleDisplayPagePress(this, source);
    case kPageAudio:
        return Pause_HandleAudioPagePress(this, source);
    case kPagePlayers:
    {
        const int32_t current = XuiList_GetCurrentItem(playerList->object);
        if (current < 0)
            return 0;
        const int32_t taken = playerList->HandleItemAction(current, key, user);
        if (taken)
            SetPlayerListLabels(this);
        return taken;
    }
    default:
        return 1;
    }
}

// 0x8258CC08. The jiggies count Showdown Town's 34 with the worlds' own.
void Pause_ShowCollectedCounts(Pause* scene)
{
    const int32_t* const counters = g_session.players[0]->counters;
    uint32_t worlds = 0;
    for (int32_t world = kFirstWorld; world <= kLastWorld; ++world)
        worlds += static_cast<uint32_t>(g_worldChallenges[world]->jiggyTotal);
    char16_t text[kCountSize] = {};
    WString_Printf(text, kCountSize, u"%u/%u", counters[kCounterJiggies], kShowdownJiggies + worlds);
    XuiTextElement_SetText(scene->jiggyText, text);
    WString_Printf(text, kCountSize, u"%u", counters[kCounterNotes]);
    XuiTextElement_SetText(scene->noteText, text);
    WString_Printf(text, kCountSize, u"%u/%u", counters[kCounterTTTokens], worlds);
    XuiTextElement_SetText(scene->ttText, text);
    const int32_t jinjos[6] = {kCounterRedJinjos,    kCounterGreenJinjos, kCounterBlueJinjos,
                               kCounterYellowJinjos, kCounterPinkJinjos,  kCounterOrangeJinjos};
    for (int32_t i = 0; i < 6; ++i)
    {
        WString_Printf(text, kCountSize, u"%u", counters[jinjos[i]]);
        XuiTextElement_SetText(scene->jinjoTexts[i], text);
    }
}

// 0x8258CE08
void Pause_OpenComponentSelection(Pause* scene)
{
    PlaySound(kSelectSound);
    SceneOpenParams params;
    params.childSceneId = static_cast<int32_t>(scene->sceneId);
    params.slot = scene->userIndex;
    params.hasOwnRenderPass = 0;
    params.drawsOncePerFrame = 0;
    params.atBottom = 0;
    params.ownerWorld = scene->ownerWorld;
    params.initData = reinterpret_cast<const void*>(static_cast<uintptr_t>(scene->buttonBarScene));
    void* object = nullptr;
    scene->componentSelectionScene = App_LoadScene(scene->app, kComponentSelectionScene, &object, &params, 0, 0);
    XuiScene_NavigateForward(scene->object, 0, App_FindScene(scene->app, scene->componentSelectionScene), kNavigateUser);
}

// 0x8258CEC8
int32_t Pause_OnSelectionChanged(Pause* scene, void* source, const int32_t* data)
{
    if (source == scene->toolBarListControl)
    {
        if (data[0] != data[1])
        {
            XuiClassList_MoveToEnabledItem(scene->toolBarList, data);
            SetTitle(scene);
            PlaySound(kMoveSound);
        }
        return 0;
    }
    switch (scene->currentPage)
    {
    case kPageGameSettings:
        if (source == scene->gameSettingsList)
            PlaySound(kMoveSound);
        break;
    case kPagePhotos:
        if (source == scene->photosAndVideosList)
            PlaySound(kMoveSound);
        break;
    case kPageControls:
        if (source == scene->controlSettingsControl)
            PlaySound(kMoveSound);
        break;
    case kPagePlayers:
        if (source == scene->playerListControl)
        {
            PlaySound(kMoveSound);
            SetPlayerListLabels(scene);
        }
        break;
    default:
        break;
    }
    return 0;
}

// 0x8258D038
void Pause_SetPage(Pause* scene, int32_t page)
{
    if (scene->isClosing)
        return;
    Pause_HideCurrentPage(scene);
    XuiElementSetShow(scene->backdrop, 1);
    XuiElementSetShow(scene->mainCogs, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
    switch (page)
    {
    case kPageGameSettings: Pause_ShowGameSettingsMenu(scene); break;
    case kPagePhotos: Pause_ShowPhotosAndVideosMenu(scene); break;
    case kPageControls: Pause_ShowToggleOptions(scene); break;
    case kPageMap: Pause_SetButtonPrompts(scene, "", "resumegame", "", ""); break;
    case kPageGameInformation: Pause_ShowGameInformation(scene, scene->optionsPage); break;
    case kPageMods: Pause_ShowGameInformation(scene, GraphicsPage::Mods); break;
    case kPageDisplay: Pause_ShowDisplaySettings(scene); break;
    case kPageAudio: Pause_ShowAudioSettings(scene); break;
    case kPagePlayers:
        Pause_PlayerList_Refresh(scene->playerList);
        XuiElementSetShow(scene->playerListControl, 1);
        XuiElement_FocusForUser(scene->playerListControl, kAnyUser);
        SetPlayerListLabels(scene);
        break;
    default:
        break;
    }
    scene->currentPage = page;
}

// 0x8258D188
void Pause_HideCurrentPage(Pause* scene)
{
    switch (scene->currentPage)
    {
    case kPageGameSettings:
        XuiElementSetShow(scene->gameSettingsList, 0);
        break;
    case kPagePhotos:
        XuiElementSetShow(scene->photosAndVideosList, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 0);
        break;
    case kPageControls:
        XuiElementSetShow(scene->controlSettingsControl, 0);
        Pause_SetButtonPrompts(scene, "select", "back", "", "");
        break;
    case kPageMap:
        Pause_HideMap(scene);
        break;
    case kPageGameInformation:
    case kPageMods:
        XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
        if (scene->showsGraphics)
            GameInformation_LeaveGraphics(scene->gameInformation);
        CloseSettingsScene(scene->gameInformation);
        break;
    case kPageDisplay:
        XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
        CloseSettingsScene(scene->displaySettings);
        break;
    case kPageAudio:
        XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
        CloseSettingsScene(scene->audioSettings);
        break;
    case kPagePlayers:
        XuiElementSetShow(scene->playerListControl, 0);
        break;
    default:
        break;
    }
}

// 0x8258D2D8
void Pause_SetButtonPrompts(Pause* scene, const char* a, const char* b, const char* x, const char* y)
{
    if (a)
        ButtonBar_SetALabel(scene->buttonBarScene, a);
    if (b)
        ButtonBar_SetBLabel(scene->buttonBarScene, b);
    if (x)
        ButtonBar_SetXLabel(scene->buttonBarScene, x);
    if (y)
        ButtonBar_SetYLabel(scene->buttonBarScene, y);
}

// 0x8258D348 is the deleting form: it clears the count, then the base's destructor and Mem_Free.
Pause_ToolBarList::~Pause_ToolBarList()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t Pause_ToolBarList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x8258D3A8. The page's icon.
int32_t Pause_ToolBarList::FillItem(int32_t index, GameListItem* item)
{
    if (g_pausePages[index] == kPageMods)
    {
        ModsMenu_SetIcon(item, 0);
        return 1;
    }
    AssetId icon = 0;
    NamedAssets_Find(kToolbar[g_pausePages[index]].icon, &icon);
    ListItem_SetImageAsset(item, 0, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t Pause_ToolBarList::GetItemCount()
{
    return itemCount;
}

// 0x8258D418
void Pause_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"Pause";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Pause_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_pauseClass = XuiFindClass(u"Pause");
    g_pauseBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"Pause_ToolBarList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Pause_ToolBarList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_pauseToolBarListClass = XuiFindClass(u"Pause_ToolBarList");
    g_pauseToolBarListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"Pause_GameSettingsMenuList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Pause_GameSettingsMenuList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_pauseGameSettingsListClass = XuiFindClass(u"Pause_GameSettingsMenuList");
    g_pauseGameSettingsListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"Pause_PhotosAndVideosMenuList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Pause_PhotosAndVideosMenuList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_pausePhotosListClass = XuiFindClass(u"Pause_PhotosAndVideosMenuList");
    g_pausePhotosListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"Pause_PlayerList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = Pause_PlayerList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_pausePlayerListClass = XuiFindClass(u"Pause_PlayerList");
    g_pausePlayerListBaseClass = XuiFindClass(u"XuiList");
}

// 0x8258D6D8
void Pause_ShowAudioSettings(Pause* scene)
{
    const SettingsParams params{scene->buttonBarScene, "resumegame"};
    UIScene_LoadChildScene(scene, u"audioSettings", kAudioSettingsScene, &scene->audioSettingsScene, scene->userIndex, scene->ownerWorld, 0,
                           0, &params, 0);
    if (!g_audioSettingsClass)
    {
        g_audioSettingsClass = XuiFindClass(u"AudioSettings");
        g_audioSettingsBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(App_FindScene(scene->app, scene->audioSettingsScene), &instance);
    scene->audioSettings = static_cast<AudioSettings*>(instance);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
}

// 0x8258D7A8. While a slider moves, left and right are its own and back doesn't close the menu.
int32_t Pause_HandleAudioPagePress(Pause* scene, void* source)
{
    if (source != scene->aButton)
        return 1;
    AudioSettings* const audio = scene->audioSettings;
    if (scene->isMovingSlider)
    {
        scene->isMovingSlider = 0;
        SetNavigation(scene, 1);
        AudioSettings_SetMovingSlider(audio, 0);
        scene->isBackBlocked = 0;
    }
    else
    {
        scene->isMovingSlider = 1;
        SetNavigation(scene, 0);
        audio->isMovingSlider = 1;
        audio->movingSlider = XuiElementGetUserFocus(audio->userIndex);
        XuiSend_XM_CONTROL_SET_ENABLE(audio->movingSlider, 1);
        XuiElement_SetNavUpDown(audio->movingSlider, u"", u"");
        PlaySound(kSelectSound);
        AudioSettings_UpdateButtonBar(audio);
        scene->isBackBlocked = 1;
    }
    PlaySound(kSelectSound);
    return 1;
}

// 0x8258D898. The controls page is the toggle list for the scene's player.
void Pause_ShowToggleOptions(Pause* scene)
{
    constexpr int32_t kToggleCount = 3;
    ControlSettings* const list = scene->controlSettings;
    list->playerSlot = scene->userIndex;
    DeleteAllItems(list);
    list->itemCount = kToggleCount;
    XuiClassList_InsertItemsAtTop(list, kToggleCount);
    XuiList_SetCurrentItem(list->object, 1);
    XuiList_SetCurrentItem(scene->controlSettingsControl, 0);
    XuiElementSetShow(scene->controlSettingsControl, 1);
    XuiElement_FocusForUser(scene->controlSettingsControl, kAnyUser);
    Pause_SetButtonPrompts(scene, "toggleoption", "resumegame", "", "");
}

// 0x8258D968
void Pause_ShowDisplaySettings(Pause* scene)
{
    const SettingsParams params{scene->buttonBarScene, "resumegame", scene->showsGraphics, scene->optionsPage};
    UIScene_LoadChildScene(scene, u"displaySettings", kDisplaySettingsScene, &scene->displaySettingsScene, scene->userIndex,
                           scene->ownerWorld, 0, 0, &params, 0);
    if (!g_displaySettingsClass)
    {
        g_displaySettingsClass = XuiFindClass(u"DisplaySettings");
        g_displaySettingsBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(App_FindScene(scene->app, scene->displaySettingsScene), &instance);
    scene->displaySettings = static_cast<DisplaySettingsScene*>(instance);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
}

// 0x8258DA40. As the audio page's, for the display page's sliders.
int32_t Pause_HandleDisplayPagePress(Pause* scene, void* source)
{
    DisplaySettingsScene* const display = scene->displaySettings;
    if (DisplaySettings_IsOptionsPress(display, source, scene->aButton, &scene->optionsPage))
    {
        if (!scene->wantsGraphics)
            PlaySound(kSelectSound);
        scene->wantsGraphics = 1;
        return 1;
    }
    if (source != scene->aButton)
        return 1;
    if (scene->isMovingSlider)
    {
        scene->isMovingSlider = 0;
        SetNavigation(scene, 1);
        DisplaySettings_SetSliderEditing(display, 0);
        scene->isBackBlocked = 0;
    }
    else
    {
        scene->isMovingSlider = 1;
        SetNavigation(scene, 0);
        display->isMovingSlider = 1;
        display->movingSlider = XuiElementGetUserFocus(display->userIndex);
        XuiSend_XM_CONTROL_SET_ENABLE(display->movingSlider, 1);
        XuiElement_SetNavUpDown(display->movingSlider, u"", u"");
        PlaySound(kSelectSound);
        DisplaySettings_UpdateButtonPrompts(display);
        scene->isBackBlocked = 1;
    }
    PlaySound(kSelectSound);
    return 1;
}

// 0x8258DB30. The toolbar and title are the game information scene's to hide and put back.
void Pause_ShowGameInformation(Pause* scene, GraphicsPage page)
{
    const char* const backLabel = scene->showsGraphics ? "back" : "resumegame";
    const GameInformationParams params{scene->buttonBarScene, backLabel, scene->toolBarListControl, scene->toolBarBackdrop, scene->titleText, 0,
                                       scene->showsGraphics || page == GraphicsPage::Mods, page};
    UIScene_LoadChildScene(scene, u"gameInformation", kGameInformationScene, &scene->gameInformationScene, scene->userIndex,
                           scene->ownerWorld, 0, 0, &params, 0);
    if (!g_gameInformationClass)
    {
        g_gameInformationClass = XuiFindClass(u"GameInformation");
        g_gameInformationBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(App_FindScene(scene->app, scene->gameInformationScene), &instance);
    scene->gameInformation = static_cast<GameInformation*>(instance);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    Pause_SetButtonPrompts(scene, "select", backLabel, "", "");
}

// 0x8258DC38. Online: components, building and leaving the match or series; offline the jiggy game's restart and
// quit, components, vehicles, building, Showdown Town and the title screen.
void Pause_ShowGameSettingsMenu(Pause* scene)
{
    int32_t count = 0;
    g_pauseGameSettingCount = 0;
    GameWorld* const world = g_uiWorld;
    const WorldLevel* const level = world->level;
    const bool garage = Movie_SameAsset(&g_garageLevelId, world) && !g_isOnline;
    const bool build = World_CanBuildVehicle(world);
    const bool changeVehicle = World_CanBuildVehicle(world) && !Movie_SameAsset(&g_garageLevelId, world);
    scene->hasComponents = HasComponents(Owner(scene));
    if (g_isOnline)
    {
        if (scene->hasComponents)
            g_pauseGameSettings[count++] = kAssignComponents;
        if (build)
            g_pauseGameSettings[count++] = kBuildVehicle;
        if (!OnlineSplit())
            g_pauseGameSettings[count++] = InSeries() ? kLeaveSeries : kLeaveMatch;
    }
    else
    {
        if (!garage && level->gameId)
        {
            g_pauseGameSettings[count++] = kRestartJiggyGame;
            g_pauseGameSettings[count++] = kQuitJiggyGame;
        }
        if (scene->hasComponents)
            g_pauseGameSettings[count++] = kAssignComponents;
        if (changeVehicle)
            g_pauseGameSettings[count++] = kChangeVehicle;
        if (build)
            g_pauseGameSettings[count++] = kBuildVehicle;
        if (!garage && FlagSet(kFlagReturnToSdt) && world->levelNumber != 1)
            g_pauseGameSettings[count++] = kReturnToSdt;
        if (!garage)
            g_pauseGameSettings[count++] = kReturnToTitle;
        g_pauseGameSettings[count++] = kExitGame;
    }
    g_pauseGameSettingCount = count;

    auto* const list = static_cast<Pause_GameSettingsMenuList*>(
        ListFromHandle(scene->gameSettingsList, g_pauseGameSettingsListClass, g_pauseGameSettingsListBaseClass, u"Pause_GameSettingsMenuList"));
    DeleteAllItems(list);
    list->itemCount = count;
    XuiClassList_InsertItemsAtTop(list, count);
    XuiList_SetCurrentItem(list->object, 0);
    XuiElementSetShow(scene->gameSettingsList, 1);
    XuiElement_FocusForUser(scene->gameSettingsList, kAnyUser);
    if (g_isOnline)
        Pause_SetButtonPrompts(scene, "select", "resumegame", "", "");
}

// 0x8258E008. The vehicle pick passes the avatar's blueprint only when the press came from a user other than 0; with
// no avatar the Xbox passes its blueprint's offset from null.
int32_t Pause_HandleGameSettingsPagePress(Pause* scene, void* source, uint8_t user)
{
    if (source != scene->gameSettingsList && source != scene->aButton)
        return 1;
    Profile* const player = UserProfile(user);
    const char* key = nullptr;
    MessageBoxCallback onYes = nullptr;
    switch (g_pauseGameSettings[XuiList_GetCurrentItem(scene->gameSettingsList)])
    {
    case kAssignComponents:
        if (scene->hasComponents)
        {
            Pause_OpenComponentSelection(scene);
            PlaySound(kSelectSound);
        }
        else
        {
            PlaySound(kCantSound);
        }
        return 1;
    case kChangeVehicle:
    {
        PauseMenu_Close(player, 1);
        Entity* const avatar = Avatar(player);
        AssetId* blueprint = nullptr;
        if (user && avatar)
        {
            blueprint = &avatar->blueprintId;
            constexpr AssetId kNone = 0; // dword_82108278
            if (Movie_SameAsset(blueprint, &kNone))
                Unlockables_GetBestGolfCart(blueprint);
        }
        FrontendLoadVehicleDisplay_Open(player, scene->userIndex, blueprint);
        return 1;
    }
    case kBuildVehicle:
    {
        Profile* const owner = Owner(scene);
        PauseMenu_Close(owner, 1);
        World_SendPlayerToGarage(g_uiWorld, Avatar(owner), owner);
        return 1;
    }
    case kRestartJiggyGame:
        key = "pause_confirmrestartjiggygame";
        onYes = Pause_OnRestartJiggyGameConfirmed;
        break;
    case kQuitJiggyGame:
        key = "pause_confirmquitjiggygame";
        onYes = Pause_OnQuitJiggyGameConfirmed;
        break;
    case kReturnToSdt:
        key = "pause_confirmquittosdt";
        onYes = Pause_OnReturnToShowdownTownConfirmed;
        break;
    case kReturnToTitle:
        key = "pause_confirmquittotitlescreen";
        onYes = Pause_OnReturnToTitleConfirmed;
        break;
    case kExitGame:
        ExitGame_Ask(player, reinterpret_cast<void*>(scene->ownerWorld), Pause_OnMessageBoxDismissed, scene);
        g_isPauseMessageOpen = 1;
        PlaySound(kSelectSound);
        return 1;
    case kLeaveMatch:
    case kLeaveSeries:
    case kLeaveCarPark:
    {
        const int32_t entry = g_pauseGameSettings[XuiList_GetCurrentItem(scene->gameSettingsList)];
        char16_t text[kTextSize] = {};
        if (entry == kLeaveSeries)
        {
            const MultiplayerSession* const party = g_slaveParty;
            const bool host = party->localMachine && party->localMachine->isHost;
            GameText_GetIngame(host && party->machines.size() > 1 ? "duringmpchallenge_hostleaveseries"
                                                                  : "duringmpchallenge_nonhostleaveseries",
                               text, kTextSize, 1);
        }
        else
        {
            GameText_GetFrontEnd(entry == kLeaveMatch ? "pause_mpleavematchconfirm" : "pause_mpleavecarparkconfirm",
                                 text, kTextSize, 1);
        }
        ButtonBar_SetShown(scene->buttonBarScene, 0);
        ShowYesNo(scene, player, text, Pause_OnLeaveMatchConfirmed,
                  Pause_OnLeaveMatchCancelled);
        g_isPauseMessageOpen = 1;
        PlaySound(kSelectSound);
        return 1;
    }
    default:
        return 1;
    }
    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd(key, text, kTextSize, 1);
    ShowYesNo(scene, player, text, onYes, Pause_OnMessageBoxDismissed);
    g_isPauseMessageOpen = 1;
    PlaySound(kSelectSound);
    return 1;
}

// 0x8258E498. Sends the jiggy game to its restart state with 3.5 seconds to wait.
bool Pause_OnRestartJiggyGameConfirmed(void*, Profile* owner)
{
    WorldLevel* const level = g_uiWorld->level;
    level->leaveDelay = kRestartWait;
    level->isRestarting = 1;
    level->nextGameId = level->gameId;
    if (level->gameState != kRestartState)
    {
        level->gameState = kRestartState;
        GameWorld* const holder = level->world ? level->world : HolderWorld();
        LevelScript_StopRecording(holder ? &holder->level->script : nullptr);
    }
    PauseMenu_Close(owner, 0);
    g_isPauseMessageOpen = 0;
    return true;
}

// 0x8258E568
bool Pause_OnMessageBoxDismissed(void*, Profile*)
{
    g_isPauseMessageOpen = 0;
    return true;
}

// 0x8258E580. Ends the jiggy game's round.
bool Pause_OnQuitJiggyGameConfirmed(void* data, Profile* owner)
{
    auto* const scene = static_cast<Pause*>(data);
    WorldLevel* const level = g_uiWorld->level;
    PopMusic(scene);
    scene->pauseMusic = -1;
    LevelGame_Abandon(level, 0, 0);
    PauseMenu_Close(owner, 0);
    g_isPauseMessageOpen = 0;
    return true;
}

// 0x8258E610
bool Pause_OnReturnToShowdownTownConfirmed(void*, Profile*)
{
    Level_LoadTimeOfDayScene(g_uiWorld);
    g_isPauseMessageOpen = 0;
    return true;
}

// 0x8258E650
bool Pause_OnReturnToTitleConfirmed(void*, Profile*)
{
    Game_GoToMainMenu();
    g_isPauseMessageOpen = 0;
    return true;
}

// 0x8258E680. Leaves the series first, telling the UI manager while other machines are there, then the game.
bool Pause_OnLeaveMatchConfirmed(void*, Profile* owner)
{
    if (InSeries())
    {
        MultiplayerSeries_End(Multiplayer_GetInfo());
        if (g_slaveParty->machines.size() > 1)
            UIManager_RejoinParty(UIManager_Get());
    }
    if (g_pauseScene != kNoScene && g_pauseMenuClosing == 0)
        PauseMenu_Close(owner, 1);
    SlaveParty_Leave(kLeaveReason);
    g_isPauseMessageOpen = 0;
    if (OnlineSplit())
        MultiplayerSceneStack_ShowTop(&HolderWorld()->level->menuStack);
    return true;
}

// 0x8258E7A0. The leave box's no puts the button bar back.
bool Pause_OnLeaveMatchCancelled(void* data, Profile*)
{
    g_isPauseMessageOpen = 0;
    ButtonBar_SetShown(static_cast<Pause*>(data)->buttonBarScene, 1);
    return true;
}

// 0x8258E7D8. data is the slot; the Xbox reads the avatar without checking it's there.
int32_t Pause_OnVehiclePicked(void* data, const uint32_t* blueprint, uint32_t,
                                                                int32_t)
{
    if (!blueprint || !*blueprint)
        return 1;
    const Profile* const player = UserProfile(static_cast<uint8_t>(reinterpret_cast<uintptr_t>(data)));
    if (!player)
        return 1;
    Entity* const avatar = Avatar(player);
    if (avatar && !avatar->isFadingIn && !avatar->isFadingOut)
        avatar->pickedBlueprintId = *blueprint;
    return 1;
}

// 0x8258E8A0 is the deleting form: the base's destructor, then Mem_Free.
Pause_GameSettingsMenuList::~Pause_GameSettingsMenuList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t Pause_GameSettingsMenuList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x8258E8F8. The entry's text, its icon in column 1, and every other row checked.
int32_t Pause_GameSettingsMenuList::FillItem(int32_t index, GameListItem* item)
{
    const bool isExit = g_pauseGameSettings[index] == kExitGame;
    char16_t text[kTextSize] = {};
    if (isExit)
        WString_CopyS(text, kTextSize, kExitGameTitle);
    else
        GameText_GetFrontEnd(kGameSettings[g_pauseGameSettings[index]].text, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    const char* const name = isExit ? kExitGameIcon : kGameSettings[g_pauseGameSettings[index]].icon;
    AssetId icon = 0;
    if (name[0] && NamedAssets_Find(name, &icon))
        ListItem_SetImageAsset(item, 1, &icon);
    item->isChecked = index % 2 == 1;
    return 1;
}

// 0x82CC58A8, shared
int32_t Pause_GameSettingsMenuList::GetItemCount()
{
    return itemCount;
}

// 0x8258E9E0. The Xbox looks the player up by the slot directly, which finds no one for the shared slot.
void Pause_HideMap(Pause* scene)
{
    Profile* const player = scene->userIndex == kSharedSlot ? nullptr : Profile_FindLocal(scene->userIndex);
    XuiElementSetShow(scene->mapControl, 0);
    XuiElementSetShow(scene->mapPlayerArrow, 0);
    XuiElementSetShow(scene->mapNorthArrow, 0);
    if (MapScene* const map = IngameView_GetMapScene(g_app->layoutStack, player))
    {
        for (MapIcon& icon : map->pauseMapIcons)
        {
            if (!icon.isUsed)
                continue;
            XuiDestroyObject(icon.image);
            XuiDestroyObject(icon.arrowImage);
            icon.isUsed = 0;
            icon.object = nullptr;
        }
    }
    Pause_SetButtonPrompts(scene, "select", "back", "", "");
}

// 0x8258EAB0. Videos are saved outside the intro, a replay and a game's level; the cinema opens outside a game's level
// and the garage.
void Pause_ShowPhotosAndVideosMenu(Pause* scene)
{
    auto* const list = static_cast<Pause_PhotosAndVideosMenuList*>(
        ListFromHandle(scene->photosAndVideosList, g_pausePhotosListClass, g_pausePhotosListBaseClass, u"Pause_PhotosAndVideosMenuList"));
    GameWorld* const world = scene->app->activeWorld;
    const WorldLevel* const level = world->level;
    int32_t count = 0;
    g_pausePhotoEntries[count++] = kTakePhoto;
    g_pausePhotoEntries[count++] = kOpenPhotoAlbum;
    if (!Movie_SameAsset(&g_startIntroLevelId, world) && world->levelNumber != 1 && !level->garage)
        g_pausePhotoEntries[count++] = kSaveVideo;
    if (!level->gameId && !Movie_SameAsset(&g_garageLevelId, world))
        g_pausePhotoEntries[count++] = kOpenCinema;
    g_pausePhotoEntryCount = count;
    DeleteAllItems(list);
    list->itemCount = count;
    XuiClassList_InsertItemsAtTop(list, count);
    XuiElementSetShow(scene->photosAndVideosList, 1);
    XuiElement_FocusForUser(scene->photosAndVideosList, kAnyUser);
    scene->replayToReplace = -1;
    Pause_SetButtonPrompts(scene, "select", "resumegame", "ChooseStorageDevice", "");
    XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 1);
}

// 0x8258EC48. Only the first player, signed in with storage and not a guest, may use them.
int32_t Pause_HandlePhotosPagePress(Pause* scene, void* source)
{
    if (source == scene->xButton)
    {
        Profile_ChooseSaveDevice(Owner(scene), 1, nullptr, 0, 0);
        return 1;
    }
    if (source != scene->photosAndVideosList && source != scene->aButton)
        return 1;
    const int32_t entry = g_pausePhotoEntries[XuiList_GetCurrentItem(scene->photosAndVideosList)];
    Profile* const owner = Owner(scene);
    const Profile* const first = g_session.players[0];
    const GameWorld* const world = scene->app->activeWorld;
    const bool busy = world->holds.holdCounts[1] || world->holds.releaseTimers[1] > 0.0f;

    // 0 for a player who may go on; the error box otherwise.
    const auto check = [&]() -> void (*)(Pause*) {
        if (!owner)
            return Pause_ShowNoProfileMessage;
        if (owner != first || owner->isGuest || owner->isSignedOut)
            return owner->isSignedOut ? Pause_ShowNoProfileMessage : Pause_ShowPhotosPrivilegeError;
        return nullptr;
    };

    switch (entry)
    {
    case kTakePhoto:
    {
        if (busy)
            return 1;
        if (auto* const fail = check())
        {
            fail(scene);
            return 1;
        }
        if (!Profile_IsContentDeviceReady(owner))
        {
            Pause_ShowNoStorageMessage(scene);
            return 1;
        }
        LevelScript_TakeReplayThumbnail(HolderScript());
        GameWorld* const photoWorld = scene->app->activeWorld ? scene->app->activeWorld : HolderWorld();
        PhotoMode* const mode = photoWorld && photoWorld->level ? &photoWorld->level->photoMode : nullptr;
        PhotoMode_Enter(mode, owner, Pause_OnPhotoModeExit, nullptr);
        g_pausePhotoModeWorld = scene->ownerWorld;
        g_pausePhotoModePlayer = Owner(scene);
        PauseMenu_Close(owner, 0);
        UI_AddPauseHold();
        return 1;
    }
    case kOpenPhotoAlbum:
        if (auto* const fail = check())
        {
            fail(scene);
            return 1;
        }
        if (g_isPhotoAlbumOpen)
            return 1;
        if (!Profile_IsContentDeviceReady(owner))
        {
            Pause_ShowNoStorageMessage(scene);
            return 1;
        }
        LevelScript_TakeReplayThumbnail(HolderScript());
        scene->photoAlbumScene = OpenAlbum(scene, kPhotoAlbumScene, Pause_OnPhotoAlbumClosed, false, owner);
        HideForAlbum(scene);
        return 1;
    case kSaveVideo:
    {
        if (!owner || owner->isSignedOut)
        {
            Pause_ShowNoProfileMessage(scene);
            return 1;
        }
        if (owner != first || owner->isGuest)
        {
            Pause_ShowPhotosPrivilegeError(scene);
            return 1;
        }
        if (!Profile_IsContentDeviceReady(owner))
        {
            Pause_ShowNoStorageMessage(scene);
            return 1;
        }
        const LevelScript* const script = Level_CurrentScript();
        char16_t text[kTextSize] = {};
        if (!(script && script->hasRecording && script->hasRecordingArena) || busy)
        {
            GameText_GetIngame("replay_saving_notallow", text, kTextSize, 1);
        }
        else if (script->replaySave->recording->isSaving)
        {
            Pause_ShowPhotosPrivilegeError(scene);
            return 1;
        }
        else if (!Storage_HasFreeSpace(owner, Replay_CalcRecordingSize(), 0))
        {
            GameText_GetFrontEnd("storage_nospace", text, kTextSize, 1);
        }
        else
        {
            ReplayAlbum* const album = ReplayAlbum_Get();
            ReplayAlbum_FindSaved(album);
            if (Array_Count(album->SaveSlotAlbum::usedSlots) < album->SaveSlotAlbum::slotCount)
            {
                ShowReplayKeyboard(scene, owner);
                return 1;
            }
            if (g_isReplayAlbumOpen)
                return 1;
            scene->replayToReplace = -1;
            scene->replayAlbumScene = OpenAlbum(scene, kReplayAlbumScene, Pause_OnReplayAlbumClosed, true, owner);
            HideForAlbum(scene);
            return 1;
        }
        ShowBox(scene, text, "continue");
        return 1;
    }
    case kOpenCinema:
        if (auto* const fail = check())
        {
            fail(scene);
            return 1;
        }
        if (g_isReplayAlbumOpen)
            return 1;
        if (!Profile_IsContentDeviceReady(owner))
        {
            Pause_ShowNoStorageMessage(scene);
            return 1;
        }
        scene->replayAlbumScene = OpenAlbum(scene, kReplayAlbumScene, Pause_OnReplayAlbumClosed, false, owner);
        HideForAlbum(scene);
        return 1;
    default:
        return 1;
    }
}

// 0x8258F368
void Pause_OnPhotoAlbumClosed(void* data)
{
    auto* const scene = static_cast<Pause*>(data);
    ButtonBar_SetShown(scene->buttonBarScene, 1);
    ShowAfterAlbum(scene);
    scene->photoAlbumScene = kNoScene;
}

// 0x8258F3F0. An entry picked to save over asks for the replay's name.
void Pause_OnReplayAlbumClosed(void* data)
{
    auto* const scene = static_cast<Pause*>(data);
    ButtonBar_SetShown(scene->buttonBarScene, 1);
    Profile* const owner = Owner(scene);
    ShowAfterAlbum(scene);
    scene->replayAlbumScene = kNoScene;
    if (scene->replayToReplace > -1)
        ShowReplayKeyboard(scene, owner);
}

// 0x8258F558. The "saving" box stays at least its 3 seconds; then the result shows.
void Pause_UpdateReplaySaveStatus(Pause* scene, float frameTime)
{
    if (!scene->isSavingReplay)
        return;
    if (scene->savingBoxTime > frameTime)
    {
        scene->savingBoxTime -= frameTime;
        return;
    }
    if (!scene->isReplaySaveDone)
        return;
    scene->isSavingReplay = 0;
    scene->isReplaySaveDone = 0;
    const uint32_t box = scene->savingBoxScene;
    App_CloseScene(g_app, &box, 0);
    scene->savingBoxScene = kNoScene;
    char16_t done[kTextSize] = {};
    char16_t failed[kTextSize] = {};
    Replay_GetSavingTexts(nullptr, done, failed, nullptr, kTextSize);
    MessageBox_ShowOneButton(Owner(scene), reinterpret_cast<void*>(scene->ownerWorld), scene->replaySaveSucceeded ? done : failed,
                             "replay_saving_done_button", Pause_OnMessageBoxDismissed, scene);
    g_isPauseMessageOpen = 1;
}

// 0x8258F688
void Pause_OnReplaySaveComplete(bool succeeded, void* data)
{
    auto* const scene = static_cast<Pause*>(data);
    scene->isReplaySaveDone = 1;
    scene->replaySaveSucceeded = succeeded;
}

// 0x8258F6A0. Holds the game again and reopens the pause menu; a recording level's script notes the pause.
void Pause_OnPhotoModeExit()
{
    if (g_uiPauseHolds > 0 && --g_uiPauseHolds == 0)
        Worlds_Resume();
    void* target = reinterpret_cast<void*>(g_pausePhotoModeWorld);
    if (!target)
        target = World_GetLocalPlayerActor(HolderWorld());
    if (!target)
        return;
    LevelScript* script = HolderScript();
    if (!script)
        script = Level_CurrentScript();
    if (script && script->isRecording && !script->isReplay)
        script->skipsNextGrab = 1;
    PauseMenu_Open(target, g_pausePhotoModePlayer);
}

// 0x8258F7C8. Saves the replay under the name, over the picked entry or in a free one.
void Pause_OnReplayNameEntered(bool success, void* data)
{
    if (!success)
        return;
    auto* const scene = static_cast<Pause*>(data);
    ReplayAlbum* const album = ReplayAlbum_Get();
    if (Array_Count(album->SaveSlotAlbum::usedSlots) >= album->SaveSlotAlbum::slotCount && scene->replayToReplace <= -1)
        return;
    const int32_t failed = ReplayAlbum_SaveReplay(album, scene->replayToReplace, g_enteredReplayName, 0, nullptr, 0, kReplaySaveKind,
                                                  Pause_OnReplaySaveComplete, scene);
    std::u16string text(kLongTextSize, u'\0');
    if (failed)
    {
        GameText_GetIngame("saving_failed_title", text.data(), kLongTextSize, 1);
        MessageBox_ShowOneButton(Owner(scene), reinterpret_cast<void*>(scene->ownerWorld), text.c_str(),
                                 "replay_saving_done_button", Pause_OnMessageBoxDismissed, scene);
    }
    else
    {
        GameText_GetIngame("saving_title", text.data(), kLongTextSize, 1);
        scene->savingBoxScene = MessageBox_ShowWithoutButtons(Owner(scene), reinterpret_cast<void*>(scene->ownerWorld), text.c_str());
        scene->isSavingReplay = 1;
        scene->savingBoxTime = kSavingBoxTime;
    }
    g_isPauseMessageOpen = 1;
    scene->replayToReplace = -1;
}

// 0x8258F968
void Pause_ShowPhotosPrivilegeError(Pause* scene)
{
    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd("photos_privilegeerror", text, kTextSize, 1);
    ShowBox(scene, text, "continue");
}

// 0x8258F9E0
void Pause_ShowNoProfileMessage(Pause* scene)
{
    char16_t text[kTextSize] = {};
    GameText_GetIngame("noprofile", text, kTextSize, 1);
    ShowBox(scene, text, "continue");
}

// 0x8258FA58
void Pause_ShowNoStorageMessage(Pause* scene)
{
    char16_t text[kTextSize] = {};
    GameText_GetIngame("nostorage", text, kTextSize, 1);
    ShowBox(scene, text, "continue");
}

// 0x8258FAD0 is the deleting form: the base's destructor, then Mem_Free.
Pause_PhotosAndVideosMenuList::~Pause_PhotosAndVideosMenuList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t Pause_PhotosAndVideosMenuList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x8258FB28. The entry's text, and its icon in column 1.
int32_t Pause_PhotosAndVideosMenuList::FillItem(int32_t index, GameListItem* item)
{
    const MenuEntry& entry = kPhotos[g_pausePhotoEntries[index]];
    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd(entry.text, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    AssetId icon = 0;
    if (entry.icon[0] && NamedAssets_Find(entry.icon, &icon))
        ListItem_SetImageAsset(item, 1, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t Pause_PhotosAndVideosMenuList::GetItemCount()
{
    return itemCount;
}

// 0x8258FC10
Pause_PlayerList::Pause_PlayerList()
{
    NamedAssets_Find("multiplayer_voiceicon", &voiceIcon);
    NamedAssets_Find("multiplayer_voicespeakingicon", &voiceSpeakingIcon);
    NamedAssets_Find("multiplayer_muteicon", &muteIcon);
    NamedAssets_Find("multiplayer_trueskillicon", &trueskillIcon);
}

// 0x8258FCC0 is the deleting form: the rows, the base's destructor and Mem_Free.
Pause_PlayerList::~Pause_PlayerList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t Pause_PlayerList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x8258FD28. The row's name, voice icon and colour; its games played show in ranked games. The Xbox reads a remote
// player's games from its profile without checking there is one.
int32_t Pause_PlayerList::FillItem(int32_t index, GameListItem* item)
{
    void* control = XuiList_GetItemControl(object, index);
    PausePlayerListEntry& entry = entries.at(static_cast<size_t>(index));
    ListItem_SetText(item, 0, entry.gamertag.c_str());
    if (MultiplayerObject* const player = PartyNetObjects_Find(ListedParty(this)->netObjects, &entry.playerKey))
    {
        entry.xuid = NetPlayer_GetXuid(player);
        entry.hasGamercard = entry.hasGamercard && PlayerFields(player)->hasGamercard()->GetLocalValue();
        if (entry.hasColour)
        {
            uint32_t colour = 0;
            entry.colour = *NetPlayer_GetColour(&colour, player);
        }
        Pause_PlayerList_SetVoiceIcon(this, index, item);

        bool games = false;
        if (OnlineSplit())
        {
            const MultiPlayerMenu_c* const menu = UIManager_Get()->menu;
            games = menu && !menu->matchTypeMenu->matchType;
        }
        else if (g_slaveParty->state == kConnected)
        {
            games = g_slaveParty->session->isRankedMatch != 0;
        }
        ListItem_ClearImage(control, item, 1);
        if (games && player->profile)
        {
            char16_t text[kCountSize] = {};
            WString_Printf(text, kCountSize, u"%d", static_cast<int32_t>(player->profile->skillGames[0]));
            ListItem_SetText(item, 1, text);
        }
    }
    if (entry.hasColour)
        ListItem_SetBackgroundColour(&control, entry.colour, 1.0f);
    return 1;
}

// 0x82CC58A8, shared
int32_t Pause_PlayerList::GetItemCount()
{
    return itemCount;
}

// 0x8258FF60. The UI manager's party while it's online and split, else the game's players.
bool Pause_PlayerList_Refresh(Pause_PlayerList* list)
{
    std::vector<PausePlayerListEntry> entries;
    if (OnlineSplit())
    {
        list->listsParty = 1;
        const auto& players = g_partyParty->netObjects->objectsByClass.at(kPlayerClass);
        entries.reserve(players.size());
        for (const auto& player : players)
            Pause_PlayerList_AddPartyPlayer(&entries, player.second);
    }
    else
    {
        list->listsParty = 0;
        entries.reserve(MultiplayerObjectMaps_Get(g_slaveParty->netObjects->objectsByClass, kPlayerClass).size());
        MultiplayerObjectCursor cursor;
        for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
            Pause_PlayerList_AddGamePlayer(&entries, cursor.current->second);
    }

    if (SameEntries(entries, list->entries))
    {
        for (int32_t i = 0; i < list->itemCount; ++i)
        {
            PausePlayerListEntry& row = list->entries.at(static_cast<size_t>(i));
            const int32_t voice = entries.at(static_cast<size_t>(i)).voiceIcon;
            if (row.voiceIcon == voice)
                continue;
            row.voiceIcon = voice;
            GameListItem* const item = list->Item(i);
            ListItem_ClearImage(XuiList_GetItemControl(list->object, i), item, 0);
            if (const AssetId* const icon = VoiceIcon(list, voice))
                ListItem_SetImageAsset(item, 0, icon);
        }
        return false;
    }

    if (list->itemCount)
        DeleteAllItems(list);
    list->entries.swap(entries);
    list->itemCount = static_cast<int32_t>(list->entries.size());
    if (list->itemCount)
        XuiClassList_InsertItemsAtTop(list, list->itemCount);
    return true;
}

// 0x82590440. item null is the row's own.
void Pause_PlayerList_SetVoiceIcon(Pause_PlayerList* list, int32_t index, GameListItem* item)
{
    const PausePlayerListEntry& entry = list->entries.at(static_cast<size_t>(index));
    if (!item)
        item = list->Item(index);
    ListItem_ClearImage(XuiList_GetItemControl(list->object, index), item, 0);
    if (const AssetId* const icon = VoiceIcon(list, entry.voiceIcon))
        ListItem_SetImageAsset(item, 0, icon);
}

// 0x825904E0
void Pause_PlayerList_AddPartyPlayer(std::vector<PausePlayerListEntry>* entries, MultiplayerObject* player)
{
    entries->push_back(MakeEntry(player));
}

// 0x82590608. A player with a colour shows it.
void Pause_PlayerList_AddGamePlayer(std::vector<PausePlayerListEntry>* entries, MultiplayerObject* player)
{
    PausePlayerListEntry entry = MakeEntry(player);
    entry.hasColour = player->colour != kNoColour;
    entries->push_back(entry);
}

// 0x82590740. None in a local game or without a headset; a remote player may be muted.
int32_t NetPlayer_GetVoiceIcon(MultiplayerObject* player)
{
    if (player->party->mode == kModeLocal)
        return kVoiceNone;
    if (!NetObj_IsLocal(player) && NetPlayer_IsMuted(player, nullptr))
        return kVoiceMuted;
    if (!PlayerFields(player)->hasHeadset()->GetLocalValue())
        return kVoiceNone;
    return NetPlayer_IsHeardTalking(player) ? kVoiceSpeaking : kVoiceQuiet;
}

// 0x825907F8. The Xbox looks the gamercard's user up as given, which finds no one for 255.
int32_t Pause_PlayerList::HandleItemAction(int32_t index, int32_t key, uint8_t user)
{
    if (index >= static_cast<int32_t>(entries.size()))
        return 0;
    PausePlayerListEntry& entry = entries.at(static_cast<size_t>(index));
    MultiplayerObject* const player = PartyNetObjects_Find(ListedParty(this)->netObjects, &entry.playerKey);
    if (key == kGamercardKey)
    {
        const Profile* const profile = Profile_FindLocal(user);
        if (entry.hasGamercard && profile && !g_isSignOutPending && !profile->profileViewingPrivilege)
        {
            PlaySound(kSelectSound);
            XamShowGamerCardUIForXUID(user, entry.xuid);
        }
        else
        {
            PlaySound(kCantSound);
        }
        return 1;
    }
    if (key != kMuteKey)
        return 0;
    if (!player)
    {
        PlaySound(kCantSound);
        return 1;
    }
    if (NetObj_IsLocal(player))
        return 1;
    PlaySound(kSelectSound);
    switch (Profile_GetMuteStateForPad(user, &entry.xuid))
    {
    case kOnMuteList:
        UI_ShowMessageId(UIManager_Get(), kNotConnectedMessage);
        break;
    case kInMuteSet:
        if (Profile_SetMuted(Profile_FindLocal(user), &entry.xuid, false))
            g_haveVoiceRightsChanged = 1;
        break;
    case kNotMuted:
        if (Profile_SetMuted(Profile_FindLocal(user), &entry.xuid, true))
            g_haveVoiceRightsChanged = 1;
        break;
    default:
        break;
    }
    return 1;
}

// 0x825909A8. A remote player's row offers muting, a row with a gamercard offers it; B always resumes.
void Pause_PlayerList_GetButtonPrompts(Pause_PlayerList* list, uint8_t user, const char** a, const char** b,
                                       const char** x, const char** y)
{
    *a = "";
    *b = "";
    *x = "";
    *y = "";
    const int32_t current = XuiList_GetCurrentItem(list->object);
    if (current >= 0)
    {
        const PausePlayerListEntry& entry = list->entries.at(static_cast<size_t>(current));
        if (MultiplayerObject* const player = PartyNetObjects_Find(ListedParty(list)->netObjects, &entry.playerKey))
        {
            if (!NetObj_IsLocal(player))
            {
                const int32_t status = Profile_GetMuteStateForPad(user, &entry.xuid);
                if (status == kInMuteSet)
                    *a = "mpfrontend_unmute";
                else if (status == kNotMuted)
                    *a = "mpfrontend_mute";
            }
            const Profile* const profile = user != kAnyUser ? Profile_FindLocal(user) : nullptr;
            if (g_session.hasFirstPlayer && profile && !g_isSignOutPending && !profile->profileViewingPrivilege &&
                PlayerFields(player)->hasGamercard()->GetLocalValue())
                *y = "mpfrontend_gamercard";
        }
    }
    *b = "resumegame";
}

// 0x8255A188. Holds the frontend world's groups while the pick is up.
void FrontendLoadVehicleDisplay_Open(Profile* player, uint8_t slot, const AssetId* blueprint)
{
    if (g_loadVehicleScene != kNoScene)
        return;
    IngameView_ShowButtonMenu(player, CameraSystem_IsSplitScreen() ? 2 : 4);
    g_loadVehicleScene = App_OpenScene(g_app, kLoadVehicleScene, nullptr, static_cast<uint32_t>(player->padIndex), 0,
                                   0, 0, 0, 0);
    void* const object = App_FindScene(g_app, g_loadVehicleScene);
    if (!g_frontendLoadVehicleDisplayClass)
    {
        g_frontendLoadVehicleDisplayClass = XuiFindClass(u"FrontendLoadVehicleDisplay_c");
        g_frontendLoadVehicleDisplayBaseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    auto* const display = static_cast<IngameLoadVehicleDisplay*>(instance);
    if (!display)
        return;
    PlaySound(kOpenSound);
    IngameLoadVehicleDisplay_c_SetMenuMode(display, 0, blueprint, 0);
    display->callback = Pause_OnVehiclePicked;
    display->callbackData = reinterpret_cast<void*>(static_cast<uintptr_t>(slot));
    display->holdsWorldGroups = 1;
    EntityGroupPauses_HoldOrRelease(&g_uiWorld->holds, 0xFFFF, 0);
}

// 0x8255B710. Not in a world whose levelNumber is 1 or a game's level; offline it needs flag 1699, online the
// level's garage.
bool World_CanBuildVehicle(GameWorld* world)
{
    const WorldLevel* const level = world->level;
    const bool hasOnlineGarage = level->garage && g_isOnline;
    if ((!FlagSet(kFlagBuildVehicle) && !g_isOnline) || world->levelNumber == 1 || level->gameId ||
        (g_isOnline && !hasOnlineGarage))
        return false;
    const BlueprintSaveState* const state = entityStateSaveBlueprint_GetState();
    for (const void* const block : state->blueprints)
    {
        if (block)
            return false;
    }
    return true;
}
