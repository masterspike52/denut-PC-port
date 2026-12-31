#include "game/start_menu.h"

#include <cstring>
#include <iterator>
#include <utility>

#include "core/array.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/anim_clip.h"
#include "game/anim_player.h"
#include "game/animation.h"
#include "game/content_albums.h"
#include "game/cutscene.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/exit_game.h"
#include "game/game_information.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/mods_menu.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/network.h"
#include "game/pause.h"
#include "game/photo_mode.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/settings_menus.h"
#include "game/system_ui.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"
#include "platform/platform.h"

uint32_t g_startMenuScene;             // 0x82E1A0BC
uint8_t g_isOnlineAwaitingSignIn;      // 0x82E19E2F
int32_t g_hasStartMenuPageMoved;       // 0x82D8F748
StartScreen* g_startScreen;            // 0x82E1A8F8
void* g_startMenuClass;                // 0x82E10580
void* g_startMenuBaseClass;            // 0x82E1057C
void* g_startMenuToolBarListClass;     // 0x82E10578
void* g_startMenuToolBarListBaseClass; // 0x82E10574
void* g_singlePlayerListClass;         // 0x82E10598
void* g_singlePlayerListBaseClass;     // 0x82E10594
void* g_multiplayerListClass;          // 0x82E10588
void* g_multiplayerListBaseClass;      // 0x82E10584
void* g_startMenuPhotosListClass;      // 0x82E10590
void* g_startMenuPhotosListBaseClass;  // 0x82E1058C

namespace
{
constexpr int32_t kStateRoot = -1;
constexpr int32_t kStateWaitsForTransition = -2; // FrontEnd_OnMenusRebuilt doesn't send it back to the root
constexpr int32_t kStateSinglePlayer = 0;
constexpr int32_t kStateMultiPlayer = 1;
constexpr int32_t kStateGameInformation = 2;
constexpr int32_t kStatePhotos = 3;
constexpr int32_t kStateControls = 4;
constexpr int32_t kStateDisplay = 5;
constexpr int32_t kStateAudio = 6;
constexpr int32_t kStateMods = 7; // not the Xbox's, and the house has nothing for it
constexpr int32_t kToolbarExit = 8; // nor this, which only asks
constexpr uint32_t kSceneIdLimit = 0x6B0000; // ids from the scene table's last bucket on aren't closed as children
constexpr int32_t kAllButtonMenus = 4094;
constexpr int32_t kButtonBarButtons = 4;
constexpr uint8_t kAnyUser = 255;
constexpr int32_t kToolbarCount = 7;
constexpr int32_t kTextSize = 256;
constexpr int32_t kBoxTextSize = 2048;
constexpr float kIdleSeconds = 120.0f;
constexpr int32_t kMusicHoldFrames = 15;
constexpr float kStorageWaitSeconds = 2.0f;
constexpr uint32_t kButtonX = 0x4000;
constexpr int32_t kSelectSound = 0;
constexpr int32_t kMoveSound = 2;
constexpr int32_t kSystemUIStorage = 6;
constexpr int32_t kPhotoAlbumScene = 30;
constexpr int32_t kReplayAlbumScene = 31;
constexpr int32_t kAudioSettingsScene = 25;
constexpr int32_t kDisplaySettingsScene = 26;
constexpr int32_t kGameInformationScene = 27;
constexpr int32_t kIntroMovieCount = 6;
constexpr uint32_t kFlagGameStarted = 39;
constexpr uint32_t kFlagIntroSeen = 426;
constexpr uint32_t kFlagIntroSkip = 1804;
constexpr uint32_t kTitleId = 0x4D5307ED;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kNotifySliderMoved = 11;
constexpr uint32_t kMessageNotify = 14;

struct MenuEntry
{
    const char* icon;
    const char* text;
};

// 0x82D8B640
constexpr MenuEntry kToolbar[kToolbarCount] = {
    {"startmenusingleplayer", "startmenu_singleplayer"},
    {"startmenumultiplayer", "startmenu_multiplayer"},
    {"pausemenugameinformation", "pause_gameinformation"},
    {"pausemenuphotosandvideos", "pause_photosandvideos"},
    {"pausemenucontrolsettings", "pause_controlsettings"},
    {"pausemenudisplaysettings", "pause_displaysettings"},
    {"pausemenuaudiosettings", "pause_audiosettings"},
};

// 0x82D8B608
constexpr MenuEntry kSinglePlayer[] = {
    {"startmenunewgame", "startmenu_newgame"},
    {"startmenucontinuegame", "startmenu_continuegame"},
};

// 0x82D8B630
constexpr MenuEntry kMultiPlayer[] = {
    {"startmenucontest", "startmenu_contest"},
    {"startmenucontestoffline", "startmenu_contest_offline"},
};

// 0x82D8B618
constexpr MenuEntry kPhotos[] = {
    {"photosandvideosopenphotoalbum", "pause_openphotoalbum"},
    {"photosandvideosopencinema", "pause_opencinema"},
    {"photosandvideosopenintromovies", "pause_openintromovies"},
};

// 0x82D8B5E0, the start screen timeline's named frames.
constexpr const char16_t* kFrames[10] = {
    u"DoNothing",
    u"TransTo",
    u"EndTransTo",
    u"DoneTransTo",
    u"TransToPressStart",
    u"EndTransToPressStart",
    u"DoneTransToPressStart",
    u"TransToCorner",
    u"EndTransToCorner",
    u"DoneTransToCorner",
};

// An intro movie the photos page offers once its flag is set, 40 bytes on the Xbox.
struct IntroMovie
{
    char name[32];  // its title's text key
    uint32_t flag;  // 0x20, the flag that unlocks it
    AssetId asset;  // 0x24, the level script that plays it
};

// 0x82CF1DF8. The static initializer of the table at 0x82DA23C8.
const IntroMovie kIntroMovies[kIntroMovieCount] = {
    {"nutty_acres", 209, AssetId_FromName("aid_script_banjox_nuttyacres_act1_intro", 0)},
    {"banjoland", 207, AssetId_FromName("aid_script_banjox_banjoland_act1_intro", 0)},
    {"cpu", 208, AssetId_FromName("aid_script_banjox_cpu_act1_intro", 0)},
    {"jiggoseum", 213, AssetId_FromName("aid_script_banjox_worldofsport_act1_intro", 0)},
    {"ter", 211, AssetId_FromName("aid_script_banjox_terrorium_act1_intro", 0)},
    {"dlc1", 1258, AssetId_FromName("aid_script_banjoxdlc_carpark_act1_intro", 0)},
};

// What the album scenes (30 and 31) are opened with.
struct AlbumSceneParams
{
    void (*onClosed)(void* data); // 0x00, called once it closes
    void* context;                // 0x04, its data
    int32_t picksEntry;           // 0x08, set, the scene picks an entry to save over
    int32_t* pickedEntry;         // 0x0C, where it puts the entry
};

// A friend in the party's list, 120 bytes on the Xbox: their XUID, the title they play and its session.
struct XboxPartyUser
{
    uint64_t xuid;        // 0x00, the XUID
    uint8_t unk08[0x18];
    uint32_t titleId;        // 0x20, the title id
    uint8_t unk24[4];
    uint8_t sessionInfo[0x3C];   // 0x28, the XSESSION_INFO; its first 8 bytes are the session id
    uint8_t unk64[0x14];
};

// The party's xboxParty: the users the library last listed.
struct XboxParty
{
    uint32_t userCount; // 0x00, the count
    uint8_t unk04[4];
    XboxPartyUser users[32]; // 0x08
};
static_assert(sizeof(XboxParty) == 0xF08);

const XboxParty& PartyUsers(const MultiplayerSession* party)
{
    return *reinterpret_cast<const XboxParty*>(party->xboxParty);
}

void SetPageTitle(StartMenu* menu, int32_t page)
{
    char16_t text[kTextSize] = {};
    if (page == kStateMods)
        WString_CopyS(text, kTextSize, kModsTitle);
    else if (page == kToolbarExit)
        WString_CopyS(text, kTextSize, kExitGameTitle);
    else
        GameText_GetFrontEnd(kToolbar[page].text, text, kTextSize, 1);
    XuiTextElement_SetText(menu->titleText, text);
}

bool InGameSession(const XboxPartyUser& entry)
{
    constexpr uint8_t kNoSession[8] = {};
    return entry.titleId == kTitleId && std::memcmp(entry.sessionInfo, kNoSession, sizeof(kNoSession)) != 0;
}

bool InParty(const MultiplayerSession* party, uint64_t xuid)
{
    const XboxParty& users = PartyUsers(party);
    for (uint32_t i = 0; i < users.userCount; ++i)
    {
        if (users.users[i].xuid == xuid)
            return true;
    }
    return false;
}

Profile* Owner(const StartMenu* menu)
{
    return menu->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(menu->userIndex);
}

bool TestFlag(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

void PlaySound(int32_t sound)
{
    Audio_PlayCueFromTable(g_frontendSounds, sound);
}

void* World()
{
    return g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
}

void* SceneWorld(const UIScene* scene)
{
    return reinterpret_cast<void*>(scene->ownerWorld);
}

int32_t CountWorlds()
{
    int32_t count = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++count;
    }
    return count;
}

// Every session player may play online.
bool AllOnline()
{
    bool all = true;
    for (int32_t i = 0; i < g_session.humanPlayerCount; ++i)
        all = all && g_session.players[i]->multiplayerPrivilege == 2;
    return all;
}

void CloseScene(uint32_t sceneId, int32_t destroy)
{
    App_CloseScene(g_app, &sceneId, destroy);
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

void DeleteItems(XuiClassList* list)
{
    const int32_t count = static_cast<int32_t>(Array_Count(list->listItems));
    if (count > 0)
        XuiList_DeleteItems(list->object, 0, count);
}

// Empties the list, gives it count items, and shows and focuses its control.
template <typename List>
List* Refill(void* control, void*& listClass, void*& baseClass, const char16_t* name, int32_t count)
{
    auto* const list = static_cast<List*>(ListFromHandle(control, listClass, baseClass, name));
    DeleteItems(list);
    list->itemCount = count;
    XuiClassList_InsertItemsAtTop(list, list->itemCount);
    return list;
}

void ShowFooter(StartMenu* menu)
{
    XuiElementSetShow(menu->menuBackdrop, 1);
    XuiElementSetShow(menu->cogs, 1);
}

void SetButtons(StartMenu* menu, int32_t enable)
{
    XuiSend_XM_CONTROL_SET_ENABLE(menu->aButton, enable);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->backButton, enable);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->leftButton, enable);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->rightButton, enable);
}

