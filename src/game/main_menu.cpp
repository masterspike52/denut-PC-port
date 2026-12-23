#include "game/main_menu.h"

#include <memory>
#include <string>

#include "core/io/file_streamer.h"
#include "game/challenge_select.h"
#include "game/component_selection.h"
#include "game/coop_results.h"
#include "game/during_challenge.h"
#include "game/game_hooks.h"
#include "game/game_information.h"
#include "game/leaderboard.h"
#include "game/level_load.h"
#include "game/loading_screen.h"
#include "game/loading_tips.h"
#include "game/mp_game_info.h"
#include "game/mp_loading.h"
#include "game/mp_match_starting.h"
#include "game/mp_pause.h"
#include "game/mp_postgame_results.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/pause.h"
#include "game/photos.h"
#include "game/profiles.h"
#include "game/progress_box.h"
#include "game/replays.h"
#include "game/session.h"
#include "game/settings_menus.h"
#include "game/start_menu.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kMainMenuScene = 76;
constexpr int32_t kMultiplayerScene = 83;
constexpr const char* kKeySection = "mainmenu";                       // off_82D8C018[0]
constexpr const char* kMultiplayerKeySection = "mainmenumultiplayer"; // off_82D8C01C[0]
constexpr int32_t kPrivilegeGranted = 2;
constexpr int32_t kBarSelectBack = 64; // the bar Common_util_825553C8 opens with select and back
constexpr int32_t kKeySize = 64;
constexpr int32_t kTextSize = 2048;
constexpr int32_t kSelectSound = 0; // frontend sound 0
constexpr uint8_t kSharedSlot = 255;
constexpr uint32_t kFlagIntroSeen = 426;   // set 0: with 1804, a new game skips "start_intro"
constexpr uint32_t kFlagIntroSkip = 1804;

bool TestFlag(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

// The "<section>_<text>" key, narrowed and cut to 63 characters as the Xbox's 64-byte printf does.
std::string Key(const char* section, const char16_t* text)
{
    std::string key = std::string(section) + "_";
    for (const char16_t* c = text; *c; ++c)
        key += static_cast<char>(*c);
    if (key.size() > kKeySize - 1)
        key.resize(kKeySize - 1);
    return key;
}

void CaptionControl(MainMenu* menu, void* control, char16_t* text)
{
    text[0] = 0;
    LocTextReader_Get(&menu->frontendText, Key(kKeySection, XuiSend_XM_CONTROL_GET_TEXT(control)).c_str(), text, kTextSize,
                      1);
    XuiControlSetText_Inline(control, text);
}
} // namespace

// 0x82566078
int32_t MainMenu_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MainMenu();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82566180
MainMenu::MainMenu() : UIScene(kMainMenuScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&frontendText, &id, "frontend");
    skipsDisabledControls = 1;
}

// 0x82566238 is the deleting form: clears hasStartedInvite, then UIScene's destructor and Mem_Free.
MainMenu::~MainMenu()
{
    hasStartedInvite = 0;
}

// The vtable holds SharedVf1_825660F8 itself here.
int32_t MainMenu::ProcessMessage(XuiMessage* message)
{
    return SharedVf1_825660F8(this, message);
}

// 0x825662D8. Captions the menu, then forgets the players a previous session released.
int32_t MainMenu::OnInit(const void*)
{
    XuiElementGetChildById(object, u"yButton", &yButton);
    XuiElementGetChildById(object, u"rightShoulderButton", &rightShoulderButton);
    XuiElementGetChildById(object, u"garageButton", &garageButton);
    XuiElementGetChildById(object, u"newGameButton", &newGameButton);
    XuiElementGetChildById(object, u"resumeGameButton", &resumeGameButton);
    XuiElementGetChildById(object, u"multiplayerButton", &multiplayerButton);
    XuiElementGetChildById(object, u"demoLevelButton", &demoLevelButton);
    XuiElementGetChildById(object, u"demoMessingButton", &demoMessingButton);
    XuiElementGetChildById(object, u"mainMenuTitleText", &titleText);
    XuiElementGetChildById(object, u"unlockAllCheckbox", &unlockAllCheckbox);
    XuiElementGetChildById(object, u"autoProgressionCheckbox", &autoProgressionCheckbox);
    UsesStr_mainmenu(this);
    for (Profile*& player : g_session.releasedPlayers)
        player = nullptr;
    g_session.retiredPlayerIndices.clear();
    return 1;
}