// Pops the start menu's music off the frontend world's stack.
void PopMusic(const StartMenu* menu)
{
    if (!g_uiWorld)
        return;
    WorldMusic* const block = g_uiWorld->music;
    if (block && menu->menuMusic != -1 && block->musicDepth)
        WorldMusic_PopTrack(block, block->musicStack, &block->musicDepth);
}

// Brings the menu back once a photos page box or album is gone.
void RestoreAfterPhotos(StartMenu* menu)
{
    ButtonBar_SetShown(menu->buttonBarScene, 1);
    menu->isPhotosBoxOpen = 0;
    SetButtons(menu, 1);
    XuiElementSetShow(menu->object, 1);
}

void CloseWaitBox(StartMenu* menu, Profile* owner)
{
    if (menu->storageWaitBox == kNoScene)
        return;
    CloseScene(menu->storageWaitBox, 1);
    IngameView_HideButtonMenu(owner, kAllButtonMenus, 1);
    menu->storageWaitBox = kNoScene;
}

// Destroys one of the menu's settings scenes and its children, and forgets it.
void CloseSettingsScene(UIScene* scene)
{
    if (!scene)
        return;
    const uint32_t child = scene->childSceneId;
    if (child != kNoScene && (child & 0xFFFF0000) < kSceneIdLimit)
    {
        UIScene_Destroy(UIScene_FromObject(App_FindScene(scene->app, child)), 1);
        scene->childSceneId = kNoScene;
    }
    App_CloseScene(scene->app, &scene->sceneId, 1);
}

// Saves the player's game when the settings changed.
void SaveChangedSettings(StartMenu* menu)
{
    if (!menu->haveSettingsChanged)
        return;
    if (Profile* const owner = Owner(menu))
        Player_SaveGame(owner);
    menu->haveSettingsChanged = 0;
}

void HideFooter(StartMenu* menu)
{
    XuiElementSetShow(menu->menuBackdrop, 0);
    XuiElementSetShow(menu->cogs, 0);
}

// Closes one of the settings scenes and gives the menu back its controls.
template <typename Scene>
void CloseSettings(StartMenu* menu, Scene*& scene)
{
    CloseSettingsScene(scene);
    scene = nullptr;
    HideFooter(menu);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->leftButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->rightButton, 1);
    menu->isMovingSlider = 0;
    SaveChangedSettings(menu);
}

void* SceneInstance(uint32_t sceneId, void*& sceneClass, void*& baseClass, const char16_t* name)
{
    if (!sceneClass)
    {
        sceneClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiScene");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(App_FindScene(g_app, sceneId), &instance);
    return instance;
}
} // namespace

// 0x825A0EB0
void StartMenu_CloseDisplaySettings(StartMenu* menu)
{
    CloseSettings(menu, menu->displaySettings);
}

// 0x825A0AD0
void StartMenu_CloseAudioSettings(StartMenu* menu)
{
    CloseSettings(menu, menu->audioSettings);
}

// 0x8259F940. Leaves the old state, readies the new one's buttons, then plays its camera cutscene.
void StartMenu_SetState(StartMenu* menu, int32_t state)
{
    if (menu->isClosing)
        return;
    const bool leavesGraphics = menu->showsGraphics && menu->currentState == kStateGameInformation;
    if (menu->hasChangedState)
        Audio_PlayCueFromTable(g_frontendSounds, state == kStateRoot || leavesGraphics);
    else
        menu->hasChangedState = 1;

    switch (menu->currentState)
    {
    case kStateSinglePlayer:
        XuiElementSetShow(menu->singlePlayerList, 0);
        break;
    case kStateMultiPlayer:
        XuiElementSetShow(menu->multiPlayerList, 0);
        g_isOnlineAwaitingSignIn = 0;
        break;
    case kStateGameInformation:
    case kStateMods:
        if (leavesGraphics)
        {
            GameInformation_LeaveGraphics(static_cast<GameInformation*>(menu->gameInformation));
            menu->showsGraphics = 0;
            menu->startsOnGraphics = state == kStateDisplay;
        }
        CloseSettingsScene(menu->gameInformation);
        menu->gameInformation = nullptr;
        HideFooter(menu);
        break;
    case kStatePhotos:
        XuiElementSetShow(menu->photosAndVideosList, 0);
        HideFooter(menu);
        break;
    case kStateControls:
        XuiElementSetShow(menu->controlSettingsControl, 0);
        HideFooter(menu);
        SaveChangedSettings(menu);
        break;
    case kStateDisplay:
        StartMenu_CloseDisplaySettings(menu);
        break;
    case kStateAudio:
        StartMenu_CloseAudioSettings(menu);
        break;
    case kStateRoot:
        if (menu->buttonBarScene != kNoScene)
        {
            ButtonBar_SetXLabel(menu->buttonBarScene, "");
            ButtonBar_SetYLabel(menu->buttonBarScene, "");
        }
        break;
    default:
        break;
    }

    switch (state)
    {
    case kStateSinglePlayer:
    case kStateControls:
        ButtonBar_SetBLabel(menu->buttonBarScene, "back");
        break;
    case kStateMultiPlayer:
        ButtonBar_SetBLabel(menu->buttonBarScene, "back");
        g_isOnlineAwaitingSignIn = 0;
        break;
    case kStateGameInformation:
    case kStateMods:
        menu->gameInformation = nullptr;
        break;
    case kStatePhotos:
        ButtonBar_SetBLabel(menu->buttonBarScene, "back");
        menu->isIntroMovieListOpen = 0;
        break;
    case kStateDisplay:
        menu->isMovingSlider = 0;
        menu->haveSettingsChanged = 0;
        menu->displaySettings = nullptr;
        break;
    case kStateAudio:
        menu->isMovingSlider = 0;
        menu->haveSettingsChanged = 0;
        menu->audioSettings = nullptr;
        break;
    case kStateRoot:
    {
        Profile* const owner = Owner(menu);
        if (menu->buttonBarScene == kNoScene)
            menu->buttonBarScene = ButtonBar_Open(owner, kButtonBarButtons, 0);
        ButtonBar_SetALabel(menu->buttonBarScene, "select");
        ButtonBar_SetBLabel(menu->buttonBarScene, "back");
        const bool storage = owner && !owner->isSignedOut;
        ButtonBar_SetXLabel(menu->buttonBarScene, storage ? "getthedlc" : "");
        ButtonBar_SetYLabel(menu->buttonBarScene, storage ? "ChooseStorageDevice" : "");
        HideFooter(menu);
        break;
    }
    default:
        break;
    }

    menu->currentState = state;
    EntitySceneControlBanjoXHouseInterior* const camera = menu->houseInterior;
    if (!camera)
        return;
    menu->isPagePending = 1;
    if (menu->showsGraphics || menu->startsOnGraphics)
        return; // the camera stays where the display settings have it
    CutscenePlayer* const player = camera->world->cutscenePlayer;
    if (state >= 0)
    {
        const int32_t view = state == kStateMods ? kStateGameInformation : state;
        CutscenePlayer_Play(player, &camera->pageCutscenes[view], 1, 0, 0);
    }
    else
    {
        CutscenePlayer_Play(player, &camera->pageCutscenes[0], 1, 0, 0);
        Cutscene_SetHeld(player->current, 1);
    }
}

// 0x825A27C8
void StartMenu_CloseConfirmOverwrite(StartMenu* menu)
{
    if (menu->confirmOverwriteScene == kNoScene)
        return;
    Profile* const owner = Owner(menu);
    const uint32_t scene = menu->confirmOverwriteScene;
    App_CloseScene(g_app, &scene, 1);
    IngameView_HideButtonMenu(owner, kAllButtonMenus, 1);
    menu->confirmOverwriteScene = kNoScene;
    if (menu->buttonBarScene != kNoScene)
        ButtonBar_SetShown(menu->buttonBarScene, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->aButton, 1);
}

// 0x8255BA30
void FrontEnd_OnMenusRebuilt()
{
    if (!g_startMenuScene)
        return;
    const UIScene* const found = App_FindSceneInstance(g_app->sceneTable, g_startMenuScene);
    if (!found || found->transitionState)
        return;
    auto* const menu = static_cast<StartMenu*>(App_FindSceneInstance(g_app->sceneTable, g_startMenuScene));
    const int32_t state = menu->currentState;
    if (state == 0 || state == 1)
        return;
    if (state != kStateWaitsForTransition)
        StartMenu_SetState(menu, kStateRoot);
    StartMenu_CloseConfirmOverwrite(menu);
}

// 0x8259F418
StartMenu::StartMenu() : UIScene(78)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&frontendText, &id, "frontend");
    hasChangedState = 0;
    skipsDisabledControls = 1;
}

// 0x8259F0F0
int32_t StartMenu_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const menu = new StartMenu();
    if (!menu)
        return static_cast<int32_t>(0x8007000Eu);
    menu->object = object;
    *instance = menu;
    return 0;
}

// 0x8259F170. A toolbar move goes to StartMenu_OnSelectionChanged; notify 11 is dropped.
int32_t StartMenu::ProcessMessage(XuiMessage* message)
{
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return StartMenu_OnSelectionChanged(this, notify->source, static_cast<const int32_t*>(notify->payload));
    }
    if (message->id == 0)
    {
        message->isHandled = 0;
        return 0;
    }
    if (message->id == kMessageNotify && static_cast<const XuiNotifyData*>(message->payload)->kind == kNotifySliderMoved)
        return 0;
    return UIScene::ProcessMessage(message);
}