// 0x82566298
void MainMenu::vf5()
{
    if (frontendText.data)
    {
        Asset_Release(frontendText.data);
        frontendText.data = nullptr;
    }
}

// 0x82566410. Enables the resume button once, for a first player with a save, and starts the multiplayer
// frontend for an invite once the party has someone to play it.
void MainMenu::vf6(float)
{
    if (!hasCheckedForSave)
    {
        const bool hasSave = g_session.hasFirstPlayer && Player_HasSaveOnStorage(g_session.players[0]);
        XuiSend_XM_CONTROL_SET_ENABLE(resumeGameButton, hasSave);
        if (hasSave)
            j_XuiElementSetUserFocus(resumeGameButton, userIndex);
        hasCheckedForSave = 1;
    }

    MultiplayerSession* const party = g_partyParty;
    if (!party->isJoinPending || transitionState || hasStartedInvite || Live_HasPendingInvite())
        return;
    Profile* const player =
        party->joinUser == kSharedSlot ? g_session.players[0] : Profile_FindLocal(party->joinUser);
    if (player)
        Session_util(player);
    if (player && g_session.hasFirstPlayer)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        AssetId id;
        NamedAssets_Find("multiplayer_frontend", &id);
        Common_util_82548110(&id, g_uiWorld, 0, nullptr);
        hasStartedInvite = 1;
    }
    else
    {
        Class8214D970_util_826ABB00(party);
    }
}

// 0x82566538
int32_t MainMenu::vf12(void* source, int32_t, uint8_t user)
{
    if (isMultiplayerStarting)
        return 1;
    if (!XuiControl_HasUnfocusedInput(source))
        Common_util_82286B88(user);
    if (!g_session.hasFirstPlayer)
        return 0;

    AssetId id;
    if (source == garageButton)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        NamedAssets_Find("garage", &id);
        Common_util_82548110(&id, g_uiWorld, 0, nullptr);
    }
    else if (source == newGameButton)
    {
        Profile* const player = g_session.players[0];
        Class8214D970_util_824E8B88(player);
        player->canSave = 1;
        Player_SaveGame(player);
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        g_returnsToFrontend = 1;
        const Profile* const first = g_session.players[0];
        if (!TestFlag(first, kFlagIntroSkip) && !TestFlag(first, kFlagIntroSeen))
            Common_util_82548110(&g_startIntroLevelId, g_uiWorld, 0, nullptr);
        else
            Class82158240_util_82548080(g_uiWorld);
    }
    else if (source == resumeGameButton)
    {
        Profile* const player = g_session.players[0];
        if (!Player_LoadSaveSync(player))
        {
            MessageBox_ShowOneButton(g_session.players[0], reinterpret_cast<void*>(ownerWorld), g_saveLoadFailedText, "ok",
                                     nullptr, nullptr);
            return 1;
        }
        player->canSave = 1;
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        Class82158240_util_82548080(g_uiWorld);
    }
    else if (source == multiplayerButton)
    {
        const Profile* const player = g_session.players[0];
        if (player && player->isLocal && !player->isAI)
            App_OpenScene(g_app, kMultiplayerScene, &isMultiplayerStarting, user,
                          reinterpret_cast<uintptr_t>(g_uiWorld), 0, 0, 0, 0);
        else
            XamShowSigninUI(1, 0);
    }
    else if (source == demoLevelButton || source == demoMessingButton)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
        NamedAssets_Find(source == demoLevelButton ? "demo_level" : "nuttyacresdemo_level", &id);
        Common_util_82548110(&id, g_uiWorld, 1, nullptr);
    }
    else if (source != yButton && source == rightShoulderButton)
    {
        Common_util_82547E40();
    }
    return 1;
}