// 0x8259F6C8. Finds its parts, fills the toolbar and titles it, and forgets the released session players.
int32_t StartMenu::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"toolBarList", &toolBarListControl);
    XuiElementGetChildById(object, u"singlePlayerList", &singlePlayerList);
    XuiElementGetChildById(object, u"multiPlayerList", &multiPlayerList);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"aButton", &aButton);
    XuiElementGetChildById(object, u"yButton", &yButton);
    XuiElementGetChildById(object, u"rightShoulderButton", &rightShoulderButton);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"subtitleText", &subtitleText);
    XuiElementGetChildById(object, u"leftButton", &leftButton);
    XuiElementGetChildById(object, u"rightButton", &rightButton);
    XuiElementGetChildById(object, u"menuBackdrop", &menuBackdrop);
    XuiElementGetChildById(object, u"cogs", &cogs);
    XuiElementGetChildById(object, u"controlSettingsList", &controlSettingsControl);
    XuiElementGetChildById(object, u"photosAndVideosList", &photosAndVideosList);
    XuiElementGetChildById(object, u"toolBarBackdrop", &toolBarBackdrop);
    menuMusic = -1;

    auto* const toolbar = static_cast<StartMenu_ToolBarList*>(
        ListFromHandle(toolBarListControl, g_startMenuToolBarListClass, g_startMenuToolBarListBaseClass, u"StartMenu_ToolBarList"));
    toolBarList = toolbar;
    toolbar->itemCount = kToolbarCount + 2; // and the mods and the exit
    XuiClassList_InsertItemsAtTop(toolbar, toolbar->itemCount);
    controlSettings = ControlSettings_FromHandle(controlSettingsControl);
    SetPageTitle(this, XuiList_GetCurrentItem(toolBarList->object));

    houseInterior = static_cast<EntitySceneControlBanjoXHouseInterior*>(const_cast<void*>(data));
    for (Profile*& player : g_session.releasedPlayers)
        player = nullptr;
    g_session.retiredPlayerIndices.clear();
    InlineArray_Init(&introMovies, 4, kIntroMovieCount + 1, 0);
    return 1;
}