// The vtable holds UIScene_UnregisterFocus_thunk itself here.
void MainMenu::vf19(uintptr_t world)
{
    UIScene_UnregisterFocus_thunk(this, world);
}

// 0x825667F0
void UsesStr_mainmenu(MainMenu* menu)
{
    auto text = std::make_unique<char16_t[]>(kTextSize);
    LocTextReader_Get(&menu->frontendText, Key(kKeySection, Common_util_82A257D0(menu->titleText)).c_str(), text.get(),
                      kTextSize, 1);
    Common_util_82A25780(menu->titleText, text.get());
    CaptionControl(menu, menu->garageButton, text.get());
    CaptionControl(menu, menu->newGameButton, text.get());
    CaptionControl(menu, menu->multiplayerButton, text.get());
    CaptionControl(menu, menu->resumeGameButton, text.get());
    CaptionControl(menu, menu->demoLevelButton, text.get());
    CaptionControl(menu, menu->demoMessingButton, text.get());
    CaptionControl(menu, menu->autoProgressionCheckbox, text.get());
    CaptionControl(menu, menu->unlockAllCheckbox, text.get());
}

// 0x82566AB8
int32_t MainMenuMultiPlayer_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MainMenuMultiPlayer_c();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

MainMenuMultiPlayer_c::MainMenuMultiPlayer_c() : UIScene(kMultiplayerScene)
{
    AssetId id = 0;
    NamedAssets_Find("frontend_loctext", &id);
    LocTextReader_Open(&frontendText, &id, "frontend");
    skipsDisabledControls = 1;
}

// 0x82566B80 is the deleting form: UIScene's destructor and Mem_Free.
MainMenuMultiPlayer_c::~MainMenuMultiPlayer_c() = default;

// The vtable holds SharedVf1_825660F8 itself here.
int32_t MainMenuMultiPlayer_c::ProcessMessage(XuiMessage* message)
{
    return SharedVf1_825660F8(this, message);
}

// 0x82566C48. Opens a select and back bar and captions the two choices.
int32_t MainMenuMultiPlayer_c::OnInit(const void* data)
{
    XuiElementGetChildById(object, u"contestButton", &contestButton);
    XuiElementGetChildById(object, u"coopButton", &coopButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"bButton", &bButton);
    XuiElementGetChildById(object, u"networkTypeText", &networkTypeText);
    multiplayerStarting = static_cast<uint8_t*>(const_cast<void*>(data));
    Profile* const player = g_session.players[0];
    hasMultiplayerPrivilege = player->multiplayerPrivilege == kPrivilegeGranted;
    buttonBarScene = Common_util_825553C8(player, kBarSelectBack, 0);
    Class8214D060_util_82555490(buttonBarScene, "select");
    Class8214D060_util_82555500(buttonBarScene, "back");

    auto text = std::make_unique<char16_t[]>(kTextSize);
    for (void* const control : {contestButton, coopButton})
    {
        text[0] = 0;
        const std::string key = Key(kMultiplayerKeySection, XuiSend_XM_CONTROL_GET_TEXT(control));
        LocTextReader_Get(&frontendText, key.c_str(), text.get(), kTextSize, 1);
        XuiControlSetText_Inline(control, text.get());
    }
    return 1;
}

// 0x82566BD8
void MainMenuMultiPlayer_c::vf5()
{
    if (frontendText.data)
    {
        Asset_Release(frontendText.data);
        frontendText.data = nullptr;
    }
    if (buttonBarScene != 0xFFFFFFFFu)
    {
        const uint32_t bar = buttonBarScene;
        App_CloseScene(g_app, &bar, 1);
        buttonBarScene = 0xFFFFFFFFu;
    }
}

// 0x82566DE8. Closes once the first player is gone or signed out.
void MainMenuMultiPlayer_c::vf6(float)
{
    const Profile* const player = g_session.players[0];
    if (!g_session.hasFirstPlayer || !(player && player->isLocal && !player->isAI))
        Common_util_823B36D0(this);
}

// 0x82566E50. Contest and co-op head for the multiplayer frontend; B closes.
int32_t MainMenuMultiPlayer_c::vf12(void* source, int32_t, uint8_t)
{
    if (!g_session.hasFirstPlayer)
    {
        Common_util_823B36D0(this);
        return 0;
    }
    if (source == coopButton || source == contestButton)
    {
        UIManager_Get()->isCoop = source == coopButton;
        MainMenuMultiPlayer_StartMultiplayerFrontend(this);
    }
    else if (source != xButton && source == bButton)
    {
        Common_util_823B36D0(this);
    }
    return 1;
}

// The vtable holds UIScene_UnregisterFocus_thunk itself here.
void MainMenuMultiPlayer_c::vf19(uintptr_t world)
{
    UIScene_UnregisterFocus_thunk(this, world);
}

// 0x82566EF8
void UIScene_UnregisterFocus_thunk(UIScene* scene, uintptr_t world)
{
    if (world == scene->ownerWorld)
        scene->isReady = 0;
    UIScene_UnregisterFocus(scene);
}

// 0x82566F10
void MainMenuMultiPlayer_StartMultiplayerFrontend(MainMenuMultiPlayer_c* scene)
{
    if (!g_session.hasFirstPlayer)
        return;
    Profile* const player = g_session.players[0];
    UIManager_Get()->allowsLive = scene->hasMultiplayerPrivilege;
    Player_LoadSaveSync(player);
    player->canSave = 1;
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    AssetId id;
    NamedAssets_Find("multiplayer_frontend", &id);
    Common_util_82548110(&id, g_uiWorld, 0, nullptr);
    *scene->multiplayerStarting = 1;
    scene->childSceneId = 0xFFFFFFFFu;
    App_CloseScene(scene->app, &scene->sceneId, 1);
}

namespace
{
// Registers one XUI class, then keeps it and its base class.
void RegisterXuiClass(const char16_t* name, const char16_t* base, int32_t (*create)(void* object, void** instance),
                      int32_t (*destroy)(void* instance), void*& nameClass, void*& baseClass)
{
    XuiClassInfo info{};
    info.name = name;
    info.baseName = base;
    info.objectProc = XuiCpp_ObjectProc;
    info.create = create;
    info.destroy = destroy;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    nameClass = XuiFindClass(name);
    baseClass = XuiFindClass(base);
}

void RegisterScene(const char16_t* name, int32_t (*create)(void* object, void** instance), void*& nameClass,
                   void*& baseClass)
{
    RegisterXuiClass(name, u"XuiScene", create, XuiCppScene_DestroyInstance, nameClass, baseClass);
}

void RegisterList(const char16_t* name, int32_t (*create)(void* object, void** instance), void*& nameClass,
                  void*& baseClass)
{
    RegisterXuiClass(name, u"XuiList", create, XuiCppList_DestroyInstance, nameClass, baseClass);
}
} // namespace