// 0x8259F550. Closes its boxes, albums and bar, pops its music and lets its text and movie list go.
void StartMenu::OnDestroy()
{
    isClosing = 1;
    if (joinPartyBox != kNoScene)
    {
        CloseScene(joinPartyBox, 0);
        joinPartyBox = kNoScene;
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
    if (buttonBarScene != kNoScene)
    {
        CloseScene(buttonBarScene, 1);
        buttonBarScene = kNoScene;
    }
    if (confirmOverwriteScene != kNoScene)
    {
        Profile* const owner = Owner(this);
        CloseScene(confirmOverwriteScene, 1);
        IngameView_HideButtonMenu(owner, kAllButtonMenus, 1);
        confirmOverwriteScene = kNoScene;
    }
    PopMusic(this);
    menuMusic = -1;
    if (frontendText.data)
    {
        Asset_Release(frontendText.data);
        frontendText.data = nullptr;
    }
    InlineArray_Free(&introMovies);
}

// 0x8259FDA8. The join-party and booted boxes, the invite's hold on the bar, the idle timeout back to the start
// screen, the music, then the state's own update.
void StartMenu::Update(float frameTime)
{
    MultiplayerSession* const party = g_partyParty;
    const bool join = g_session.hasFirstPlayer && InParty(party, g_session.players[0]->xuid) &&
                      MultiplayerSession_HasPartyUserInGame(party);
    if (join && !hasShownJoinPartyBox && joinPartyBox == kNoScene)
    {
        hasShownJoinPartyBox = 1;
        char16_t text[kTextSize];
        LocTextReader_Get(&g_liveChallengeText, "frontend__mpmenus_joinpartyfromfrontend", text, kTextSize, 1);
        joinPartyBox = static_cast<uint32_t>(MessageBox_ShowYesNo(g_session.players[0], SceneWorld(this), text,
                                                            "yesjoinfriend", StartMenu_OnJoinPartyConfirmed, nullptr,
                                                            "nodontjoinfriend", nullptr, nullptr, nullptr, nullptr, 0));
    }
    else if (!join && joinPartyBox != kNoScene)
    {
        CloseScene(joinPartyBox, 0);
        joinPartyBox = kNoScene;
    }

    UIManager* manager = UIManager_Get();
    if (manager->wasBooted)
    {
        if (buttonBarScene != kNoScene)
        {
            CloseScene(buttonBarScene, 1);
            buttonBarScene = kNoScene;
        }
        char16_t text[kBoxTextSize] = {};
        GameText_GetFrontEnd(UIManager_Get()->wasLive ? "startscreen_bootedlostconnection"
                                                    : "startscreen_bootedsignedout",
                             text, kBoxTextSize, 1);
        MessageBox_ShowOneButton(Owner(this), World(), text, "confirm", StartMenu_OnBootedMessageClosed, this);
        manager = UIManager_Get();
        manager->wasBooted = 0;
        manager->wasLive = 0;
        g_session.lostLocalProfile = 0;
        for (Profile*& player : g_session.promptedPlayers)
            player = nullptr;
        isBootedBoxOpen = 1;
    }

    if (Storage_IsMessageBoxOpen())
    {
        if (!holdsBarForInvite && buttonBarScene != kNoScene)
        {
            if (UIScene* const bar = UIScene_FromObject(App_FindScene(g_app, buttonBarScene)))
            {
                ++bar->hideCount;
                holdsBarForInvite = 1;
            }
        }
    }
    else if (holdsBarForInvite && buttonBarScene != kNoScene)
    {
        if (UIScene* const bar = UIScene_FromObject(App_FindScene(g_app, buttonBarScene)))
        {
            --bar->hideCount;
            holdsBarForInvite = 0;
        }
    }

    bool active = false;
    for (const ControllerPad* pad : g_controllerPads)
    {
        if (active)
            break;
        const PadSample& sample = pad->padState.samples[pad->padState.latestIndex];
        active = sample.buttons != 0 || sample.leftX != 0.0f || sample.leftY != 0.0f || sample.rightX != 0.0f ||
                 sample.rightY != 0.0f;
    }
    active = active || g_uploadsInFlight > 0 || replayAlbumScene != kNoScene || photoAlbumScene != kNoScene || currentState != kStateRoot ||
             g_systemUIState == 1 || g_systemUIBlockers;
    if (active)
    {
        idleTimeLeft = kIdleSeconds;
    }
    else if (idleTimeLeft > frameTime)
    {
        idleTimeLeft -= frameTime;
    }
    else
    {
        AssetId id = 0;
        if (NamedAssets_Find("script_startscreen", &id))
        {
            Session_OnHostLeft();
            for (int32_t& scene : g_session.focusScenes)
            {
                if (static_cast<uint32_t>(scene) != kNoScene)
                {
                    CloseScene(static_cast<uint32_t>(scene), 0);
                    scene = -1;
                }
            }
            Level_LoadScene(&id, 0);
        }
    }

    if (CountWorlds() == 1)
    {
        if (musicDelayFrames)
            --musicDelayFrames;
        if (menuMusic == -1 && !musicDelayFrames)
            menuMusic = Audio_PushMusicFromTable(g_frontendSounds, g_uiWorld);
    }

    switch (currentState)
    {
    case kStateWaitsForTransition:
        if (Transitions_IsIdle() && !isBootedBoxOpen)
        {
            Profile* const owner = Owner(this);
            if (buttonBarScene == kNoScene)
                buttonBarScene = ButtonBar_Open(owner, kButtonBarButtons, 0);
            StartMenu_SetState(this, kStateRoot);
        }
        break;
    case kStateRoot: StartMenu_UpdateRoot(this); break;
    case kStateSinglePlayer: StartMenu_UpdateSinglePlayer(this); break;
    case kStateMultiPlayer: StartMenu_UpdateMultiPlayer(this); break;
    case kStateGameInformation:
        if (isPagePending)
        {
            StartMenu_OpenGameInformation(this);
        }
        else if (showsGraphics && static_cast<GameInformation*>(gameInformation)->wantsBack)
        {
            StartMenu_SetState(this, kStateDisplay);
            StartMenu_OpenDisplaySettings(this);
        }
        break;
    case kStateMods:
        if (isPagePending)
            StartMenu_OpenGameInformation(this);
        else if (gameInformation && static_cast<GameInformation*>(gameInformation)->wantsBack)
            StartMenu_SetState(this, kStateRoot);
        break;
    case kStatePhotos:
        if (isPagePending)
            StartMenu_ShowPhotosAndVideosMenu(this);
        break;
    case kStateControls:
        if (isPagePending)
            StartMenu_ShowControlSettings(this);
        break;
    case kStateDisplay:
        if (isPagePending)
        {
            StartMenu_OpenDisplaySettings(this);
        }
        else if (std::exchange(wantsGraphics, 0) && !isClosing)
        {
            showsGraphics = 1;
            StartMenu_SetState(this, kStateGameInformation);
            StartMenu_OpenGameInformation(this);
        }
        break;
    case kStateAudio:
        if (isPagePending)
            StartMenu_OpenAudioSettings(this);
        break;
    default:
        break;
    }
}

// 0x825A03F0. Pushes the music once and waits for the transition before the root state.
void StartMenu::OnTransitionIn()
{
    if (usesSceneStacks)
        UIScene_RegisterFocus(this);
    if (menuMusic == -1)
        menuMusic = Audio_PushMusicFromTable(g_frontendSounds, g_uiWorld);
    StartMenu_SetState(this, kStateWaitsForTransition);
}

// 0x825A0458. Presses go to the state's page while no cutscene plays, from the owner or anyone for a shared menu.
int32_t StartMenu::OnPressing(void* source, int32_t, uint8_t user)
{
    if (isPagePending)
        return 1;
    if (userIndex != kSharedSceneSlot && user != userIndex)
        return 1;
    switch (currentState)
    {
    case kStateRoot: return StartMenu_HandleToolbarPress(this, source, user);
    case kStateSinglePlayer: return StartMenu_HandleSinglePlayerPress(this, source);
    case kStateMultiPlayer: return StartMenu_HandleMultiPlayerPress(this, source);
    case kStatePhotos:
        if (!isPhotosBoxOpen)
            return StartMenu_HandlePhotosAndVideosPress(this, source);
        return 1;
    case kStateControls:
        if (source == controlSettingsControl)
        {
            ControlSettings_ToggleSelected(controlSettings);
            haveSettingsChanged = 1;
            return 0;
        }
        [[fallthrough]];
    case kStateGameInformation:
    case kStateMods:
        if (source != backButton)
            return 0;
        if (currentState == kStateGameInformation && showsGraphics)
            GameInformation_GoBackInGraphics(static_cast<GameInformation*>(gameInformation));
        else
            StartMenu_SetState(this, kStateRoot);
        return 1;
    case kStateDisplay: return StartMenu_HandleDisplaySettingsPress(this, source);
    case kStateAudio: return StartMenu_HandleAudioSettingsPress(this, source);
    default: return 1;
    }
}

// 0x825A0578. A toolbar move retitles the menu and swaps which of the house's attachments shows as picked.
int32_t StartMenu_OnSelectionChanged(StartMenu* menu, void* source, const int32_t* data)
{
    if (source == menu->toolBarListControl && data[0] != data[1])
    {
        XuiClassList_MoveToEnabledItem(menu->toolBarList, data);
        const int32_t index = XuiList_GetCurrentItem(menu->toolBarList->object);
        SetPageTitle(menu, index);
        PlaySound(kMoveSound);
        g_hasStartMenuPageMoved = 1;
        EntitySceneControlBanjoXHouseInterior* const house = menu->houseInterior;
        if (house->pickedPage != -1)
            EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(house, house->pickedPage, 0, 1);
        const int32_t picked = index < kToolbarCount ? index : -1;
        if (picked != -1)
            EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(house, picked, 1, 1);
        house->pickedPage = picked;
    }
    switch (menu->currentState)
    {
    case kStateWaitsForTransition: return 1;
    case kStateSinglePlayer:
        if (source == menu->singlePlayerList)
            PlaySound(kMoveSound);
        return 0;
    case kStateMultiPlayer:
        if (source == menu->multiPlayerList)
            PlaySound(kMoveSound);
        return 0;
    default: return 0;
    }
}

// 0x825A06C0. A picks the page, Y asks for a storage device, left and right move the toolbar, back leaves.
int32_t StartMenu_HandleToolbarPress(StartMenu* menu, void* source, uint8_t user)
{
    if (source == menu->aButton)
    {
        const int32_t index = XuiList_GetCurrentItem(menu->toolBarListControl);
        if (index == kToolbarExit)
        {
            PlaySound(kSelectSound);
            ExitGame_Ask(Owner(menu), World(), nullptr, nullptr);
            return 1;
        }
        StartMenu_SetState(menu, index);
        return 1;
    }
    if (source == menu->yButton)
    {
        Profile* const player = user == kAnyUser ? g_session.players[0] : Profile_FindLocal(user);
        player->canSave = 0;
        Profile_ChooseSaveDevice(player, 1, Session_OnSaveLoaded, 0, 1);
        return 1;
    }
    if (source == menu->leftButton)
    {
        const int32_t index = XuiList_GetCurrentItem(menu->toolBarListControl);
        if (index > 0)
            XuiList_SetCurrentItem(menu->toolBarListControl, index - 1);
        return 1;
    }
    if (source == menu->rightButton)
    {
        const int32_t index = XuiList_GetCurrentItem(menu->toolBarListControl);
        if (index < static_cast<int32_t>(XuiList_GetItemCount(menu->toolBarListControl)) - 1)
            XuiList_SetCurrentItem(menu->toolBarListControl, index + 1);
        return 1;
    }
    AssetId id = 0;
    if (source == menu->backButton && NamedAssets_Find("script_startscreen", &id))
        Level_LoadScene(&id, 0);
    return 1;
}

// 0x825A07F8. X at the root opens the storage device picker; a page waits for the camera cutscene to end.
// The Xbox indexes the pads with the slot unchecked, 255 for a shared menu; the port skips that.
void StartMenu_UpdateRoot(StartMenu* menu)
{
    if (menu->userIndex < kPadCount)
    {
        const PadState& pad = g_controllerPads[menu->userIndex]->padState;
        if ((pad.samples[pad.latestIndex].pressed & kButtonX) && menu->currentState == kStateRoot && !menu->blocksStoragePicker &&
            !menu->isBootedBoxOpen && !menu->isPagePending && !menu->holdsBarForInvite && !menu->isClosing)
        {
            Profile* const player = Owner(menu);
            if (player && !player->isSignedOut && !g_isSignOutPending && player->isAlive)
            {
                g_marketplaceRequest = MarketplaceRequest{player, 0, -1, 0, -1};
                if (g_systemUIState != kSystemUIStorage)
                    SystemUI_SetState(kSystemUIStorage);
            }
        }
    }
    if (menu->isPagePending && StartMenu_IsHouseCameraDone(menu->houseInterior))
        menu->isPagePending = 0;
}

// 0x825A0948. Puts the root's button bar back once the booted box is gone.
bool StartMenu_OnBootedMessageClosed(void* data, Profile* player)
{
    auto* const menu = static_cast<StartMenu*>(data);
    if (!menu)
        return true;
    if (menu->buttonBarScene == kNoScene)
    {
        menu->buttonBarScene = ButtonBar_Open(player, kButtonBarButtons, 0);
        ButtonBar_SetALabel(menu->buttonBarScene, "select");
        ButtonBar_SetBLabel(menu->buttonBarScene, "back");
        ButtonBar_SetXLabel(menu->buttonBarScene, !player || player->isSignedOut ? "" : "getthedlc");
        ButtonBar_SetYLabel(menu->buttonBarScene, "ChooseStorageDevice");
    }
    menu->isBootedBoxOpen = 0;
    return true;
}

// 0x8259FCE0. The first player joins the friend's session if they're still in one.
bool StartMenu_OnJoinPartyConfirmed(void*, Profile* player)
{
    if (!g_session.hasFirstPlayer || player != g_session.players[0])
        return true;
    MultiplayerSession* const party = g_partyParty;
    if (InParty(party, player->xuid) && MultiplayerSession_HasPartyUserInGame(party))
        MultiplayerSession_RequestJoinToPartyUser(party, player->padIndex);
    return true;
}

// 0x825A0A10 is the deleting form: it clears the count, then the base's destructor and Mem_Free.
StartMenu_ToolBarList::~StartMenu_ToolBarList()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t StartMenu_ToolBarList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825A0A70. The page's icon.
int32_t StartMenu_ToolBarList::FillItem(int32_t index, GameListItem* item)
{
    if (index == kStateMods)
    {
        ModsMenu_SetIcon(item, 0);
        return 1;
    }
    AssetId icon = 0;
    NamedAssets_Find(index == kToolbarExit ? kExitGameIcon : kToolbar[index].icon, &icon);
    ListItem_SetImageAsset(item, 0, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t StartMenu_ToolBarList::GetItemCount()
{
    return itemCount;
}

// 0x8259F1D8
int32_t StartMenu_ToolBarList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new StartMenu_ToolBarList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825A0BB8. A toggles moving the slider, which takes left and right while it moves; back leaves otherwise.
int32_t StartMenu_HandleAudioSettingsPress(StartMenu* menu, void* source)
{
    if (source == menu->aButton)
    {
        AudioSettings* const audio = menu->audioSettings;
        if (menu->isMovingSlider)
        {
            menu->isMovingSlider = 0;
            XuiSend_XM_CONTROL_SET_ENABLE(menu->leftButton, 1);
            XuiSend_XM_CONTROL_SET_ENABLE(menu->rightButton, 1);
            if (audio)
                AudioSettings_SetMovingSlider(audio, 0);
        }
        else
        {
            menu->isMovingSlider = 1;
            menu->haveSettingsChanged = 1;
            XuiSend_XM_CONTROL_SET_ENABLE(menu->leftButton, 0);
            XuiSend_XM_CONTROL_SET_ENABLE(menu->rightButton, 0);
            if (audio)
            {
                audio->isMovingSlider = 1;
                audio->movingSlider = XuiElementGetUserFocus(audio->userIndex);
                XuiSend_XM_CONTROL_SET_ENABLE(audio->movingSlider, 1);
                XuiElement_SetNavUpDown(audio->movingSlider, u"", u"");
                PlaySound(kSelectSound);
                AudioSettings_UpdateButtonBar(audio);
            }
        }
        PlaySound(kSelectSound);
    }
    else if (source == menu->backButton && !menu->isMovingSlider)
    {
        StartMenu_SetState(menu, kStateRoot);
    }
    return 1;
}

// 0x825A0CE0. Once the camera is there, the audio settings scene goes in the menu's "audioSettings" element.
// The Xbox leaves the params' third word unset; the port zeroes it.
void StartMenu_OpenAudioSettings(StartMenu* menu)
{
    if (!StartMenu_IsHouseCameraDone(menu->houseInterior))
        return;
    const SettingsParams params{menu->buttonBarScene, "back"};
    UIScene_LoadChildScene(menu, u"audioSettings", kAudioSettingsScene, &menu->audioSettingsScene, menu->userIndex, menu->ownerWorld, 0, 0,
                           &params, 0);
    menu->audioSettings =
        static_cast<AudioSettings*>(SceneInstance(menu->audioSettingsScene, g_audioSettingsClass, g_audioSettingsBaseClass, u"AudioSettings"));
    ShowFooter(menu);
    menu->isPagePending = 0;
}

// 0x825A0DD0. Once the camera is there: the toggle list for the menu's player, its second item current.
void StartMenu_ShowControlSettings(StartMenu* menu)
{
    constexpr int32_t kToggleCount = 3;
    if (!StartMenu_IsHouseCameraDone(menu->houseInterior))
        return;
    ControlSettings* const list = ControlSettings_FromHandle(menu->controlSettingsControl);
    list->playerSlot = menu->userIndex;
    DeleteItems(list);
    list->itemCount = kToggleCount;
    XuiClassList_InsertItemsAtTop(list, kToggleCount);
    XuiList_SetCurrentItem(list->object, 1);
    XuiList_SetCurrentItem(menu->controlSettingsControl, 0);
    XuiElementSetShow(menu->controlSettingsControl, 1);
    XuiElement_FocusForUser(menu->controlSettingsControl, kAnyUser);
    ShowFooter(menu);
    menu->isPagePending = 0;
}

// 0x825A0F98. As the audio page's, for the display page's sliders; leaving marks the settings changed.
int32_t StartMenu_HandleDisplaySettingsPress(StartMenu* menu, void* source)
{
    if (DisplaySettings_IsOptionsPress(menu->displaySettings, source, menu->aButton, &menu->optionsPage))
    {
        menu->wantsGraphics = 1;
        return 1;
    }
    if (source == menu->aButton)
    {
        DisplaySettingsScene* const display = menu->displaySettings;
        if (menu->isMovingSlider)
        {
            menu->isMovingSlider = 0;
            XuiSend_XM_CONTROL_SET_ENABLE(menu->leftButton, 1);
            XuiSend_XM_CONTROL_SET_ENABLE(menu->rightButton, 1);
            if (display)
                DisplaySettings_SetSliderEditing(display, 0);
        }
        else
        {
            menu->isMovingSlider = 1;
            menu->haveSettingsChanged = 1;
            XuiSend_XM_CONTROL_SET_ENABLE(menu->leftButton, 0);
            XuiSend_XM_CONTROL_SET_ENABLE(menu->rightButton, 0);
            if (display)
            {
                display->isMovingSlider = 1;
                display->movingSlider = XuiElementGetUserFocus(display->userIndex);
                XuiSend_XM_CONTROL_SET_ENABLE(display->movingSlider, 1);
                XuiElement_SetNavUpDown(display->movingSlider, u"", u"");
                PlaySound(kSelectSound);
                DisplaySettings_UpdateButtonPrompts(display);
            }
        }
        PlaySound(kSelectSound);
    }
    else if (source == menu->backButton && !menu->isMovingSlider)
    {
        menu->haveSettingsChanged = 1;
        StartMenu_SetState(menu, kStateRoot);
    }
    return 1;
}

// 0x825A10C8. Once the camera is there, the display settings scene goes in "displaySettings".
void StartMenu_OpenDisplaySettings(StartMenu* menu)
{
    if (!StartMenu_IsHouseCameraDone(menu->houseInterior))
        return;
    const SettingsParams params{menu->buttonBarScene, "back", std::exchange(menu->startsOnGraphics, 0), menu->optionsPage};
    UIScene_LoadChildScene(menu, u"displaySettings", kDisplaySettingsScene, &menu->displaySettingsScene, menu->userIndex, menu->ownerWorld,
                           0, 0, &params, 0);
    menu->displaySettings = static_cast<DisplaySettingsScene*>(
        SceneInstance(menu->displaySettingsScene, g_displaySettingsClass, g_displaySettingsBaseClass, u"DisplaySettings"));
    ShowFooter(menu);
    menu->isPagePending = 0;
}

// 0x825A11C0. Once the camera is there, the game information scene goes in "gameInformation", credits offered.
void StartMenu_OpenGameInformation(StartMenu* menu)
{
    if (!StartMenu_IsHouseCameraDone(menu->houseInterior))
        return;
    const bool isMods = menu->currentState == kStateMods;
    const GameInformationParams params{menu->buttonBarScene, "back", menu->toolBarListControl, menu->toolBarBackdrop, menu->titleText, 1,
                                       menu->showsGraphics || isMods, isMods ? GraphicsPage::Mods : menu->optionsPage};
    UIScene_LoadChildScene(menu, u"gameInformation", kGameInformationScene, &menu->gameInformationScene, menu->userIndex, menu->ownerWorld,
                           0, 0, &params, 0);
    menu->gameInformation = static_cast<GameInformation*>(
        SceneInstance(menu->gameInformationScene, g_gameInformationClass, g_gameInformationBaseClass, u"GameInformation"));
    ShowFooter(menu);
    menu->isPagePending = 0;
}

// 0x825A12D0. The online contest wants every session player signed in with multiplayer allowed.
int32_t StartMenu_HandleMultiPlayerPress(StartMenu* menu, void* source)
{
    if (source == menu->multiPlayerList || source == menu->aButton)
    {
        const int32_t index = XuiList_GetCurrentItem(menu->multiPlayerList);
        if (index == 0)
        {
            if (!g_session.hasFirstPlayer)
                return 1;
            if (!AllOnline())
            {
                Multiplayer_RequireOnlineSignIn();
                g_isOnlineAwaitingSignIn = 1;
                return 1;
            }
            UIManager_Get()->isCoop = 0;
            StartMenu_CheckMultiPlayerSave(menu, true);
        }
        else if (index == 1)
        {
            UIManager_Get()->isCoop = 0;
            StartMenu_CheckMultiPlayerSave(menu, false);
        }
        return 1;
    }
    if (source == menu->backButton)
        StartMenu_SetState(menu, kStateRoot);
    return 1;
}

// 0x825A13D8. Leaves without a usable first player; fills the list once the camera is there, and goes on with
// the online choice once the sign-in UI is gone.
void StartMenu_UpdateMultiPlayer(StartMenu* menu)
{
    const Profile* const first = g_session.players[0];
    if (!g_session.hasFirstPlayer || !first || !first->isLocal || first->isAI)
    {
        StartMenu_SetState(menu, kStateRoot);
        return;
    }
    if (menu->isPagePending && StartMenu_IsHouseCameraDone(menu->houseInterior))
    {
        auto* const list = Refill<StartMenu_MultiPlayer>(menu->multiPlayerList, g_multiplayerListClass, g_multiplayerListBaseClass,
                                                         u"StartMenu_MultiPlayer", 2);
        XuiList_SetCurrentItem(list->object, 0);
        XuiElementSetShow(menu->multiPlayerList, 1);
        XuiElement_FocusForUser(menu->multiPlayerList, kAnyUser);
        ShowFooter(menu);
        menu->isPagePending = 0;
    }
    if (g_isOnlineAwaitingSignIn && !g_session.systemUIVisible)
    {
        if (g_session.hasFirstPlayer)
        {
            if (AllOnline())
            {
                UIManager_Get()->isCoop = 0;
                StartMenu_CheckMultiPlayerSave(menu, true);
            }
            else
            {
                Multiplayer_RequireOnlineSignIn();
            }
        }
        g_isOnlineAwaitingSignIn = 0;
    }
}

// 0x825A15E0. A player without storage goes straight on; one with a save loads it first, one without is asked.
void StartMenu_CheckMultiPlayerSave(StartMenu* menu, bool online)
{
    menu->choseOnline = online;
    if (!g_session.hasFirstPlayer)
        return;
    Profile* const player = g_session.players[0];
    if (player->isSignedOut || player->isGuest || !Profile_IsSaveDeviceReady(player) || !player->isSaveDeviceSettled)
    {
        player->canSave = 0;
        StartMenu_LaunchMultiPlayerFrontend(menu, player);
    }
    else if (Player_HasSaveOnStorage(player))
    {
        if (!g_demoFlag[0])
            Player_LoadSaveAsync(player, 0, StartMenu_OnMultiPlayerSaveLoaded, reinterpret_cast<uintptr_t>(menu));
    }
    else
    {
        char16_t text[kBoxTextSize] = {};
        GameText_GetFrontEnd("startmenu_multiplayergamesavenonexist", text, kBoxTextSize, 1);
        MessageBox_ShowYesNo(g_session.players[0], World(), text, "mpfrontend_yes", StartMenu_ConfirmMultiPlayerSave,
                             menu, "mpfrontend_no", nullptr, nullptr, nullptr, nullptr, 0);
    }
}

// 0x825A1738. A corrupt save asks whether to go on without it.
void StartMenu_OnMultiPlayerSaveLoaded(Profile* profile, uintptr_t context, bool ok)
{
    auto* const menu = reinterpret_cast<StartMenu*>(context);
    if (ok)
    {
        StartMenu_ConfirmMultiPlayerSave(menu, profile);
        return;
    }
    char16_t text[kBoxTextSize] = {};
    GameText_GetFrontEnd("startmenu_multiplayergamesavecorrupted", text, kBoxTextSize, 1);
    MessageBox_ShowYesNo(profile, World(), text, "mpfrontend_yes", StartMenu_ConfirmMultiPlayerSave, menu,
                         "mpfrontend_no", nullptr, nullptr, nullptr, nullptr, 0);
    profile->canSave = 0;
}

// 0x825A1808. Saves only with room for two saves; without, the player may go on unsaved.
bool StartMenu_ConfirmMultiPlayerSave(void* menu, Profile* player)
{
    if (Storage_HasFreeSpace(player, 2 * Player_GetSaveDataSize(), 1))
    {
        player->canSave = 1;
        StartMenu_LaunchMultiPlayerFrontend(menu, player);
        return true;
    }
    char16_t text[kBoxTextSize] = {};
    GameText_GetFrontEnd("storage_nospace", text, kBoxTextSize, 1);
    player->canSave = 0;
    MessageBox_ShowYesNo(player, World(), text, "continue", StartMenu_LaunchMultiPlayerFrontend, menu, "cancel",
                         nullptr, nullptr, nullptr, nullptr, 0);
    return true;
}

// 0x825A18F0. Heads for the multiplayer frontend, telling the UI manager whether it's online.
bool StartMenu_LaunchMultiPlayerFrontend(void* data, Profile*)
{
    const auto* const menu = static_cast<const StartMenu*>(data);
    UIManager_Get()->allowsLive = menu->choseOnline;
    AssetId id = 0;
    NamedAssets_Find("multiplayer_frontend", &id);
    g_usesMultiplayerTips = 1;
    Level_LeaveForScene(&id, g_uiWorld, 0, nullptr);
    return true;
}

// 0x825A1958
bool StartMenu_OnNewGameAccepted(void* menu, Profile*)
{
    StartMenu_RequestNewGame(static_cast<StartMenu*>(menu));
    return true;
}

// 0x825A1980 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
StartMenu_MultiPlayer::~StartMenu_MultiPlayer()
{
    if (frontendText.data)
    {
        Asset_Release(frontendText.data);
        frontendText.data = nullptr;
    }
}

StartMenu_MultiPlayer::StartMenu_MultiPlayer()
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&frontendText, &id, "frontend");
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t StartMenu_MultiPlayer::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825A19F8. The entry's text, and its icon in column 1.
int32_t StartMenu_MultiPlayer::FillItem(int32_t index, GameListItem* item)
{
    const MenuEntry& entry = kMultiPlayer[index];
    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd(entry.text, text, kTextSize, 0);
    ListItem_SetText(item, 0, text);
    AssetId icon = 0;
    if (entry.icon[0] && NamedAssets_Find(entry.icon, &icon))
        ListItem_SetImageAsset(item, 1, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t StartMenu_MultiPlayer::GetItemCount()
{
    return itemCount;
}

// 0x8259F2F8
int32_t StartMenu_MultiPlayer_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new StartMenu_MultiPlayer();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825A1AB0. The first player, signed in and not a guest, opens the photo album, the cinema or the intro movies
// they've unlocked; the menu is held while they're up.
int32_t StartMenu_HandlePhotosAndVideosPress(StartMenu* menu, void* source)
{
    if (menu->isPagePending)
        return 0;
    if (source != menu->photosAndVideosList && source != menu->aButton)
    {
        if (source == menu->backButton)
        {
            StartMenu_SetState(menu, kStateRoot);
            return 1;
        }
        return 0;
    }

    const uint32_t index = static_cast<uint32_t>(XuiList_GetCurrentItem(menu->photosAndVideosList));
    if (index < 3)
    {
        Profile* const player = Owner(menu);
        if (!player)
        {
            StartMenu_ShowNoProfileMessage(menu);
        }
        else if (player != g_session.players[0] || player->isGuest || player->isSignedOut)
        {
            if (player->isSignedOut)
                StartMenu_ShowNoProfileMessage(menu);
            else
                StartMenu_ShowPhotosPrivilegeError(menu);
        }
        else
        {
            bool opened = false;
            if (index == 0 && !g_isPhotoAlbumOpen)
            {
                const AlbumSceneParams params{StartMenu_OnPhotosClosed, menu, 0, nullptr};
                menu->photoAlbumScene = App_OpenScene(g_app, kPhotoAlbumScene, &params,
                                             static_cast<uint32_t>(player->padIndex), 0, 0, 0, 0, 0);
                opened = true;
            }
            else if (index == 1 && !g_isReplayAlbumOpen)
            {
                const AlbumSceneParams params{StartMenu_OnReplaysClosed, menu, 0, nullptr};
                menu->replayAlbumScene = App_OpenScene(g_app, kReplayAlbumScene, &params,
                                             static_cast<uint32_t>(player->padIndex), 0, 0, 0, 0, 0);
                opened = true;
            }
            else if (index == 2 && !menu->isIntroMovieListOpen)
            {
                InlineArray& movies = menu->introMovies;
                movies.end = movies.data;
                movies.count = 0;
                for (int32_t i = 0; i < kIntroMovieCount; ++i)
                {
                    if (kIntroMovies[i].flag && TestFlag(player, kIntroMovies[i].flag))
                        *static_cast<int32_t*>(InlineArray_Push(&movies)) = i;
                }
                char16_t text[kTextSize] = {};
                GameText_GetFrontEnd("pick_intro_movie_title", text, kTextSize, 1);
                menu->isIntroMovieListOpen = 1;
                IngameView_ShowListMsgBox(player, text, "view", "back", nullptr, nullptr, StartMenu_OnIntroMoviePicked,
                                          menu, movies.count, StartMenu_GetIntroMovieTitle);
                opened = true;
            }
            if (opened)
            {
                ButtonBar_SetShown(menu->buttonBarScene, 0);
                XuiElementSetShow(menu->object, 0);
            }
        }
    }
    menu->isPhotosBoxOpen = 1;
    SetButtons(menu, 0);
    return 0;
}

// 0x825A1E58
void StartMenu_OnPhotosClosed(void* data)
{
    auto* const menu = static_cast<StartMenu*>(data);
    RestoreAfterPhotos(menu);
    StartMenu_SetState(menu, kStateRoot);
    menu->photoAlbumScene = kNoScene;
}

// 0x825A1EE8
void StartMenu_OnReplaysClosed(void* data)
{
    auto* const menu = static_cast<StartMenu*>(data);
    RestoreAfterPhotos(menu);
    StartMenu_SetState(menu, kStateRoot);
    menu->replayAlbumScene = kNoScene;
}

// 0x825A1F78. Backing out restores the menu; a pick pops the music and requests the movie's level script.
int32_t StartMenu_OnIntroMoviePicked(void* data, int32_t, int32_t index, Profile*)
{
    auto* const menu = static_cast<StartMenu*>(data);
    if (index == -1)
    {
        RestoreAfterPhotos(menu);
        StartMenu_SetState(menu, kStateRoot);
        menu->isIntroMovieListOpen = 0;
        return 1;
    }
    if (index >= 0)
    {
        const int32_t movie = InlineArray_Begin<int32_t>(menu->introMovies)[index];
        if (menu->menuMusic != -1)
        {
            PopMusic(menu);
            menu->menuMusic = -1;
            menu->musicDelayFrames = kMusicHoldFrames;
        }
        Level_Request(reinterpret_cast<intptr_t>(g_uiWorld), &kIntroMovies[movie].asset, 0, 1, 0, 0);
    }
    return 0;
}

// 0x825A2098
int32_t StartMenu_GetIntroMovieTitle(void* data, int32_t index, Profile*, char16_t* out, int32_t capacity)
{
    const auto* const menu = static_cast<const StartMenu*>(data);
    const int32_t movie = InlineArray_Begin<int32_t>(menu->introMovies)[index];
    GameText_GetFrontEnd(kIntroMovies[movie].name, out, capacity, 1);
    return 1;
}

// 0x825A20F0. Once the camera is there; the cinema shows only with downloaded content.
void StartMenu_ShowPhotosAndVideosMenu(StartMenu* menu)
{
    if (!StartMenu_IsHouseCameraDone(menu->houseInterior))
        return;
    Refill<StartMenu_PhotosAndVideos_c>(menu->photosAndVideosList, g_startMenuPhotosListClass, g_startMenuPhotosListBaseClass, u"StartMenu_PhotosAndVideos_c",
                                        g_loadedDlcCount > 0 ? 3 : 2);
    XuiList_SetCurrentItem(menu->photosAndVideosList, 0);
    XuiElementSetShow(menu->photosAndVideosList, 1);
    XuiElement_FocusForUser(menu->photosAndVideosList, kAnyUser);
    ShowFooter(menu);
    menu->isPagePending = 0;
}

// 0x825A2200
void StartMenu_ShowPhotosPrivilegeError(StartMenu* menu)
{
    char16_t text[kTextSize];
    GameText_GetFrontEnd("photos_privilegeerror", text, kTextSize, 1);
    MessageBox_ShowOneButton(g_session.players[0], SceneWorld(menu), text, "continue", StartMenu_OnErrorMessageClosed,
                             menu);
}

// 0x825A2270
void StartMenu_ShowNoProfileMessage(StartMenu* menu)
{
    char16_t text[kTextSize];
    GameText_GetIngame("noprofile", text, kTextSize, 1);
    MessageBox_ShowOneButton(g_session.players[0], SceneWorld(menu), text, "continue", StartMenu_OnErrorMessageClosed,
                             menu);
}

// 0x825A22E0
bool StartMenu_OnErrorMessageClosed(void* data, Profile*)
{
    auto* const menu = static_cast<StartMenu*>(data);
    StartMenu_SetState(menu, kStateRoot);
    menu->isPhotosBoxOpen = 0;
    SetButtons(menu, 1);
    return true;
}

// 0x825A2350 is the deleting form: the base's destructor, then Mem_Free.
StartMenu_PhotosAndVideos_c::~StartMenu_PhotosAndVideos_c() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t StartMenu_PhotosAndVideos_c::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825A23A8. The entry's text, and its icon in column 1.
int32_t StartMenu_PhotosAndVideos_c::FillItem(int32_t index, GameListItem* item)
{
    const MenuEntry& entry = kPhotos[index];
    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd(entry.text, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    AssetId icon = 0;
    if (entry.icon[0] && NamedAssets_Find(entry.icon, &icon))
        ListItem_SetImageAsset(item, 1, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t StartMenu_PhotosAndVideos_c::GetItemCount()
{
    return itemCount;
}

// 0x8259F398
int32_t StartMenu_PhotosAndVideos_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new StartMenu_PhotosAndVideos_c();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825A2460. New game checks the storage first; continue loads the save, a failed load offering a new game.
int32_t StartMenu_HandleSinglePlayerPress(StartMenu* menu, void* source)
{
    if (source == menu->singlePlayerList || source == menu->aButton)
    {
        const int32_t index = XuiList_GetCurrentItem(menu->singlePlayerList);
        if (index == 0)
        {
            StartMenu_RequestNewGame(menu);
        }
        else if (index == 1 && menu->hasSave)
        {
            Profile* const player = Owner(menu);
            if (!player || (!g_demoFlag[0] && !Player_LoadSaveAsync(player, 0, StartMenu_OnContinueSaveLoaded,
                                                                        reinterpret_cast<uintptr_t>(menu))))
            {
                char16_t text[kBoxTextSize] = {};
                GameText_GetFrontEnd("startmenu_multiplayergamesavecorrupted", text, kBoxTextSize, 1);
                MessageBox_ShowYesNo(player, SceneWorld(menu), text, "mpfrontend_yes", StartMenu_OnNewGameAccepted, menu,
                                     "mpfrontend_no", nullptr, nullptr, nullptr, nullptr, 0);
            }
        }
    }
    else if (source == menu->backButton)
    {
        StartMenu_SetState(menu, kStateRoot);
    }
    return 1;
}

// 0x825A25D0. A save past the intro goes into the game, asking first when there's no room to save it; one before
// it starts the game anew, and a failed load offers a new game.
void StartMenu_OnContinueSaveLoaded(Profile* profile, uintptr_t context, bool ok)
{
    auto* const menu = reinterpret_cast<StartMenu*>(context);
    char16_t text[kBoxTextSize] = {};
    if (!ok)
    {
        GameText_GetFrontEnd("startmenu_multiplayergamesavecorrupted", text, kBoxTextSize, 1);
        MessageBox_ShowYesNo(profile, SceneWorld(menu), text, "mpfrontend_yes", StartMenu_OnNewGameAccepted, menu,
                             "mpfrontend_no", nullptr, nullptr, nullptr, nullptr, 0);
        return;
    }
    if (!TestFlag(profile, kFlagIntroSkip))
    {
        StartMenu_StartNewGame(true);
        return;
    }
    if (Storage_HasFreeSpace(profile, 2 * Player_GetSaveDataSize(), 1))
    {
        profile->canSave = 1;
        StartMenu_EnterGame(menu, profile);
        return;
    }
    LocTextReader_Get(&menu->frontendText, "storage_nospace", text, kBoxTextSize, 1);
    profile->canSave = 0;
    MessageBox_ShowYesNo(profile, SceneWorld(menu), text, "continue", StartMenu_EnterGame, menu,
                         "cancel", StartMenu_RestoreButtonBar, menu, nullptr, nullptr, 0);
}

// 0x825A2768
bool StartMenu_StartUnsavedGame(void*, Profile*)
{
    StartMenu_StartNewGame(false);
    return true;
}

// 0x825A2790
bool StartMenu_RestoreButtonBar(void* data, Profile*)
{
    const auto* const menu = static_cast<const StartMenu*>(data);
    if (menu->buttonBarScene != kNoScene)
        ButtonBar_SetShown(menu->buttonBarScene, 1);
    return true;
}

// 0x825A2880. Starts a new game for the first player, saving it when asked and they have storage.
bool StartMenu_StartNewGame(bool save)
{
    Profile* const player = g_session.players[0];
    Player_ResetForNewGame(player);
    player->canSave = save && !player->isGuest && !player->isSignedOut;
    Player_SetFlag(player, 0, kFlagGameStarted, true);
    if (g_savesInFlight.load() <= 0 && player->canSave)
        Player_SaveGame(player);
    return StartMenu_EnterGame(nullptr, nullptr);
}

// 0x825A2980. While the camera moves: checks the owner's save, with a box once storage takes over two seconds,
// then fills the list, continue offered and current when the save started a game.
void StartMenu_UpdateSinglePlayer(StartMenu* menu)
{
    if (!menu->isPagePending)
    {
        if (menu->isWaitingForStorage)
        {
            CloseWaitBox(menu, Owner(menu));
            menu->isWaitingForStorage = 0;
        }
        return;
    }

    Profile* const owner = Owner(menu);
    if (menu->isSaveCheckDone)
    {
        CloseWaitBox(menu, owner);
        menu->isWaitingForStorage = 0;
    }
    else if (menu->storageWaitBox == kNoScene)
    {
        if (menu->isWaitingForStorage)
        {
            if (Time_SinceStartup() - menu->storageWaitStartTime > kStorageWaitSeconds)
            {
                char16_t text[kBoxTextSize] = {};
                GameText_GetFrontEnd("storage_waitforstorage", text, kBoxTextSize, 1);
                menu->storageWaitBox = MessageBox_ShowWithoutButtons(owner, nullptr, text);
            }
        }
        else
        {
            menu->storageWaitStartTime = Time_SinceStartup();
            menu->isWaitingForStorage = 1;
        }
    }

    if (owner && !menu->hasStartedSaveCheck)
    {
        if (owner->isSaveDeviceSettled)
        {
            menu->hasSave = 0;
            menu->canContinue = 0;
            menu->didSaveLoad = 0;
            menu->hasStartedSaveCheck = 1;
            menu->isSaveCheckDone = 1;
            menu->hasSave = Player_HasSaveOnStorage(owner);
            if (menu->hasSave &&
                (g_demoFlag[0] || Player_LoadSaveAsync(owner, 0, StartMenu_OnSinglePlayerSaveLoaded,
                                                           reinterpret_cast<uintptr_t>(menu))))
                menu->isSaveCheckDone = 0;
        }
        else if (owner->isSignedOut || owner->isGuest)
        {
            menu->hasSave = 0;
            menu->canContinue = 0;
            menu->didSaveLoad = 0;
            menu->hasStartedSaveCheck = 1;
            menu->isSaveCheckDone = 1;
        }
    }

    if (StartMenu_IsHouseCameraDone(menu->houseInterior) && menu->isSaveCheckDone == 1)
    {
        // The Xbox reads the flag through the owner unchecked; a loaded save means there was one.
        if (menu->didSaveLoad == 1 && owner && TestFlag(owner, kFlagGameStarted))
            menu->canContinue = 1;
        auto* const list = Refill<StartMenu_SinglePlayer>(menu->singlePlayerList, g_singlePlayerListClass, g_singlePlayerListBaseClass,
                                                          u"StartMenu_SinglePlayer", menu->canContinue ? 2 : 1);
        XuiList_SetCurrentItem(list->object, 0);
        XuiElementSetShow(menu->singlePlayerList, 1);
        XuiElement_FocusForUser(menu->singlePlayerList, kAnyUser);
        if (menu->canContinue)
            XuiList_SetCurrentItem(menu->singlePlayerList, 1);
        ShowFooter(menu);
        menu->isPagePending = 0;
        menu->hasStartedSaveCheck = 0;
    }
}

// 0x825A2D28
void StartMenu_OnSinglePlayerSaveLoaded(Profile*, uintptr_t context, bool ok)
{
    auto* const menu = reinterpret_cast<StartMenu*>(context);
    menu->didSaveLoad = ok;
    menu->isSaveCheckDone = 1;
}

// 0x825A2D38 is the deleting form: it releases the text, then the base's destructor and Mem_Free.
StartMenu_SinglePlayer::~StartMenu_SinglePlayer()
{
    if (frontendText.data)
    {
        Asset_Release(frontendText.data);
        frontendText.data = nullptr;
    }
}

StartMenu_SinglePlayer::StartMenu_SinglePlayer()
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&frontendText, &id, "frontend");
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t StartMenu_SinglePlayer::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82266690. The entry's text, and its icon in column 1.
int32_t StartMenu_SinglePlayer::FillItem(int32_t index, GameListItem* item)
{
    const MenuEntry& entry = kSinglePlayer[index];
    char16_t text[kTextSize] = {};
    GameText_GetFrontEnd(entry.text, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    AssetId icon = 0;
    if (entry.icon[0] && NamedAssets_Find(entry.icon, &icon))
        ListItem_SetImageAsset(item, 1, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t StartMenu_SinglePlayer::GetItemCount()
{
    return itemCount;
}

// 0x8259F258
int32_t StartMenu_SinglePlayer_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new StartMenu_SinglePlayer();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825A2DB0. New game: without a profile or storage it starts unsaved if confirmed; a save to lose is confirmed
// first; then it wants room for the save, or asks to go on without it.
void StartMenu_RequestNewGame(StartMenu* menu)
{
    char16_t text[kBoxTextSize] = {};
    Profile* const player = Owner(menu);
    if (menu->buttonBarScene != kNoScene)
        ButtonBar_SetShown(menu->buttonBarScene, 0);
    if (player->isSignedOut || player->isGuest)
    {
        LocTextReader_Get(&menu->frontendText, "starting_noprofile", text, kBoxTextSize, 1);
        MessageBox_ShowYesNo(player, SceneWorld(menu), text, "confirm", StartMenu_StartUnsavedGame, menu, "cancel",
                             StartMenu_RestoreButtonBar, menu, nullptr, nullptr, 0);
    }
    else if (menu->canContinue || (menu->hasSave && !menu->didSaveLoad))
    {
        LocTextReader_Get(&menu->frontendText, "startmenu_confirmoverwritegame", text, kBoxTextSize, 1);
        menu->confirmOverwriteScene = StartMenu_AskOverwriteGame(player, text, menu);
        XuiSend_XM_CONTROL_SET_ENABLE(menu->aButton, 0);
    }
    else if (Profile_IsSaveDeviceReady(player))
    {
        if (Storage_HasFreeSpace(player, 2 * Player_GetSaveDataSize(), 1))
        {
            StartMenu_StartNewGame(true);
            return;
        }
        LocTextReader_Get(&menu->frontendText, "storage_nospace", text, kBoxTextSize, 1);
        MessageBox_ShowYesNo(player, SceneWorld(menu), text, "continue", StartMenu_StartUnsavedGame, menu, "cancel",
                             StartMenu_RestoreButtonBar, menu, nullptr, nullptr, 0);
    }
    else
    {
        LocTextReader_Get(&menu->frontendText, "storage_nosavedevice", text, kBoxTextSize, 1);
        MessageBox_ShowYesNo(player, SceneWorld(menu), text, "continue", StartMenu_StartUnsavedGame, menu, "cancel",
                             StartMenu_RestoreButtonBar, menu, nullptr, nullptr, 0);
    }
}

// 0x825A3020. A new game with room for the save starts saved; without, the player may go on unsaved.
bool StartMenu_StartNewGameIfSpace(StartMenu* menu, Profile* player)
{
    if (Storage_HasFreeSpace(player, 2 * Player_GetSaveDataSize(), 1))
    {
        StartMenu_StartNewGame(true);
        return true;
    }
    char16_t text[kBoxTextSize] = {};
    GameText_GetFrontEnd("storage_nospace", text, kBoxTextSize, 1);
    MessageBox_ShowYesNo(player, World(), text, "continue", StartMenu_StartUnsavedGame, menu, "cancel",
                         StartMenu_RestoreButtonBar, menu, nullptr, nullptr, 0);
    return true;
}

// 0x825A3100
int32_t StartMenu_OnOverwriteChoicePicked(void* data, int32_t button, int32_t index, Profile* player)
{
    auto* const menu = static_cast<StartMenu*>(data);
    if (button == 0)
    {
        menu->confirmOverwriteScene = kNoScene;
        if (index == 0)
            StartMenu_StartNewGameIfSpace(menu, player);
    }
    else if (button == 1)
    {
        menu->confirmOverwriteScene = kNoScene;
    }
    else
    {
        return 0;
    }
    if (menu->buttonBarScene != kNoScene)
        ButtonBar_SetShown(menu->buttonBarScene, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(menu->aButton, 1);
    return 1;
}

// 0x825A3190
int32_t StartMenu_GetOverwriteChoiceText(void*, int32_t index, Profile*, char16_t* out, int32_t capacity)
{
    GameText_GetButtonMenu(index ? "nodontcancelgame" : "yescancelgame", out, capacity, 1);
    return 1;
}

// 0x825A31E0. Into the game: straight to the game past the intro, else the intro first.
bool StartMenu_EnterGame(void*, Profile*)
{
    PlaySound(kSelectSound);
    g_returnsToFrontend = 1;
    const Profile* const player = g_session.players[0];
    if (TestFlag(player, kFlagIntroSkip) || TestFlag(player, kFlagIntroSeen))
        Level_LoadTimeOfDayScene(g_uiWorld);
    else
        Level_LeaveForScene(&g_startIntroLevelId, g_uiWorld, 0, nullptr);
    return true;
}

// 0x822663D0
void StartMenu_RegisterClasses()
{
    XuiClassInfo info{};
    void* handle = nullptr;
    info.name = u"StartMenu";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = StartMenu_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_startMenuClass = XuiFindClass(u"StartMenu");
    g_startMenuBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"StartMenu_ToolBarList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = StartMenu_ToolBarList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_startMenuToolBarListClass = XuiFindClass(u"StartMenu_ToolBarList");
    g_startMenuToolBarListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"StartMenu_SinglePlayer";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = StartMenu_SinglePlayer_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_singlePlayerListClass = XuiFindClass(u"StartMenu_SinglePlayer");
    g_singlePlayerListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"StartMenu_MultiPlayer";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = StartMenu_MultiPlayer_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_multiplayerListClass = XuiFindClass(u"StartMenu_MultiPlayer");
    g_multiplayerListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"StartMenu_PhotosAndVideos_c";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = StartMenu_PhotosAndVideos_c_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_startMenuPhotosListClass = XuiFindClass(u"StartMenu_PhotosAndVideos_c");
    g_startMenuPhotosListBaseClass = XuiFindClass(u"XuiList");
}

// 0x82285BA0. Offline, the first player gets the sign-in UI, then a "not connected" box if they come back
// without it; signed in, the others without multiplayer get it too.
void Multiplayer_RequireOnlineSignIn()
{
    Profile* const first = g_session.players[0];
    if (first->multiplayerPrivilege < 2)
    {
        if (g_session.onlineSignInShown)
        {
            // The Xbox passes 2048 as the capacity of its 260-character buffer.
            char16_t text[260] = {};
            GameText_GetFrontEnd("multiplayer_notconnected", text, static_cast<int32_t>(std::size(text)), 1);
            MessageBox_ShowOneButton(first, g_uiWorld, text, "ok", nullptr, nullptr);
            g_session.onlineSignInShown = 0;
        }
        else
        {
            XamSetGuestSigninOffered(1);
            XamShowSigninUI(4, 2);
            g_session.onlineSignInShown = 1;
        }
    }
    else if (first->multiplayerPrivilege < 3)
    {
        bool all = true;
        bool noStorage = false;
        for (int32_t i = 1; i < g_session.humanPlayerCount; ++i)
        {
            const Profile* const player = g_session.players[i];
            all = all && player->multiplayerPrivilege == 2;
            noStorage = noStorage || player->isSignedOut;
        }
        if (!all)
        {
            XamSetGuestSigninOffered(1);
            if (noStorage)
                XamShowSigninUI(4, 2);
            else
                XamShowSigninUI(1, 0x400000);
        }
    }
}

// 0x824470C8. The camera cutscene is done when it's over and no dialog holds it, or when something holds it.
bool StartMenu_IsHouseCameraDone(const EntitySceneControlBanjoXHouseInterior* house)
{
    const Cutscene* const cutscene = house->world->cutscenePlayer->current;
    if (cutscene && !cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length))
        return true;
    // The Xbox reads the hold count with no cutscene playing as well.
    return cutscene && cutscene->holdCount != 0;
}

// 0x82447130. Stops the house's sounds, then plays the attachment's picked or unpicked anim.
void EntitySceneControlBanjoXHouseInterior_PlayAttachmentAnim(EntitySceneControlBanjoXHouseInterior* house, int32_t index, int32_t on,
                                                              int32_t blend)
{
    if (!house->animPlayers[index])
        return;
    if (house->house->world)
    {
        for (EntitySound& sound : house->house->soundSlots)
            AudioEmitter_Release(&sound.handle, true, 0);
    }
    const AssetId& id = on ? house->pickAnims[index] : house->leaveAnims[index];
    if (id)
    {
        AnimRef ref;
        AnimRef_Init(&ref, &id);
        house->currentAnims[index] = Animation_Create(&ref, 0.0f, 1.0f, 0);
        if (house->currentAnims[index])
            AnimPlayer_Play(house->animPlayers[index], house->currentAnims[index], blend ? 0.4f : 0.0f, 0x12);
    }
    house->showsPicked[index] = on;
}

// 0x826ADB40
bool MultiplayerSession_HasPartyUserInGame(const MultiplayerSession* party)
{
    const XboxParty& users = PartyUsers(party);
    for (uint32_t i = 0; i < users.userCount; ++i)
    {
        if (InGameSession(users.users[i]))
            return true;
    }
    return false;
}

// 0x826ADBD0. Once, the first party user in a session of this title becomes the session to join.
void MultiplayerSession_RequestJoinToPartyUser(MultiplayerSession* party, int32_t pad)
{
    if (party->isJoinPending)
        return;
    const XboxParty& users = PartyUsers(party);
    for (uint32_t i = 0; i < users.userCount; ++i)
    {
        if (!InGameSession(users.users[i]))
            continue;
        party->isJoinPending = 1;
        static_assert(sizeof(party->joinSession) == sizeof(XboxPartyUser::sessionInfo));
        std::memcpy(&party->joinSession, users.users[i].sessionInfo, sizeof(party->joinSession));
        party->joinUser = pad;
        party->forcesJoin = 1;
        return;
    }
}

// 0x825A3300. Loads the logo for the language, English when there's none.
StartScreen::StartScreen() : UIScene(79)
{
    char name[256];
    String_Printf(name, sizeof(name), "startscreenlogo_%s", g_languageName);
    AssetId id = 0;
    if (!NamedAssets_Find(name, &id))
        NamedAssets_Find("startscreenlogo_english", &id);
    logoAsset = Asset_Get(&id, 0);
    XuiTextureCache_AddTextureRecord(static_cast<const TextureRecord*>(logoAsset), u"tex://logoTexture", &logoTexture, 0);
    skipsDisabledControls = 1;
    Session_OnHostLeft();
    g_startScreen = this;
}

// 0x825A33E0
StartScreen::~StartScreen()
{
    g_startScreen = nullptr;
}

// 0x825A3280
int32_t StartScreen_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const screen = new StartScreen();
    if (!screen)
        return static_cast<int32_t>(0x8007000Eu);
    screen->object = object;
    *instance = screen;
    return 0;
}

// 0x825A3448
void StartScreen::OnDestroy()
{
    XuiTextureCache_Release(logoTexture, 1);
    Asset_Release(logoAsset);
}

// 0x825A3488. Fills its texts and centres "press start" with its icon on the screen; US English adds the online
// notice.
int32_t StartScreen::OnInit(const void*)
{
    constexpr uint32_t kLocaleUnitedStates = 36; // by the XDK's numbering
    constexpr uint32_t kLastEnglishLanguage = 1;
    constexpr float kScreenCentre = 640.0f;
    XuiElementGetChildById(object, u"logo", &logo);
    XuiElementGetChildById(object, u"aButtonIcon", &aButtonIcon);
    XuiElementGetChildById(object, u"aButtonText", &aButtonText);
    XuiElementGetChildById(object, u"copyrightText", &copyrightText);
    XuiElementGetChildById(object, u"developedByRareText", &developedByRareText);
    XuiElementGetChildById(object, u"onlineWarningText", &onlineWarningText);
    XuiImageElement_SetImagePath(logo, u"tex://logoTexture");

    char16_t text[kTextSize];
    GameText_GetFrontEnd("startscreen_copyrightnotice", text, kTextSize, 1);
    XuiTextElement_SetText(copyrightText, text);
    GameText_GetFrontEnd("startscreen_developedbyrare", text, kTextSize, 1);
    XuiTextElement_SetText(developedByRareText, text);
    GameText_GetFrontEnd("startscreen_start", text, kTextSize, 1);
    XuiTextElement_SetText(aButtonText, text);

    float rect[4] = {};
    XuiTextElement_MeasureText(aButtonText, text, rect);
    float width = 0.0f;
    float height = 0.0f;
    XuiSend_XM_GET_BOUNDS(aButtonIcon, &width, &height);
    Vec4 icon{};
    Vec4 label{};
    XuiElementGetPosition(aButtonIcon, &icon);
    XuiElementGetPosition(aButtonText, &label);
    const float gap = label.x - icon.x;
    icon.x = kScreenCentre - ((rect[2] - rect[0]) + gap) * 0.5f;
    label.x = icon.x + gap;
    XuiElement_SetPositionFromHandle(aButtonText, &label);
    XuiElement_SetPositionFromHandle(aButtonIcon, &icon);

    if (platform::GetLocale() == kLocaleUnitedStates && static_cast<uint32_t>(g_languageIndex) <= kLastEnglishLanguage)
    {
        GameText_GetFrontEnd("onlinenotice", text, kTextSize, 1);
        XuiTextElement_SetText(onlineWarningText, text);
        XuiElementSetShow(onlineWarningText, 1);
    }
    return 1;
}

// 0x82272588. Finds the timeline's named frames once, then tells the helper the frame last reached.
void StartScreen::Update(float)
{
    if (!hasNamedFrames)
    {
        hasNamedFrames = 1;
        for (int32_t i = 0; i < static_cast<int32_t>(std::size(kFrames)); ++i)
        {
            if (XuiElementFindNamedFrame(object, kFrames[i], &namedFrames[i]) < 0)
            {
                hasNamedFrames = 0;
                break;
            }
        }
    }
    if (!hasNamedFrames)
        return;
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(object, &timeline) >= 0 && timeline->reachedFrame >= 0)
        StartScreen_OnFrameReached(this, timeline->namedFrames[timeline->reachedFrame].name);
}

// 0x821B10D0. States 0, 1 and 5 move on once the timeline reaches the frame they wait for.
void StartScreen_OnFrameReached(StartScreen* screen, const char16_t* frame)
{
    int32_t next;
    switch (screen->screenState)
    {
    case 0: next = 2; break;
    case 1: next = 4; break;
    case 5: next = 6; break;
    default: return;
    }
    if (WString_Compare(kFrames[screen->targetFrame], frame) == 0)
        screen->screenState = next;
}

// 0x825A36A0
int32_t EntitySceneControlBanjoXStartScreen_PlayTimeline(StartScreen* screen, int32_t start, int32_t end,
                                                         int32_t frame)
{
    if (!screen->hasNamedFrames)
        return 0;
    XuiElementPlayTimeline(screen->object, screen->namedFrames[start], screen->namedFrames[start], screen->namedFrames[end], 0, 0);
    screen->targetFrame = frame;
    return 1;
}