void* g_mainMenuSceneClass;           // 0x82E102FC
void* g_mainMenuSceneBaseClass;       // 0x82E102F8
void* g_mainMenuMultiplayerClass;     // 0x82E10304
void* g_mainMenuMultiplayerBaseClass; // 0x82E10300
void* g_multiplayerPauseClass;        // 0x82E10424
void* g_multiplayerPauseBaseClass;    // 0x82E10420
void* g_duringChallengeClass;         // 0x82E1031C
void* g_duringChallengeBaseClass;     // 0x82E10318
void* g_postGameResultsClass;         // 0x82E1042C
void* g_postGameResultsBaseClass;     // 0x82E10428
void* g_multiplayerLoadingClass;      // 0x82E10324
void* g_multiplayerLoadingBaseClass;  // 0x82E10320
void* g_matchStartingClass;           // 0x82E1032C
void* g_matchStartingBaseClass;       // 0x82E10328
void* g_startScreenClass;             // 0x82E105A0
void* g_startScreenBaseClass;         // 0x82E1059C

// 0x8255D240. The Xbox returns the last XuiScene class found; whether it was found is what's kept here.
int32_t MainMenu_RegisterClasses()
{
    RegisterScene(u"MainMenu", MainMenu_CreateInstance, g_mainMenuSceneClass, g_mainMenuSceneBaseClass);
    RegisterScene(u"MainMenuMultiPlayer_c", MainMenuMultiPlayer_c_CreateInstance, g_mainMenuMultiplayerClass, g_mainMenuMultiplayerBaseClass);
    Pause_RegisterClasses();
    ChallengeSelect_RegisterClasses();
    ComponentSelection_RegisterClasses();
    RegisterScene(u"MultiPlayerPause", MultiPlayerPause_CreateInstance, g_multiplayerPauseClass, g_multiplayerPauseBaseClass);
    RegisterScene(u"MultiPlayerDuringChallenge", MultiPlayerDuringChallenge_CreateInstance, g_duringChallengeClass,
                  g_duringChallengeBaseClass);
    MultiPlayerMenu_RegisterClasses();
    RegisterScene(u"MultiPlayerPostGameResults", MultiPlayerPostGameResults_CreateInstance, g_postGameResultsClass,
                  g_postGameResultsBaseClass);
    RegisterScene(u"FakePauseScreen", FakePauseScreen_CreateInstance, g_fakePauseScreenClass, g_fakePauseScreenBaseClass);
    Photos_RegisterClasses();
    Replays_RegisterClasses();
    StartMenu_RegisterClasses();
    RegisterScene(u"MultiPlayerLoading_c", MultiPlayerLoading_c_CreateInstance, g_multiplayerLoadingClass, g_multiplayerLoadingBaseClass);
    MultiPlayerMenu_GameInfo_c_RegisterClasses();
    RegisterScene(u"MultiPlayerMenu_MatchStarting_c", MultiPlayerMenu_MatchStarting_c_CreateInstance, g_matchStartingClass,
                  g_matchStartingBaseClass);
    MultiPlayerResults_RegisterClasses();
    RegisterScene(u"StartScreen", StartScreen_CreateInstance, g_startScreenClass, g_startScreenBaseClass);
    RegisterScene(u"LoadingTips", LoadingTips_CreateInstance, g_loadingTipsClass, g_loadingTipsBaseClass);
    MultiPlayerCoopResults_RegisterClasses();
    RegisterScene(u"AudioSettings", AudioSettings_CreateInstance, g_audioSettingsClass, g_audioSettingsBaseClass);
    RegisterList(u"ControlSettings", ControlSettings_CreateInstance, g_controlSettingsClass, g_controlSettingsBaseClass);
    RegisterScene(u"DisplaySettings", DisplaySettings_CreateInstance, g_displaySettingsClass, g_displaySettingsBaseClass);
    GameInformation_RegisterClasses();
    RegisterList(u"WorldToolBar", WorldToolBar_CreateInstance, g_worldToolBarClass, g_worldToolBarBaseClass);
    LeaderboardSelectionList_RegisterClasses();
    GameStatsList_RegisterClasses();
    RegisterScene(u"ProgressBox", ProgressBox_CreateInstance, g_progressBoxClass, g_progressBoxBaseClass);
    return g_progressBoxBaseClass != nullptr;
}
