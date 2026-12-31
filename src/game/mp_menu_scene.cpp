#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/audio_main.h"
#include "game/engine.h"
#include "game/entity_sight.h"
#include "game/game_hooks.h"
#include "game/game_mode.h"
#include "game/ingame_view.h"
#include "game/live_challenges.h"
#include "game/live_session.h"
#include "game/loading_screen.h"
#include "game/loading_tips.h"
#include "game/localization.h"
#include "game/mp_game_info.h"
#include "game/mp_loading.h"
#include "game/mp_menu.h"
#include "game/mp_menu_lists.h"
#include "game/mp_options.h"
#include "game/mp_prompts.h"
#include "game/mp_results.h"
#include "game/mp_series.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_party.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/speech_bubble.h"
#include "game/start_lobby.h"
#include "game/system_ui.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "game/xui_list.h"
#include "libraries/xui.h"

void* g_advancedOptionsMenuClass;
void* g_advancedOptionsMenuBaseClass;
void* g_challengeTypeMenuClass;
void* g_challengeTypeMenuBaseClass;
void* g_componentOptionsMenuClass;
void* g_componentOptionsMenuBaseClass;
void* g_friendsListClass;
void* g_friendsListBaseClass;
void* g_mainMenuClass;
void* g_mainMenuBaseClass;
void* g_matchListClass;
void* g_matchListBaseClass;
void* g_matchMakingOptionsMenuClass;
void* g_matchMakingOptionsMenuBaseClass;
void* g_matchTypeMenuClass;
void* g_matchTypeMenuBaseClass;
void* g_networkMenuClass;
void* g_networkMenuBaseClass;
void* g_partyListClass;
void* g_partyListBaseClass;
void* g_customSeriesOptionsMenuClass;
void* g_customSeriesOptionsMenuBaseClass;
void* g_customSeriesMenuClass;
void* g_customSeriesMenuBaseClass;
void* g_privateSeriesTypeMenuClass;
void* g_privateSeriesTypeMenuBaseClass;
void* g_seriesChallengeMenuClass;
void* g_seriesChallengeMenuBaseClass;
void* g_specificChallengeMenuClass;
void* g_specificChallengeMenuBaseClass;
void* g_teamPlayMenuClass;
void* g_teamPlayMenuBaseClass;
void* g_vehicleTypeMenuClass;
void* g_vehicleTypeMenuBaseClass;

namespace
{
constexpr int32_t kMenuScene = 93;
constexpr int32_t kGameInfoScene = 98;
constexpr int32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr int32_t kConnected = 5;
constexpr int32_t kLiveMode = 2;
constexpr int32_t kPrivilegeGranted = 2;
constexpr int32_t kLeaveReason = 35;
constexpr int32_t kLeavePartyReason = 42;
constexpr int32_t kTipMessage = 12;
constexpr int32_t kStartDisabledMessage = 45;
constexpr int32_t kCoopPlayersMessage = 46;
constexpr int32_t kRankedPlaylistMessage = 61;
constexpr uint32_t kButtonA = 0x1000;
constexpr uint32_t kButtonStart = 0x10;
constexpr uint32_t kKeyB = 0x5801;
constexpr uint32_t kKeyX = 0x5802;
constexpr uint32_t kKeyY = 0x5803;
constexpr uint32_t kKeyShoulder = 0x5804;
constexpr int32_t kStackIdle = 0;
constexpr int32_t kStackComingIn = 1;
constexpr int32_t kStackShown = 2;
constexpr int32_t kStackGoingOut = 3;
constexpr int32_t kNoFrame = kMultiPlayerMenuFrames;
constexpr int32_t kHidden = 3;
constexpr int32_t kSeriesType = 3;
constexpr int32_t kDlcPlaylist = 8;
constexpr uint32_t kTextSize = 256;
constexpr int32_t kKeySize = 64;
constexpr int32_t kCaptionSize = 2048;
constexpr const char* kMenuSection = "mpmenus"; // off_82D8C070[0]

// Sound cues of g_frontendSounds.
constexpr int32_t kBackSound = 0;
constexpr int32_t kPopSound = 1;
constexpr int32_t kFocusSound = 2;
constexpr int32_t kRefusedSound = 5;
constexpr int32_t kBoxSound = 6;

// The button bar's modes, MultiPlayerMenu_c::buttonBarMode.
constexpr int32_t kModeNone = 0;
constexpr int32_t kModeHidden = 1;
constexpr int32_t kModeBusy = 2;
constexpr int32_t kModeMainStart = 3;
constexpr int32_t kModeMenu = 4;
constexpr int32_t kModePartyList = 5;
constexpr int32_t kModeFriendsList = 6;
constexpr int32_t kModeLobby = 7;
constexpr int32_t kModeEntryInfo = 8;
constexpr int32_t kModeLoadSave = 9;

// The button bar's kinds, MultiPlayerMenu_c::buttonBarKind.
constexpr int32_t kBarClosed = 0;
constexpr int32_t kBarMenu = 2;

// off_82D8BC08: the menu's named frames, "DoNothing" then each group's six transition frames.
constexpr const char16_t* kFrames[kMultiPlayerMenuFrames] = {
    u"DoNothing",
    u"MainDisplayTransInStart", u"MainDisplayTransInEnd", u"MainDisplayTransInDone",
    u"MainDisplayTransOutStart", u"MainDisplayTransOutEnd", u"MainDisplayTransOutDone",
    u"MatchChoiceTransInStart", u"MatchChoiceTransInEnd", u"MatchChoiceTransInDone",
    u"MatchChoiceTransOutStart", u"MatchChoiceTransOutEnd", u"MatchChoiceTransOutDone",
    u"SeriesTypeTransInStart", u"SeriesTypeTransInEnd", u"SeriesTypeTransInDone",
    u"SeriesTypeTransOutStart", u"SeriesTypeTransOutEnd", u"SeriesTypeTransOutDone",
    u"SpecificChallengeTransInStart", u"SpecificChallengeTransInEnd", u"SpecificChallengeTransInDone",
    u"SpecificChallengeTransOutStart", u"SpecificChallengeTransOutEnd", u"SpecificChallengeTransOutDone",
    u"PlaylistTransInStart", u"PlaylistTransInEnd", u"PlaylistTransInDone",
    u"PlaylistTransOutStart", u"PlaylistTransOutEnd", u"PlaylistTransOutDone",
    u"PrivateMatchRulesTransInStart", u"PrivateMatchRulesTransInEnd", u"PrivateMatchRulesTransInDone",
    u"PrivateMatchRulesTransOutStart", u"PrivateMatchRulesTransOutEnd", u"PrivateMatchRulesTransOutDone",
    u"CustomSeriesTransInStart", u"CustomSeriesTransInEnd", u"CustomSeriesTransInDone",
    u"CustomSeriesTransOutStart", u"CustomSeriesTransOutEnd", u"CustomSeriesTransOutDone",
    u"CustomSeriesSpecificChallengeTransInStart", u"CustomSeriesSpecificChallengeTransInEnd",
    u"CustomSeriesSpecificChallengeTransInDone", u"CustomSeriesSpecificChallengeTransOutStart",
    u"CustomSeriesSpecificChallengeTransOutEnd", u"CustomSeriesSpecificChallengeTransOutDone",
    u"StartLobbyTransInStart", u"StartLobbyTransInEnd", u"StartLobbyTransInDone",
    u"StartLobbyTransOutStart", u"StartLobbyTransOutEnd", u"StartLobbyTransOutDone"};
constexpr int32_t kLobbyInStart = 49;
constexpr int32_t kLobbyInEnd = 50;
constexpr int32_t kLobbyInDone = 51;
constexpr int32_t kLobbyOutStart = 52;
constexpr int32_t kLobbyOutEnd = 53;
constexpr int32_t kLobbyOutDone = 54;

// The transitions a pop plays: the match rules' and the custom series' groups going out.
constexpr int32_t kRulesOut[3] = {34, 35, 36};
constexpr int32_t kSeriesOut[3] = {40, 41, 42};

// The lobby's own states, MultiPlayerMenu_c::lobbyState.
constexpr int32_t kLobbyComingIn = 0;
constexpr int32_t kLobbyShown = 1;
constexpr int32_t kLobbyGoingOut = 2;
constexpr int32_t kLobbyHidden = 3;

// off_82D8BB88: the busy screen's named frames.
constexpr const char16_t* kBusyFrames[9] = {
    u"DoNothing", u"BusyScreenTransInStart", u"BusyScreenTransInEnd", u"BusyScreenTransInDone",
    u"BusyScreenLoopStart", u"BusyScreenLoopEnd", u"BusyScreenTransOutStart", u"BusyScreenTransOutEnd",
    u"BusyScreenTransOutDone"};
constexpr int32_t kBusyInStart = 1;
constexpr int32_t kBusyInEnd = 2;
constexpr int32_t kBusyInDone = 3;
constexpr int32_t kBusyLoopStart = 4;
constexpr int32_t kBusyLoopEnd = 5;
constexpr int32_t kBusyOutStart = 6;
constexpr int32_t kBusyOutEnd = 7;
constexpr int32_t kBusyOutDone = 8;

// off_82D8B884: the tips box's named frames.
constexpr const char16_t* kTipsFrames[7] = {
    u"DoNothing", u"TipsBoxTransInStart", u"TipsBoxTransInEnd", u"TipsBoxTransInDone",
    u"TipsBoxTransOutStart", u"TipsBoxTransOutEnd", u"TipsBoxTransOutDone"};
constexpr int32_t kTipsInStart = 1;
constexpr int32_t kTipsInEnd = 2;
constexpr int32_t kTipsInDone = 3;
constexpr int32_t kTipsOutStart = 4;
constexpr int32_t kTipsOutEnd = 5;
constexpr int32_t kTipsOutDone = 6;

// The states the busy screen and the tips box share.
constexpr int32_t kBoxComingIn = 0;
constexpr int32_t kBoxShown = 1;
constexpr int32_t kBoxGoingOut = 2;
constexpr int32_t kBoxHidden = 3;

// g_menuIcons: the icons the menu holds while it lives, by name, with the asset loaded.
struct MenuIcon
{
    const char* name;
    void* asset;
};
MenuIcon g_menuIcons[] = { // 0x82D8BD08
    {"multiplayer_voiceicon", nullptr},
    {"multiplayer_voicespeakingicon", nullptr},
    {"multiplayer_muteicon", nullptr},
    {"multiplayer_trueskillicon", nullptr},
    {"multiplayer_finishedicon", nullptr},
    {"multiplayer_quiticon", nullptr},
    {"multiplayer_positionchangenoneicon", nullptr},
    {"multiplayer_positionchangeriseicon", nullptr},
    {"multiplayer_positionchangefallicon", nullptr},
    {"multiplayer_teamzeroteamscoreicon", nullptr},
    {"multiplayer_teamoneteamscoreicon", nullptr},
};

bool IsHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

uint32_t Pressed(uint8_t user)
{
    const ControllerPad* pad = g_controllerPads[user];
    return pad->padState.samples[pad->padState.latestIndex].pressed;
}

Profile* MenuPlayer(const MultiPlayerMenu_c* menu)
{
    return menu->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(menu->userIndex);
}

MultiPlayerMenuStackEntry& Top(MultiPlayerMenu_c* menu)
{
    return menu->menus[menu->menuCount - 1];
}

bool BusyWanted(const BusyScreen* busy)
{
    return busy && (busy->isWanted || busy->state != kBoxHidden);
}

// The first world slot in use, or null.
GameWorld* FirstWorld()
{
    for (WorldSlot& slot : g_worldSlots)
    {
        if (!slot.sceneId)
            return slot.world;
    }
    return nullptr;
}

void QueueMessage(int32_t id, const std::string& text)
{
    UIMessage message;
    message.id = id;
    message.suffix = text;
    UI_QueueMessage(UIManager_Get(), std::move(message));
}

// Inlined wherever a list class is looked up: the class, and XuiList with it, on first use.
template <typename T>
T* ListFromHandle(void* object, void*& classGlobal, void*& baseGlobal, const char16_t* name)
{
    if (!classGlobal)
    {
        classGlobal = XuiFindClass(name);
        baseGlobal = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return static_cast<T*>(instance);
}

// As _wcsupr_s in the C locale, done only for the first two languages.
void UppercaseIfLatin(char16_t* text)
{
    if (static_cast<uint32_t>(g_languageIndex) >= 2)
        return;
    for (uint32_t i = 0; i < kTextSize && text[i]; ++i)
    {
        if (text[i] >= u'a' && text[i] <= u'z')
            text[i] = static_cast<char16_t>(text[i] - (u'a' - u'A'));
    }
}

// Inlined into OnInit and Update: the network and multiplayer type captions.
void SetCaptions(MultiPlayerMenu_c* menu)
{
    const char16_t* network = g_partyParty->mode == kLiveMode ? u"Live" : u"SystemLink";
    XuiTextElement_SetText(menu->networkCaption, MultiPlayerMenu_c_GetMenuText(menu, network, 0));
    const char16_t* type = UIManager_Get()->isCoop ? u"coop" : u"contest";
    XuiTextElement_SetText(menu->multiplayerTypeText, MultiPlayerMenu_c_GetMenuText(menu, type, 1));
}

// Inlined into the destructor and OnDestroy: both parties leave and the prompts run till they have.
void LeaveParties()
{
    MultiplayerSession* const party = g_partyParty;
    MultiplayerSession* const game = g_slaveParty;
    MultiplayerSession_RequestLeave(party, kLeaveReason);
    MultiplayerSession_RequestLeave(game, kLeaveReason);
    while (party->state || game->state)
        MultiplayerPrompts_Update();
    if (party->mode)
        MultiplayerSession_LeaveMode(party);
    if (game->mode)
        MultiplayerSession_LeaveMode(game);
}

// Inlined into OnInit and OnDestroy: the menu holds the frontend's multiplayer flag while it lives.
void ReleaseFrontendHold()
{
    if (g_partyBlocksPause)
    {
        g_partyBlocksPause = 0;
        --g_pauseBlockCount;
    }
}

// Inlined into the menu's Update and its boxes' own: finds the named frames once, then hands the frame reached on.
template <typename Handler>
void FollowTimeline(void* element, int32_t& found, int32_t* frames, const char16_t* const* names, size_t count,
                    Handler handler)
{
    if (!found)
    {
        found = 1;
        for (size_t i = 0; i < count; ++i)
        {
            const int32_t result = XuiElementFindNamedFrame(element, names[i], &frames[i]);
            if (result < 0 || (result == 0 && frames[i] == -1))
            {
                found = 0;
                break;
            }
        }
    }
    if (!found)
        return;
    XuiTimeline* timeline = nullptr;
    if (XuiElementGetTimeline(element, &timeline) >= 0 && timeline->reachedFrame >= 0)
        handler(timeline->namedFrames[timeline->reachedFrame].name);
}
} // namespace

// 0x8256AD40
MultiPlayerMenu_c::MultiPlayerMenu_c() : UIScene(kMenuScene)
{
    AssetId id = 0;
    NamedAssets_Find("mpfrontend_loctext", &id);
    LocTextReader_Open(&texts, &id, "frontend");
    skipsDisabledControls = 1;
    UIManager* const manager = UIManager_Get();
    const uint8_t flags = g_session.players[0]->flags->data[180];
    welcomeDone = ((flags >> (manager->isCoop ? 6 : 5)) & 1) != 0;
    UIManager_Get()->menu = this;
    MultiplayerOptions_Get()->menu = this;
    for (MenuIcon& icon : g_menuIcons)
    {
        NamedAssets_Find(icon.name, &id);
        icon.asset = Asset_Get(&id, 0);
    }
}

// 0x8256B030
// 0x8256AFE0 is its deleting form.
MultiPlayerMenu_c::~MultiPlayerMenu_c()
{
    LeaveParties();
    delete busyScreen;
    delete tipsBox;
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
    UIManager_UpdateCarpark(UIManager_Get());
    UIManager_Get()->menu = nullptr;
    MultiplayerOptions_Get()->menu = nullptr;
    for (MenuIcon& icon : g_menuIcons)
    {
        Asset_Release(icon.asset);
        icon.asset = nullptr;
    }
}

// 0x8256A308
int32_t MultiPlayerMenu_c_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerMenu_c();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82587F90, shared with MultiPlayerResults. A focus move plays the focus sound and goes no further.
int32_t MultiPlayerMenu_c::ProcessMessage(XuiMessage* message)
{
    if (message->id != kMessageNotify ||
        static_cast<const XuiNotifyData*>(message->payload)->kind != kNotifyFocusMoved)
        return UIScene::ProcessMessage(message);
    Audio_PlayCueFromTable(g_frontendSounds, kFocusSound);
    message->isHandled = 0;
    return 0;
}

// 0x8256B150
int32_t MultiPlayerMenu_c::OnInit(const void*)
{
    void* mainMenu = nullptr;
    void* buttons = nullptr;
    void* startLobby = nullptr;
    void* matchRules = nullptr;
    void* partyAndFriends = nullptr;
    void* loadSave = nullptr;
    XuiElementGetChildById(object, u"networkMenuList", &networkMenuList);
    XuiElementGetChildById(object, u"matchTypeMenuList", &matchTypeMenuList);
    XuiElementGetChildById(object, u"privateSeriesTypeMenuList", &seriesTypeMenuList);
    XuiElementGetChildById(object, u"matchMakingOptionMenuList", &matchmakingMenuList);
    XuiElementGetChildById(object, u"specificChallengeMenuList", &challengeMenuList);
    XuiElementGetChildById(object, u"privateCustomSeriesMenuList", &customSeriesMenuList);
    XuiElementGetChildById(object, u"privateCustomSeriesOptionsMenuList", &customSeriesOptionsList);
    XuiElementGetChildById(object, u"privateCustomSeriesChallengeMenuList", &seriesChallengeMenuList);
    XuiElementGetChildById(object, u"subMenuCaption", &subMenuCaption);
    XuiElementGetChildById(object, u"busyScreen", &busyScreenElement);
    XuiElementGetChildById(object, u"tipsBox", &tipsBoxElement);
    XuiElementGetChildById(object, u"gameEntryInfoGroup", &entryInfoGroup);
    XuiElementGetChildById(object, u"mainMenuGroup", &mainMenu);
    XuiElementGetChildById(object, u"buttonGroup", &buttons);
    XuiElementGetChildById(object, u"startLobby", &startLobby);
    XuiElementGetChildById(object, u"extraButtonInfoGroup", &extraButtonInfoGroup);
    XuiElementGetChildById(object, u"matchRulesGroup", &matchRules);
    XuiElementGetChildById(object, u"partyAndFriendsGroup", &partyAndFriends);
    XuiElementGetChildById(object, u"customSeriesLoadSaveGroup", &loadSave);
    XuiElementGetChildById(mainMenu, u"mainMenuList", &mainMenuList);
    XuiElementGetChildById(mainMenu, u"networkCaption", &networkCaption);
    XuiElementGetChildById(mainMenu, u"multiplayerType", &multiplayerTypeText);
    XuiElementGetChildById(mainMenu, u"mainMenuBackdropHighlight", &mainMenuHighlight);
    XuiElementGetChildById(startLobby, u"startLobbyList", &startLobbyList);
    XuiElementGetChildById(matchRules, u"teamPlayMenuList", &teamPlayMenuList);
    XuiElementGetChildById(matchRules, u"vehicleTypeMenuList", &vehicleTypeMenuList);
    XuiElementGetChildById(matchRules, u"componentOptionsMenuList", &componentMenuList);
    XuiElementGetChildById(matchRules, u"teamPlayChoiceCaption", &teamPlayCaption);
    XuiElementGetChildById(matchRules, u"vehicleChoiceCaption", &vehicleCaption);
    XuiElementGetChildById(matchRules, u"componentOptionsCaption", &componentCaption);
    XuiElementGetChildById(matchRules, u"teamAndVehicleListNavigationButton", &teamAndVehicleNavButton);
    XuiElementGetChildById(matchRules, u"vehicleAndComponentListNavigationButton", &vehicleAndComponentNavButton);
    XuiElementGetChildById(partyAndFriends, u"partyList", &partyList);
    XuiElementGetChildById(partyAndFriends, u"friendsList", &friendsList);
    XuiElementGetChildById(partyAndFriends, u"partyCaption", &partyCaption);
    XuiElementGetChildById(partyAndFriends, u"friendsCaption", &friendsCaption);
    XuiElementGetChildById(partyAndFriends, u"partyFriendsBackdropHighlight", &partyFriendsHighlight);
    XuiElementGetChildById(partyAndFriends, u"partyStatusTitle", &partyStatusTitle);
    XuiElementGetChildById(partyAndFriends, u"partyStatusDetail", &partyStatusDetail);
    XuiElementGetChildById(partyAndFriends, u"partyStatusTime", &partyStatusTime);
    XuiElementGetChildById(buttons, u"backButton", &backButton);
    XuiElementGetChildById(buttons, u"bButton", &bButton);
    XuiElementGetChildById(buttons, u"xButton", &xButton);
    XuiElementGetChildById(buttons, u"yButton", &yButton);
    XuiElementGetChildById(buttons, u"rShoulderButton", &rightShoulderButton);
    XuiElementGetChildById(buttons, u"startButton", &startButton);
    XuiElementGetChildById(buttons, u"upButton", &upButton);
    XuiElementGetChildById(buttons, u"downButton", &downButton);
    XuiElementGetChildById(buttons, u"dpadUpButton", &dpadUpButton);
    XuiElementGetChildById(buttons, u"dpadDownButton", &dpadDownButton);

    void* join = nullptr;
    XuiElementGetChildById(extraButtonInfoGroup, u"join2PCaption", &join);
    joinBubble = SpeechBubble_FromObject(join);
    const SpeechBubbleText text{0, 0, u"", 3};
    const SpeechBubbleTyping typing{1.0f, 2.0f, 2.0f, 0};
    SpeechBubble_SetTyping(joinBubble, &text, &typing);
    MultiPlayerMenu_c_SetPartyListMode(this, 1);
    MultiPlayerMenu_c_LocalizeTexts(this);
    g_isOnline = 1;
    ReleaseFrontendHold();
    UIManager_OnMenuOpened(UIManager_Get());
    Multiplayer_GetInfo()->menu = this;
    usesSceneStacks = 1;
    for (MultiPlayerMenuStackEntry& entry : menus)
    {
        entry.startFrame = kNoFrame;
        entry.endFrame = kNoFrame;
        entry.state = kStackIdle;
    }

    this->mainMenu = ListFromHandle<MultiPlayerMenu_MainMenu_c>(mainMenuList, g_mainMenuClass, g_mainMenuBaseClass,
                                                        u"MultiPlayerMenu_MainMenu_c");
    networkMenu = ListFromHandle<MultiPlayerMenu_NetworkMenu_c>(networkMenuList, g_networkMenuClass, g_networkMenuBaseClass, u"MultiPlayerMenu_NetworkMenu_c");
    matchTypeMenu = ListFromHandle<MultiPlayerMenu_MatchTypeMenu_c>(matchTypeMenuList, g_matchTypeMenuClass, g_matchTypeMenuBaseClass,
                                              u"MultiPlayerMenu_MatchTypeMenu_c");
    matchmakingMenu = ListFromHandle<MultiPlayerMenu_MatchMakingOptionsMenu_c>(matchmakingMenuList, g_matchMakingOptionsMenuClass, g_matchMakingOptionsMenuBaseClass,
                                              u"MultiPlayerMenu_MatchMakingOptionsMenu_c");
    seriesTypeMenu = ListFromHandle<MultiPlayerMenu_PrivateSeriesTypeMenu_c>(seriesTypeMenuList, g_privateSeriesTypeMenuClass, g_privateSeriesTypeMenuBaseClass,
                                              u"MultiPlayerMenu_PrivateSeriesTypeMenu_c");
    challengeMenu = ListFromHandle<MultiPlayerMenu_SpecificChallengeMenu_c>(challengeMenuList, g_specificChallengeMenuClass, g_specificChallengeMenuBaseClass,
                                                                     u"MultiPlayerMenu_SpecificChallengeMenu_c");
    vehicleTypeMenu = ListFromHandle<MultiPlayerMenu_VehicleTypeMenu_c>(vehicleTypeMenuList, g_vehicleTypeMenuClass, g_vehicleTypeMenuBaseClass,
                                              u"MultiPlayerMenu_VehicleTypeMenu_c");
    teamPlayMenu = ListFromHandle<MultiPlayerMenu_TeamPlayMenu_c>(teamPlayMenuList, g_teamPlayMenuClass, g_teamPlayMenuBaseClass,
                                              u"MultiPlayerMenu_TeamPlayMenu_c");
    componentMenu = ListFromHandle<MultiPlayerMenu_ComponentOptionsMenu_c>(componentMenuList, g_componentOptionsMenuClass, g_componentOptionsMenuBaseClass,
                                              u"MultiPlayerMenu_ComponentOptionsMenu_c");
    customSeriesMenu = ListFromHandle<MultiPlayerMenu_PrivateCustomSeriesMenu_c>(customSeriesMenuList, g_customSeriesMenuClass, g_customSeriesMenuBaseClass,
                                              u"MultiPlayerMenu_PrivateCustomSeriesMenu_c");
    customSeriesOptionsMenu = ListFromHandle<MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c>(
        customSeriesOptionsList, g_customSeriesOptionsMenuClass, g_customSeriesOptionsMenuBaseClass, u"MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c");
    // The Xbox looks the series' list up with the plain challenge list's class too.
    seriesChallengeMenu = ListFromHandle<MultiPlayerMenu_SpecificChallengeMenu_c>(seriesChallengeMenuList, g_specificChallengeMenuClass, g_specificChallengeMenuBaseClass,
                                                                     u"MultiPlayerMenu_SpecificChallengeMenu_c");
    party = ListFromHandle<MultiPlayerMenu_PartyList_c>(partyList, g_partyListClass, g_partyListBaseClass, u"MultiPlayerMenu_PartyList_c");
    friends = ListFromHandle<MultiPlayerMenu_FriendsList_c>(friendsList, g_friendsListClass, g_friendsListBaseClass,
                                              u"MultiPlayerMenu_FriendsList_c");
    this->startLobby = ListFromHandle<MultiPlayerMenu_StartLobby_c>(startLobbyList, g_startLobbyClass, g_startLobbyBaseClass,
                                                          u"MultiPlayerMenu_StartLobby_c");
    StartLobby_SetUpGroup(this->startLobby, startLobby);
    MultiPlayerMenu_SpecificChallengeMenu_c_SetCoop(challengeMenu, UIManager_Get()->isCoop != 0);
    this->mainMenu->Open();

    auto* const busy = new BusyScreen;
    busy->busyScreen = busyScreenElement;
    busy->menu = this;
    busyScreen = busy;
    auto* const tips = new TipsBox;
    tips->tipsBox = tipsBoxElement;
    XuiElementGetChildById(tips->tipsBox, u"tipsBoxText", &tips->tipsBoxText);
    XuiTextElement_SetText(tips->tipsBoxText, u"");
    tipsBox = tips;
    tips->isWanted = 1;

    const uint8_t infoParams[3] = {0, 1, 0};
    UIScene_LoadChildScene(this, u"gameInfoScene", kGameInfoScene, &gameInfoScene, userIndex, 0, 0, 0, infoParams, 0);
    gameInfo = MultiPlayerMenu_GameInfo_c_FromHandle(App_FindScene(app, gameInfoScene));
    XuiElementSetShow(gameInfo->object, 0);
    entryInfo = new GameEntryInfoPanel(&entryInfoGroup, this);
    this->loadSave = new SeriesLoadSavePanel(&loadSave, this);

    UIManager* const manager = UIManager_Get();
    MultiPlayerMenu_SetFriendsOrSyslinkCaption(networkMenu, (!g_demoFlag[0] && manager->allowsLive) ? 0 : 1);
    this->mainMenu->Refill();
    MultiPlayerMenu_c_UpdateMyPartyCaption(this, true);
    levelMenus = &g_uiWorld->level->menuStack;
    levelMenus->scenes[levelMenus->sceneCount++] = this;
    SetCaptions(this);

    char16_t title[kTextSize] = {};
    LocTextReader_Get(&g_multiplayerText, "mpmenus_partystatustitle", title, kTextSize, 1);
    XuiTextElement_SetText(partyStatusTitle, title);
    XuiElementSetShow(partyStatusTitle, 0);
    XuiElementSetShow(partyStatusDetail, 0);
    XuiElementSetShow(partyStatusTime, 0);
    if (app)
    {
        const WorldMusic* const music = app->activeWorld->music;
        previousMusic = music->musicDepth > 0 ? music->musicStack[music->musicDepth - 1] : -1;
    }
    return 1;
}

// 0x8256BEA8. The Xbox leaves entryInfo and loadSave pointing at the panels it deleted; they're cleared here.
void MultiPlayerMenu_c::OnDestroy()
{
    App_CloseScene(app, &gameInfoScene, 1);
    gameInfo = nullptr;
    gameInfoScene = kNoScene;
    delete entryInfo;
    entryInfo = nullptr;
    delete loadSave;
    loadSave = nullptr;
    MultiPlayerMenu_c_CloseBoxes(this);
    MultiPlayerMenu_c_CloseButtonMenu(this);
    if (UIManager_Get()->isMenuOpen)
        UIManager_OnMenuClosed(UIManager_Get());
    LeaveParties();

    // Off the level's menu stack, the later scenes moving down; the last slot keeps its scene.
    MultiplayerSceneStack* const stack = levelMenus;
    bool found = false;
    for (size_t i = 0; i < std::size(stack->scenes); ++i)
    {
        if (stack->scenes[i] == this)
        {
            found = true;
            stack->scenes[i] = nullptr;
        }
        if (found && i + 1 < std::size(stack->scenes))
            stack->scenes[i] = stack->scenes[i + 1];
    }
    --stack->sceneCount;
    g_isOnline = 0;
    ReleaseFrontendHold();
    MultiplayerResults_Clear(MultiplayerResults_Get());
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    info->menu = nullptr;
    info->isSeries = 0;
    info->seriesType = 4;
    info->seriesChallenges.clear();
    info->seriesGames = 0;
    info->gamesStarted = 0;
    info->hadTwoWorlds = 0;
    info->isSeriesRunning = 0;
}

// 0x8256C080. Its world came back: the series is checked, random picks are put back, and the main menu takes the focus.
void MultiPlayerMenu_c::OnWorldReturned(uintptr_t world)
{
    if (ownerWorld != world)
        return;
    isReady = 1;
    MultiplayerSeries_OnReturnToMenu(Multiplayer_GetInfo());
    MultiplayerResultsState* const prompts = MultiplayerResults_Get();
    if (prompts->sceneId != kNoScene)
    {
        App_CloseScene(g_app, &prompts->sceneId, 1);
        prompts->sceneId = kNoScene;
    }
    for (MultiPlayerMenu_SpecificChallengeMenu_c* list : {challengeMenu, seriesChallengeMenu})
    {
        SpecificChallengeMenu_FillRandomEntries(list);
        if (list->chosenChallenge.isRandom)
            list->chosenChallenge = list->shownChallenges->at(0);
    }
    if (g_session.hasFirstPlayer)
    {
        const MultiplayerInfo* const info = Multiplayer_GetInfo();
        if (!(info->isSeries && info->isSeriesRunning))
        {
            UIScene_RegisterFocus(this);
            isFocusRegistered = 1;
        }
    }
    MultiPlayerMenu_c_FocusListSelection(this, &mainMenuList);
    buttonBarMode = kModeMenu;
    XuiElementSetShow(object, 1);
    hasWorld = 1;
}

// 0x8256C1E8. Its world went: the panels are taken away and the stack falls back to the main menu.
void MultiPlayerMenu_c::OnWorldLeft(uintptr_t world)
{
    if (ownerWorld == world)
        isReady = 0;
    MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (info->holdsTransitions)
    {
        if (g_transitionHolds-- == 1)
            Transitions_RestoreAfterHold();
        info->holdsTransitions = 0;
    }
    if (g_session.hasFirstPlayer)
    {
        UIScene_UnregisterFocus(this);
        isFocusRegistered = 0;
    }
    GameEntryInfoPanel_ReleaseImage(entryInfo);
    entryInfo->isWanted = 0;
    while (menuCount > 1)
    {
        menus[menuCount - 1].state = kStackIdle;
        --menuCount;
    }
    showsMatchRules = 0;
    showsCustomSeries = 0;
    MultiPlayerMenu_c_CloseBoxes(this);
    MultiPlayerMenu_c_CloseButtonMenu(this);
    XuiElementSetShow(object, 0);
    hasWorld = 0;
}

// 0x8256C670
void MultiPlayerMenu_c_CloseBoxes(MultiPlayerMenu_c* menu)
{
    for (uint32_t* scene : {&menu->leavePartyBox, &menu->leaveMultiplayerBox})
    {
        if (*scene != kNoScene)
        {
            const uint32_t id = *scene;
            App_CloseScene(g_app, &id, 1);
            *scene = kNoScene;
        }
    }
    if (menu->dlcMessageBox != -1)
    {
        const auto id = static_cast<uint32_t>(menu->dlcMessageBox);
        App_CloseScene(g_app, &id, 1);
        menu->dlcMessageBox = -1;
    }
}

// 0x8256C700
void MultiPlayerMenu_c_CloseButtonMenu(MultiPlayerMenu_c* menu)
{
    if (menu->buttonBarScene == kNoScene)
        return;
    App_CloseScene(g_app, &menu->buttonBarScene, 1);
    menu->buttonBarScene = kNoScene;
    menu->buttonBarKind = kBarClosed;
}

// 0x8256C2C8. A connected party's host sees start on the first menu; Live with the privilege offers the lists.
void MultiPlayerMenu_c_UpdateButtonBar(MultiPlayerMenu_c* menu)
{
    ButtonBarLabels labels;
    MultiplayerSession* const party = g_partyParty;
    if (party->state != kConnected)
        menu->buttonBarMode = kModeNone;
    int32_t kind = kBarClosed;
    bool noTestTrack = false;
    switch (menu->buttonBarMode)
    {
    case kModeNone:
    case kModeHidden:
    case kModeBusy:
        ButtonBarLabels_Clear(&labels);
        break;
    case kModeMainStart:
    case kModeMenu:
        kind = kBarMenu;
        if (menu->menuCount)
            Top(menu).list->FillButtonBarLabels(&labels, menu->buttonBarMode);
        break;
    case kModePartyList:
        menu->party->FillButtonBarLabels(&labels);
        kind = kBarMenu;
        break;
    case kModeFriendsList:
        menu->friends->FillButtonBarLabels(&labels);
        kind = kBarMenu;
        break;
    case kModeLobby:
        menu->startLobby->FillButtonBarLabels(&labels);
        kind = kBarMenu;
        noTestTrack = true;
        break;
    case kModeEntryInfo:
        ButtonBarLabels_Clear(&labels);
        labels.b = MultiPlayerMenu_c_GetBackButtonKey(menu);
        kind = kBarMenu;
        break;
    case kModeLoadSave:
        menu->loadSave->FillButtonBarLabels(&labels, kModeLoadSave);
        kind = kBarMenu;
        break;
    default:
        break;
    }
    menu->offersStart = 0;
    if (kind == kBarMenu && !noTestTrack)
    {
        labels.back = "mpfrontend_gototesttrack";
        if (menu->menuCount == 1 && party->state == kConnected && IsHost(party))
        {
            menu->offersStart = 1;
            labels.start = "mpfrontend_start";
        }
        if (g_session.hasFirstPlayer && party->mode == kLiveMode && g_session.players[0]->multiplayerPrivilege == kPrivilegeGranted)
        {
            if (menu->partyListMode == 0)
                labels.rightBumper = "mpfrontend_showparty";
            else if (menu->partyListMode == 1)
                labels.rightBumper = "mpfrontend_showfriends";
        }
    }
    if (kind != menu->buttonBarKind)
    {
        MultiPlayerMenu_c_CloseButtonMenu(menu);
        if (kind && g_session.hasFirstPlayer)
            menu->buttonBarScene = ButtonBar_Open(MenuPlayer(menu), kind, 1);
    }
    menu->buttonBarKind = kind;
    if (menu->buttonBarScene == kNoScene)
        return;
    ButtonBar_SetAllLabels(menu->buttonBarScene, labels.a.c_str(), labels.b.c_str(), labels.x.c_str(),
                         labels.y.c_str(), labels.rightBumper.c_str(), labels.start.c_str(), labels.back.c_str());
    if (labels.aText.empty())
        return;
    FullButtonMenu* const bar = Frontend_FullButtonMenu_c_FromHandle(App_FindScene(g_app, menu->buttonBarScene));
    if (!bar)
        return;
    bar->labelHidden[0] = 0;
    XuiElementSetOpacity(bar->buttons[0], 1.0f);
    XuiTextElement_SetText(bar->labels[8], labels.aText.c_str());
    XuiTextElement_SetText(bar->labels[12], labels.aText.c_str());
}

// 0x8256C760
void MultiPlayerMenu_c_UpdateFocus(MultiPlayerMenu_c* menu)
{
    if (Transitions_IsIdle() && !menu->isFocusRegistered)
    {
        UIScene_RegisterFocus(menu);
        menu->isFocusRegistered = 1;
    }
    void* focus = XuiElementGetUserFocus(menu->userIndex);
    if (focus != menu->object && !XuiElement_HasDescendant(menu->object, focus))
    {
        menu->buttonBarMode = kModeNone;
        return;
    }
    if (menu->startLobby && menu->showsLobby)
    {
        StartLobby_EnsureListFocus(menu->startLobby);
        menu->buttonBarMode = kModeLobby;
        return;
    }
    BusyScreen* const busy = menu->busyScreen;
    if (BusyWanted(busy))
    {
        XuiElement_FocusForUser(busy->busyScreen, busy->menu->userIndex);
        menu->buttonBarMode = kModeBusy;
        return;
    }
    GameEntryInfoPanel* const info = menu->entryInfo;
    if (info->state != kHidden)
    {
        XuiElement_FocusForUser(info->defaultFocusButton, info->menu->userIndex);
        menu->buttonBarMode = kModeEntryInfo;
        return;
    }
    if (menu->loadSave->state != kHidden)
    {
        SeriesLoadSavePanel_UpdateFocus(menu->loadSave);
        menu->buttonBarMode = kModeLoadSave;
        return;
    }

    // The match rules' three lists share a stack entry: the navigation buttons move it across them.
    if (menu->showsMatchRules)
    {
        MultiPlayerMenuStackEntry& top = Top(menu);
        MultiPlayerMenuList* const previous = top.list;
        bool moved = false;
        if (focus == menu->teamAndVehicleNavButton)
        {
            top.list = previous == menu->vehicleTypeMenu ? static_cast<MultiPlayerMenuList*>(menu->teamPlayMenu) : menu->vehicleTypeMenu;
            moved = true;
        }
        else if (focus == menu->vehicleAndComponentNavButton)
        {
            if (previous == menu->vehicleTypeMenu || previous == menu->teamPlayMenu)
                top.list = menu->componentMenu;
            else
                top.list = menu->previousRulesMenu;
            moved = true;
        }
        MultiPlayerMenuList* const current = top.list;
        if (current == menu->vehicleTypeMenu || current == menu->teamPlayMenu)
            menu->previousRulesMenu = current;
        if (moved)
        {
            bool select = true;
            int32_t index = 0;
            if (current == menu->componentMenu)
            {
                if (previous == menu->vehicleTypeMenu)
                    index = 0;
                else if (previous == menu->teamPlayMenu)
                    index = 3;
                else
                    select = false;
            }
            else if (previous == menu->componentMenu)
            {
                index = current->GetItemCount() - 1;
            }
            else
            {
                index = std::max(XuiList_GetCurrentItem(previous->object), 0);
                index = std::min(index, static_cast<int32_t>(XuiList_GetItemCount(current->object)));
            }
            if (select)
                XuiList_SetCurrentItem(current->object, index);
            XuiElement_FocusForUser(current->object, menu->userIndex);
            focus = XuiElementGetUserFocus(menu->userIndex);
        }
    }

    // The custom series' list and its options share one too.
    if (menu->showsCustomSeries && menu->menuCount == 2)
    {
        void* parent = nullptr;
        if (XuiElementGetParent(focus, &parent) == 0)
        {
            if (parent == menu->customSeriesMenuList)
                Top(menu).list = menu->customSeriesMenu;
            else if (parent == menu->customSeriesOptionsList)
                Top(menu).list = menu->customSeriesOptionsMenu;
        }
    }

    if (focus == menu->focusedElement || menu->partyListChanged)
    {
        void* parent = nullptr;
        const bool hasParent = XuiElementGetParent(menu->focusedElement, &parent) == 0;
        bool focused = false;
        const auto focusTop = [&] {
            if (!menu->menuCount)
                return;
            focused = MultiPlayerMenu_c_FocusListSelection(menu, &Top(menu).list->object);
            if (focused)
                menu->buttonBarMode = kModeMenu;
        };
        if (menu->party && (menu->focusedElement == menu->partyList || (hasParent && parent == menu->partyList)))
        {
            focused = MultiPlayerMenu_c_FocusListSelection(menu, &menu->party->object);
            if (focused)
                menu->buttonBarMode = menu->partyListMode ? kModePartyList : kModeFriendsList;
            else
                focusTop();
        }
        else if (menu->friends && (menu->focusedElement == menu->friendsList || (hasParent && parent == menu->friendsList)))
        {
            focused = MultiPlayerMenu_c_FocusListSelection(menu, &menu->friends->object);
            if (focused)
                menu->buttonBarMode = kModeFriendsList;
            else
                focusTop();
        }
        if (menu->mainMenu && !focused && menu->menuCount &&
            MultiPlayerMenu_c_FocusListSelection(menu, &Top(menu).list->object))
            menu->buttonBarMode = kModeMenu;
    }
    if (menu->buttonBarMode == kModeMenu && XuiList_GetCurrentItem(menu->mainMenu->object) == 0)
        menu->buttonBarMode = kModeMainStart;
    menu->focusedElement = XuiElementGetUserFocus(menu->userIndex);
}

// 0x8256CD40
void MultiPlayerMenu_c::Update(float frameTime)
{
    // The menu's music plays over the frontend's while the menu is up.
    if (app)
    {
        GameWorld* const world = app->activeWorld;
        WorldMusic* const music = world->music;
        if (playsMusic)
        {
            if (g_multiplayerMenuMusic == -1)
            {
                g_multiplayerMenuMusic = WorldMusic_PushMusic(music, &g_liveGameTypes.menuMusicCue, g_liveGameTypes.menuMusicVolume,
                                                    static_cast<uint8_t>(g_liveGameTypes.menuMusicDucks));
            }
            else
            {
                MusicTrack& entry = music->tracks[g_multiplayerMenuMusic];
                Audio_PauseSound(entry.sound, false);
                entry.isPaused = 0;
            }
            if (previousMusic != -1)
            {
                MusicTrack& entry = music->tracks[previousMusic];
                Audio_PauseSound(entry.sound, true);
                entry.isPaused = 1;
            }
        }
        else
        {
            MultiPlayerMenu_StopMusic(world);
        }
    }
    playsMusic = 0;
    if (hasExited)
        return;
    if (wantsExit)
    {
        wantsExit = 0;
        MultiplayerOptions_ResetUnsaved(MultiplayerOptions_Get());
        for (uint32_t slot = 0; slot < static_cast<uint32_t>(g_session.playerCount); ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                Player_NoteProgressTime(player);
        }
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        Game_GoToFrontend();
        hasExited = 1;
        return;
    }
    if (Game_IsLoading())
        return;
    if (Garage_FindIncludedLocalPlayer(nullptr, nullptr))
    {
        XuiElementSetShow(object, 0);
        UIScene_UnregisterFocus(this);
    }
    SetCaptions(this);
    welcomeDone = 1;
    if (popsToMainMenu)
    {
        if (menuCount <= 1)
        {
            popsToMainMenu = 0;
        }
        else
        {
            MultiPlayerMenuStackEntry& top = Top(this);
            if (top.state == kStackShown && !top.isPopped)
            {
                top.list->Close(1);
                if (menuCount == 2)
                    popsToMainMenu = 0;
            }
        }
    }
    const auto now = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());

    // The tip and the title follow the button bar's mode.
    if (menuCount)
    {
        std::string tip;
        std::string title;
        MultiplayerSession* const party = g_partyParty;
        switch (buttonBarMode)
        {
        case kModeHidden:
        case kModeBusy:
            tip = tipKey;
            break;
        case kModeMainStart:
            if (party->state == kConnected)
                tip = IsHost(party) ? "TipMainStartDLC" : "TipMainStartNotHost";
            break;
        case kModeMenu:
        {
            MultiPlayerMenuList* const list = Top(this).list;
            if (XuiList_GetCurrentItem(list->object) >= 0)
                tip = list->GetTipKey();
            title = list->GetTitleKey();
            break;
        }
        case kModePartyList:
            tip = party->mode == kLiveMode ? "TipPartyList" : "";
            break;
        case kModeFriendsList:
            tip = "TipFriendsList";
            break;
        case kModeLobby:
        {
            // The Xbox asks whether it's a team game here and drops the answer.
            const MultiplayerSession* const game = g_slaveParty;
            if (game->state == kConnected && g_matchSettings && g_isOnline && UIManager_Get()->isInLobby &&
                !(game->session->isSocialMatch || game->session->isRankedMatch))
                Multiplayer_IsTeamGame();
            break;
        }
        case kModeEntryInfo:
            break;
        case kModeLoadSave:
            tip = loadSave->GetTipKey();
            break;
        default:
            break;
        }
        if (tip != tipKey)
        {
            tipKey = tip;
            if (!tipKey.empty())
            {
                tipPending = 1;
                tipTime = now + 1000u;
            }
            else if (GameWorld* const world = FirstWorld(); world && world->level)
            {
                Dialog_RemoveByPriority(world->level->dialogQueue, 4);
            }
        }
        if (!title.empty())
        {
            const std::u16string key(title.begin(), title.end());
            XuiTextElement_SetText(subMenuCaption, MultiPlayerMenu_c_GetMenuText(this, key.c_str(), 1));
        }
        else
        {
            XuiTextElement_SetText(subMenuCaption, u"");
        }
    }

    // A tip waits a second before it's shown; the Xbox compares the clock's low word only.
    if (welcomeDone && tipPending && g_isOnline && UIManager_Get()->isInLobby && !MultiplayerPrompts_IsTopMenuHidden() &&
        now >= static_cast<uint32_t>(tipTime) && !BusyWanted(busyScreen))
    {
        if (!tipKey.empty())
            QueueMessage(kTipMessage, tipKey);
        tipPending = 0;
    }

    FollowTimeline(object, framesFound, frames, kFrames, std::size(kFrames),
                   [this](const char16_t* frame) { MultiPlayerMenu_c_HandleTransitionEvent(this, frame); });
    if (busyScreen)
        BusyScreen_Update(busyScreen);
    if (entryInfo)
        GameEntryInfoPanel_Update(entryInfo);
    if (loadSave)
        SeriesLoadSavePanel_Update(loadSave);
    if (tipsBox)
        TipsBox_Update(tipsBox);
    UIManager* const manager = UIManager_Get();
    if (manager->leavesMultiplayer && manager->party->state == 0 && manager->slaveParty->state == 0)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        wantsExit = 1;
        return;
    }
    if (partyListChanged && menuCount)
        Top(this).list->Refill();
    if (isConfirmingLeave || buttonBarMode == kModeNone || buttonBarMode == kModeBusy || buttonBarMode == kModeHidden)
        MultiPlayerMenu_c_CloseButtonMenu(this);
    else
        MultiPlayerMenu_c_UpdateButtonBar(this);
    MultiPlayerMenu_c_UpdatePartyStatusText(this);

    // The join prompt shows while the party has only one local player.
    const bool showJoin = MultiplayerObjectMaps_Get(g_partyParty->netObjects->localObjectsByClass, 1).size() < 2;
    XuiElementSetShow(extraButtonInfoGroup, showJoin);
    if (showJoin)
    {
        char16_t text[kTextSize] = {};
        LocTextReader_Get(&g_multiplayerText, "mpmenus_join2p", text, kTextSize, 1);
        SpeechBubble_SetText(joinBubble, text, 0, 1);
        SpeechBubble_Update(joinBubble, frameTime);
    }
    if (startLobby)
        StartLobby_Update(startLobby, frameTime);

    // Co-op needs two in the party: the challenge list goes back when one leaves.
    MultiPlayerMenu_c* const owner = UIManager_Get()->menu;
    const int32_t partyCount = owner ? owner->party->GetItemCount() : 0;
    if (UIManager_Get()->isCoop && partyPlayerCount == 2 && partyCount < 2)
    {
        if (Top(this).list == challengeMenu)
            challengeMenu->Close(1);
        GameEntryInfoPanel_ReleaseImage(entryInfo);
        entryInfo->isWanted = 0;
        UI_ShowMessageId(UIManager_Get(), kCoopPlayersMessage);
    }
    partyPlayerCount = partyCount;
    const int32_t type = matchTypeMenu->matchType;
    if (!MultiPlayerMenu_MatchMakingOptionsMenu_c_IsPlaylistAllowed(type, matchmakingMenu->choice))
        matchmakingMenu->choice = 0;
    if (menuCount && userIndex != kSharedSceneSlot && (Pressed(userIndex) & kButtonA) && Top(this).list == matchmakingMenu)
    {
        const int32_t index = XuiList_GetCurrentItem(matchmakingMenu->object);
        if (index >= 0 && type == 0 && !MultiPlayerMenu_MatchMakingOptionsMenu_c_IsPlaylistAllowed(0, index))
            UI_ShowMessageId(UIManager_Get(), kRankedPlaylistMessage);
    }
    MultiPlayerMenu_c_UpdateDlcOffers(this);
    if (!XuiElementIsShown(object))
    {
        buttonBarMode = kModeHidden;
        partyListChanged = 0;
        return;
    }
    if (g_pauseScene != kNoScene)
        PauseMenu_Close(PauseMenu_GetPlayer(), 1);
    playsMusic = 1;
    MultiPlayerMenu_c_UpdateFocus(this);
    XuiElementSetShow(mainMenuHighlight, (buttonBarMode == kModeMenu || buttonBarMode == kModeMainStart) && menuCount == 1);
    XuiElementSetShow(partyFriendsHighlight, buttonBarMode == kModePartyList || buttonBarMode == kModeFriendsList);

    // Start, or A on the main menu's first item, says why the match can't start. The Xbox reads the pad unchecked.
    if (welcomeDone && userIndex != kSharedSceneSlot)
    {
        const uint32_t pressed = Pressed(userIndex);
        const bool wanted = (offersStart && (pressed & kButtonStart)) || (buttonBarMode == kModeMainStart && (pressed & kButtonA));
        if (startBlockers && wanted)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kRefusedSound);
            std::string reason;
            if (startBlockers & 1)
                reason = "StartMatchDisabled_NotPartyHost";
            else if (startBlockers & 4)
                reason = "StartMatchDisabled_NotEnoughCoopPlayers";
            else if (startBlockers & 2)
                reason = "StartMatchDisabled_EmptySeries";
            else if (startBlockers & 0x10)
                reason = "StartMatchDisabled_MissingCommunication";
            else if (startBlockers & 0x20)
                reason = "StartMatchDisabled_NoGuestsInRanked";
            else if (startBlockers & 0x40)
                reason = "StartMatchDisabled_TooManyPeopleForRanked";
            if (!reason.empty())
                QueueMessage(kStartDisabledMessage, reason);
        }
    }
    partyListChanged = 0;
}

// 0x8256DDA8. Once a single world is up, the DLC count decides what the challenge and playlist menus offer.
void MultiPlayerMenu_c_UpdateDlcOffers(MultiPlayerMenu_c* menu)
{
    if (menu->menuCount && menu->userIndex != kSharedSceneSlot && (Pressed(menu->userIndex) & kButtonA))
    {
        const MultiPlayerMenuStackEntry& top = Top(menu);
        Profile* const player = Profile_FindLocal(menu->userIndex);
        if (top.state == kStackShown && top.list->IsCurrentItemDlc() && g_loadedDlcCount <= 0 && !(g_systemUIBlockers & 1))
        {
            const UIScene* const box = IngameView_GetMsgBoxScene(g_app->layoutStack, player);
            if (!(box && box->isInitialised))
            {
                if (player->isSignedOut)
                {
                    char16_t text[kTextSize] = {};
                    GameText_GetIngame("noprofile", text, kTextSize, 1);
                    MultiPlayerMenu_c_AskToBuyDlc(menu, player, text);
                }
                else
                {
                    const std::u16string query = MultiPlayerMenu_c_GetMenuText(menu, u"PurchaseDLCQuery", 1);
                    const std::u16string invalid = MultiPlayerMenu_c_GetMenuText(menu, u"InvalidDLCSelection", 1);
                    MultiPlayerMenu_c_AskToBuyDlc(menu, player, invalid + query);
                }
            }
        }
    }
    if (!menu->needsRebuild)
        return;
    int32_t worlds = 0;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world)
            ++worlds;
    }
    if (worlds != 1 || !g_isOnline || !UIManager_Get()->isInLobby)
        return;
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    if (info->isSeries && info->isSeriesRunning)
        return;
    const bool dlc = g_loadedDlcCount > 0;
    if (menu->matchmakingMenu->choice == kDlcPlaylist && !dlc)
        menu->matchmakingMenu->choice = 0;
    menu->matchmakingMenu->Refill();
    MultiPlayerMenu_SpecificChallengeMenu_c_DropDlcChoice(menu->challengeMenu, dlc);
    menu->challengeMenu->Refill();
    MultiPlayerMenu_SpecificChallengeMenu_c_DropDlcChoice(menu->seriesChallengeMenu, dlc);
    menu->seriesChallengeMenu->Refill();
    if (!dlc)
    {
        // Without the DLC its games in the series become random picks of their category.
        for (ChallengeMenuEntry& entry : menu->customSeriesMenu->challenges)
        {
            if (!static_cast<LiveChallenge*>(entry.challenge)->isDlc)
                continue;
            const uint32_t id = LiveChallenges_PickRandom(entry.category, false, false)->id;
            entry.isRandom = 1;
            entry.challengeId = id;
            entry.challenge = LiveChallenges_GetById(id);
            entry.category = static_cast<LiveChallenge*>(entry.challenge)->category;
        }
    }
    menu->customSeriesMenu->Refill();
    menu->mainMenu->Refill();
    menu->needsRebuild = 0;
}

// 0x8256E348. The time is the party's clock since the last game started, printed as hours, minutes and seconds.
void MultiPlayerMenu_c_UpdatePartyStatusText(MultiPlayerMenu_c* menu)
{
    char16_t text[kTextSize] = {};
    MultiplayerSession* const party = g_partyParty;
    const auto clearTime = [menu] {
        XuiElementSetShow(menu->partyStatusTime, 0);
        XuiTextElement_SetText(menu->partyStatusTime, u"");
    };
    if (menu->partyListMode != 1 || party->state != kConnected || !MultiplayerSession_HasHost(party) || UIManager_Get()->isCoop)
    {
        XuiElementSetShow(menu->partyStatusTitle, 0);
        XuiElementSetShow(menu->partyStatusDetail, 0);
        XuiTextElement_SetText(menu->partyStatusDetail, u"");
        clearTime();
        return;
    }
    XuiElementSetShow(menu->partyStatusTitle, 1);
    auto* const host = static_cast<PartyMachineFields*>(MultiplayerSession_FindHost(party)->fields);
    const bool series = party->state == kConnected && PartyFields(party)->isSeriesRunning.GetLocalValue();
    if (host->inCarpark.GetLocalValue() && !series)
    {
        LocTextReader_Get(&g_multiplayerText, "mpmenus_partyintesttrack", text, kTextSize, 1);
        XuiElementSetShow(menu->partyStatusDetail, 1);
        XuiTextElement_SetText(menu->partyStatusDetail, text);
        clearTime();
        return;
    }
    const auto type = static_cast<uint32_t>(menu->matchTypeMenu->matchType);
    XuiElementSetShow(menu->partyStatusDetail, 1);
    if (type < kSeriesType)
    {
        constexpr const char* kKeys[kSeriesType] = {"mpmenus_partyinrankedmatch", "mpmenus_partyinsocialmatch",
                                                    "mpmenus_partyinprivatematch"};
        LocTextReader_Get(&g_multiplayerText, kKeys[type], text, kTextSize, 1);
        XuiTextElement_SetText(menu->partyStatusDetail, text);
    }
    else if (type == kSeriesType)
    {
        if (!series)
        {
            LocTextReader_Get(&g_multiplayerText, "mpmenus_partyinseriesmatchnoprogress", text, kTextSize, 1);
            XuiTextElement_SetText(menu->partyStatusDetail, text);
            clearTime();
            return;
        }
        LocTextReader_Get(&g_multiplayerText, "mpmenus_partyinseriesmatch", text, kTextSize, 0);
        MultiplayerInfo* const info = Multiplayer_GetInfo();
        const int32_t round = Multiplayer_GetRound(info) + 1;
        const std::u16string format = text;
        WString_Printf(text, kTextSize, format.c_str(), round, info->seriesGames);
        UppercaseIfLatin(text);
        XuiTextElement_SetText(menu->partyStatusDetail, text);
    }

    LocTextReader_Get(&g_multiplayerText, series ? "mpmenus_partyplayingseriesfor" : "mpmenus_partyplayingfor", text,
                      kTextSize, 0);
    const float now = static_cast<float>(static_cast<double>(PartyClock_GetTime(&party->clock))) * 0.000001f;
    const auto start = static_cast<float>(static_cast<uint32_t>(PartyFields(party)->lastGameStartTime.GetLocalValue()));
    const float minutes = (now - start) * 0.016666668f;
    const float hours = minutes * 0.016666668f;
    const float days = hours * 0.016666668f;
    const auto floorOf = [](float value) { return static_cast<float>(std::nearbyint(value - 0.49999999)); };
    const auto seconds = static_cast<int32_t>((minutes - floorOf(minutes)) * 60.0);
    const auto minuteCount = static_cast<int32_t>((hours - floorOf(hours)) * 60.0);
    auto hourCount = static_cast<uint32_t>(static_cast<int64_t>((days - floorOf(days)) * 60.0));
    if (hourCount > 99)
        hourCount = 99;
    const std::u16string format = text;
    WString_Printf(text, kTextSize, format.c_str(), hourCount, minuteCount, seconds);
    UppercaseIfLatin(text);
    XuiElementSetShow(menu->partyStatusTime, 1);
    XuiTextElement_SetText(menu->partyStatusTime, text);
}

// 0x8256E7C0. Presses on the button bar's buttons and the lists; nonzero when it took the press.
int32_t MultiPlayerMenu_c::OnPressing(void* source, int32_t keyCode, uint8_t user)
{
    const auto key = static_cast<uint32_t>(keyCode);
    if (!g_session.hasFirstPlayer)
        return 1;
    if (user != kSharedSceneSlot && g_session.players[0] != Profile_FindLocal(user))
        return 1;
    if (hasLeft || isLeaving || Game_IsLoading())
        return 1;
    if (Garage_FindIncludedLocalPlayer(nullptr, nullptr))
        return 0;
    if (!menuCount)
        return 0;
    MultiPlayerMenuStackEntry& top = Top(this);
    if (top.state != kStackShown || !XuiElementIsShown(object))
        return 0;
    MultiPlayerMenuList* const list = top.list;
    const auto cancel = [this, user](uint32_t press) {
        return startLobby->wantsGroup && StartLobby_HandleKey(startLobby, static_cast<int32_t>(press), user);
    };

    if (source == upButton || source == downButton || source == dpadUpButton || source == dpadDownButton)
        return list->HandleKey(XuiList_GetCurrentItem(list->object), key);
    if (source == startButton)
    {
        if (offersStart)
            mainMenu->ChooseItem(0);
        return 0;
    }
    if (source == backButton)
    {
        // Back walks out to the frontend: the frontend's music comes back where the menu found it.
        GameWorld* const world = g_uiWorld;
        if (showsLobby || !world || UIManager_Get()->isBusy || !world->background)
            return 0;
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        XuiElementSetShow(object, 0);
        UIScene_UnregisterFocus(this);
        MultiPlayerMenu_StopMusic(world);
        playsMusic = 0;
        WorldMusic* const music = world->music;
        if (previousMusic != -1)
        {
            MusicTrack& entry = music->tracks[previousMusic];
            Audio_PauseSound(entry.sound, false);
            entry.isPaused = 0;
            if (music->musicDepth > 0)
            {
                MusicTrack& playing = music->tracks[music->musicStack[music->musicDepth - 1]];
                Audio_RestartSound(&playing.sound);
                playing.isPlaying = 1;
            }
        }
        for (uint32_t slot = 0; slot < 2; ++slot)
        {
            if (Profile* const player = Session_GetLocalPlayerInSlot(slot, false))
                IngameView_ShowBackPrompt(player, "mpfrontend_showmenu");
        }
        if (entryInfo)
        {
            GameEntryInfoPanel_ReleaseImage(entryInfo);
            entryInfo->isWanted = 0;
        }
        RingQueueHolder* const dialogs = world->level->dialogQueue;
        Dialog_RemoveByPriority(dialogs, 4);
        Dialog_StopCurrent(dialogs, -1);
        return 0;
    }
    if (source == bButton)
    {
        if (dlcMessageBox != -1)
            return 0;
        if (cancel(kKeyB) || entryInfo->HandleKey(0, kKeyB) || loadSave->HandleKey(source, kKeyB, user))
            return 1;
        if (menuCount == 1)
        {
            // B on the first menu leaves the party, or multiplayer, once the party has settled.
            const int32_t state = g_partyParty->state;
            bool leaveParty = false;
            bool leave = false;
            if (state != 6 && state != 7 && !(state >= 1 && state <= 4))
            {
                if (state == kConnected && !g_partyParty->links.empty())
                    leaveParty = true;
                else
                    leave = true;
            }
            if (leaveParty)
            {
                if (leavePartyBox == kNoScene)
                {
                    Audio_PlayCueFromTable(g_frontendSounds, kBoxSound);
                    Profile* const owner = MenuPlayer(this);
                    leavePartyBox = static_cast<uint32_t>(MessageBox_ShowYesNo(
                        owner, reinterpret_cast<void*>(ownerWorld), MultiPlayerMenu_c_GetMenuText(this, u"chooseleaveparty", 1),
                        "chooseleavepartyyes", MultiPlayerMenu_c_OnLeavePartyConfirmed, this, "chooseleavepartyno",
                        MultiPlayerMenu_c_OnLeavePartyDismissed, this, MultiPlayerMenu_c_OnLeavePartyDismissed, this, 0));
                }
            }
            else if (leave && leaveMultiplayerBox == kNoScene)
            {
                Audio_PlayCueFromTable(g_frontendSounds, kBoxSound);
                Profile* const owner = MenuPlayer(this);
                leaveMultiplayerBox = static_cast<uint32_t>(MessageBox_ShowYesNo(
                    owner, reinterpret_cast<void*>(ownerWorld), MultiPlayerMenu_c_GetMenuText(this, u"leavemultiplayer", 1),
                    "leavemultiplayer", MultiPlayerMenu_c_OnLeaveMultiplayerConfirmed, this, "dontleavemultiplayer",
                    MultiPlayerMenu_c_OnLeaveMultiplayerDismissed, this, MultiPlayerMenu_c_OnLeaveMultiplayerDismissed, this, 0));
                isConfirmingLeave = 1;
            }
        }
        else if (showsMatchRules)
        {
            top.startFrame = kRulesOut[0];
            top.endFrame = kRulesOut[1];
            top.doneFrame = kRulesOut[2];
            top.isPopped = 1;
            Audio_PlayCueFromTable(g_frontendSounds, kPopSound);
            showsMatchRules = 0;
        }
        else if (showsCustomSeries)
        {
            if (list == seriesChallengeMenu)
            {
                // The Xbox passes a register left over from the earlier calls as the cue.
                seriesChallengeMenu->Close(1);
                MultiPlayerMenu_PrivateCustomSeriesMenu_c_DropUnchosenEntry(customSeriesMenu);
            }
            else
            {
                top.startFrame = kSeriesOut[0];
                top.endFrame = kSeriesOut[1];
                top.doneFrame = kSeriesOut[2];
                top.isPopped = 1;
                Audio_PlayCueFromTable(g_frontendSounds, kPopSound);
                showsCustomSeries = 0;
            }
        }
        else
        {
            list->Close(1);
        }
        return 1;
    }
    if (source == partyList)
    {
        if (!partyListMode)
            return 0;
        return party->HandleKey(static_cast<uint32_t>(XuiList_GetCurrentItem(party->object)), key, user);
    }
    if (source == friendsList)
        return friends->HandleKey(static_cast<uint32_t>(XuiList_GetCurrentItem(friends->object)), key, user);
    if (source == xButton || source == yButton)
    {
        if (entryInfo->state != kHidden)
            return 0;
        const uint32_t press = source == xButton ? kKeyX : kKeyY;
        switch (buttonBarMode)
        {
        case kModeMenu:
            if (menuCount)
                Top(this).list->HandleKey(XuiList_GetCurrentItem(Top(this).list->object), press);
            return 0;
        case kModePartyList:
            return party->HandleKey(static_cast<uint32_t>(XuiList_GetCurrentItem(party->object)), press, user);
        case kModeFriendsList:
            return friends->HandleKey(static_cast<uint32_t>(XuiList_GetCurrentItem(friends->object)), press, user);
        case kModeLobby:
            if (!startLobby->wantsGroup)
                return 0;
            return StartLobby_HandleKey(startLobby, static_cast<int32_t>(press), user);
        case kModeLoadSave:
            return loadSave->HandleKey(source, press, user);
        default:
            return 0;
        }
    }
    if (source == rightShoulderButton)
    {
        if (entryInfo->state != kHidden)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kRefusedSound);
            return 0;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        if (menuCount <= 1)
        {
            // The shoulder swaps the party and friends lists on Live with the privilege.
            if (g_session.hasFirstPlayer && g_partyParty->mode == kLiveMode &&
                g_session.players[0]->multiplayerPrivilege == kPrivilegeGranted)
            {
                if (partyListMode == 0)
                    MultiPlayerMenu_c_SetPartyListMode(this, 1);
                else if (partyListMode == 1)
                    MultiPlayerMenu_c_SetPartyListMode(this, 0);
            }
            return 0;
        }
        Top(this).list->HandleKey(XuiList_GetCurrentItem(Top(this).list->object), kKeyShoulder);
        return 0;
    }
    if (entryInfo->state != kHidden)
        return 0;
    if (!cancel(key) && !loadSave->HandleKey(source, key, user))
    {
        const int32_t index = XuiList_GetCurrentItem(list->object);
        if (index >= 0)
            list->ChooseItem(index);
    }
    return 1;
}

// 0x8256F6F0. The leave party box's yes: the party is left if it still has links.
bool MultiPlayerMenu_c_OnLeavePartyConfirmed(void* menu, Profile*)
{
    MultiplayerSession* const party = g_partyParty;
    if (party->state == kConnected && !party->links.empty())
        MultiplayerSession_RequestLeave(party, kLeavePartyReason);
    static_cast<MultiPlayerMenu_c*>(menu)->leavePartyBox = kNoScene;
    return true;
}

// 0x8256F750
bool MultiPlayerMenu_c_OnLeavePartyDismissed(void* menu, Profile*)
{
    static_cast<MultiPlayerMenu_c*>(menu)->leavePartyBox = kNoScene;
    return true;
}

// 0x8256F768. The leave multiplayer box's yes: the menu goes and the parties are left once it has.
bool MultiPlayerMenu_c_OnLeaveMultiplayerConfirmed(void* menu, Profile*)
{
    auto* const scene = static_cast<MultiPlayerMenu_c*>(menu);
    scene->tipsBox->isWanted = 0;
    if (g_uiWorld)
        Dialog_ClearAll(g_uiWorld->level->dialogQueue);
    if (scene->menuCount)
        Top(scene).list->Close(1);
    scene->isLeaving = 1;
    scene->leaveMultiplayerBox = kNoScene;
    return true;
}

// 0x8256F800
bool MultiPlayerMenu_c_OnLeaveMultiplayerDismissed(void* menu, Profile*)
{
    auto* const scene = static_cast<MultiPlayerMenu_c*>(menu);
    scene->isConfirmingLeave = 0;
    scene->leaveMultiplayerBox = kNoScene;
    return true;
}

// 0x8256F170, MultiPlayerMenu_c_FilterNavigation. With no friends, the main menu and the party list lead to each other.
void* MultiPlayerMenu_c::OnNavigate(void* target, void* from)
{
    if (target == friendsList && friends->GetItemCount() == 0)
    {
        if (from == partyList)
            return mainMenuList;
        if (from == mainMenuList)
            return partyList;
    }
    return target;
}

// 0x8256F1E0
void MultiPlayerMenu_c_HandleTransitionEvent(MultiPlayerMenu_c* menu, const char16_t* frame)
{
    const auto play = [menu](int32_t start, int32_t end) {
        if (menu->framesFound)
            XuiElementPlayTimeline(menu->object, menu->frames[start], menu->frames[start], menu->frames[end], 0, 0);
    };
    const auto partiesGone = [] { return !g_slaveParty->state && !g_partyParty->state; };
    if (!menu->menuCount)
    {
        if (menu->isLeaving)
        {
            if (partiesGone())
            {
                menu->isLeaving = 0;
                menu->hasLeft = 1;
            }
        }
        else if (menu->hasLeft)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
            menu->wantsExit = 1;
        }
        return;
    }

    // While the lobby shows the waiting challenge it has the timeline to itself.
    if (menu->lobbyState != kLobbyHidden || menu->showsLobby)
    {
        switch (menu->lobbyState)
        {
        case kLobbyComingIn:
            if (WString_Compare(kFrames[kLobbyInDone], frame) == 0)
                menu->lobbyState = kLobbyShown;
            break;
        case kLobbyShown:
            if (menu->showsLobby)
                return;
            play(kLobbyOutStart, kLobbyOutEnd);
            menu->lobbyState = kLobbyGoingOut;
            break;
        case kLobbyGoingOut:
            if (WString_Compare(kFrames[kLobbyOutDone], frame) == 0)
                menu->lobbyState = kLobbyHidden;
            break;
        case kLobbyHidden:
            play(kLobbyInStart, kLobbyInEnd);
            menu->lobbyState = kLobbyComingIn;
            break;
        default:
            break;
        }
        return;
    }

    MultiPlayerMenuStackEntry* top = &Top(menu);
    if (top->state == kStackComingIn)
    {
        if (WString_Compare(kFrames[top->doneFrame], frame) == 0)
        {
            top->state = kStackShown;
            top->startFrame = kNoFrame;
            top->endFrame = kNoFrame;
            MultiPlayerMenuList* refill = top->list;
            if (menu->showsMatchRules)
            {
                menu->teamPlayMenu->Refill();
                menu->vehicleTypeMenu->Refill();
                refill = menu->componentMenu;
            }
            else if (menu->showsCustomSeries)
            {
                menu->customSeriesMenu->Refill();
                refill = menu->customSeriesOptionsMenu;
            }
            refill->Refill();
            if (menu->menuCount > 1)
                XuiElement_FocusForUser(top->list->object, menu->userIndex);
            if (top->list == menu->matchTypeMenu && menu->matchTypeMenu->matchType == kSeriesType)
                menu->seriesTypeMenu->Open();
        }
    }
    else if (top->state == kStackGoingOut && WString_Compare(kFrames[top->doneFrame], frame) == 0)
    {
        top->startFrame = kNoFrame;
        top->endFrame = kNoFrame;
        top->state = kStackIdle;
        --menu->menuCount;
        if (menu->menuCount)
        {
            top = &Top(menu);
            top->list->Refill();
            if (menu->menuCount > 1)
                XuiElement_FocusForUser(top->list->object, menu->userIndex);
        }
        else if (menu->isLeaving)
        {
            if (partiesGone())
                menu->hasLeft = 1;
        }
        else if (menu->hasLeft)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
            menu->wantsExit = 1;
            return;
        }
    }

    // A push or pop waiting for its transition starts it once the entry has settled.
    if (top->startFrame != kNoFrame && top->endFrame != kNoFrame &&
        top->state == (top->isPopped ? kStackShown : kStackIdle))
    {
        play(top->startFrame, top->endFrame);
        top->state = top->isPopped ? kStackGoingOut : kStackComingIn;
    }
}

// 0x8256F5D0. The captions' own texts name their keys, "mpmenus_" and the text, printed into 64 bytes.
void MultiPlayerMenu_c_LocalizeTexts(MultiPlayerMenu_c* menu)
{
    for (void* caption : {menu->vehicleCaption, menu->teamPlayCaption, menu->componentCaption})
    {
        std::string key = std::string(kMenuSection) + "_";
        for (const char16_t* c = XuiTextElement_GetText(caption); *c; ++c)
            key += static_cast<char>(*c);
        if (key.size() > kKeySize - 1)
            key.resize(kKeySize - 1);
        std::u16string text(kCaptionSize, u'\0');
        LocTextReader_Get(&menu->texts, key.c_str(), text.data(), kCaptionSize, 1);
        XuiTextElement_SetText(caption, text.c_str());
    }
}

// 0x8256F820
bool MultiPlayerMenu_c_FocusListSelection(MultiPlayerMenu_c* menu, void* const* list)
{
    void* parent = nullptr;
    const bool hasParent = XuiElementGetParent(XuiElementGetUserFocus(menu->userIndex), &parent) == 0;
    XuiClassList* const instance = XuiClassList_c_FromHandle(*list);
    if (hasParent && parent == *list)
        return instance->GetItemCount() > 0;
    int32_t index = XuiList_GetCurrentItem(*list);
    if (index < 0 && instance->GetItemCount() > 0)
    {
        XuiList_SetCurrentItem(*list, 0);
        index = 0;
    }
    if (index < 0)
        return false;
    XuiElement_FocusForUser(XuiList_GetItemControl(*list, index), menu->userIndex);
    return true;
}

// 0x82571218
void BusyScreen_Update(BusyScreen* busy)
{
    FollowTimeline(busy->busyScreen, busy->framesFound, busy->frames, kBusyFrames, std::size(kBusyFrames),
                   [busy](const char16_t* frame) { BusyScreen_HandleTimelineEvent(busy, frame); });
}

// 0x825712E8
void BusyScreen_HandleTimelineEvent(BusyScreen* busy, const char16_t* frame)
{
    const auto play = [busy](int32_t start, int32_t end, int32_t loop) {
        if (busy->framesFound)
            XuiElementPlayTimeline(busy->busyScreen, busy->frames[start], busy->frames[start], busy->frames[end], loop, 0);
    };
    switch (busy->state)
    {
    case kBoxComingIn:
        if (WString_Compare(kBusyFrames[kBusyInDone], frame) == 0)
        {
            play(kBusyLoopStart, kBusyLoopEnd, 1);
            busy->state = kBoxShown;
        }
        break;
    case kBoxShown:
        if (!busy->isWanted && WString_Compare(kBusyFrames[kBusyLoopStart], frame) == 0)
        {
            play(kBusyOutStart, kBusyOutEnd, 0);
            busy->state = kBoxGoingOut;
        }
        break;
    case kBoxGoingOut:
        if (WString_Compare(kBusyFrames[kBusyOutDone], frame) == 0)
            busy->state = kBoxHidden;
        break;
    case kBoxHidden:
        if (busy->isWanted)
        {
            play(kBusyInStart, kBusyInEnd, 0);
            busy->state = kBoxComingIn;
        }
        break;
    default:
        break;
    }
}

// 0x825849F0
void TipsBox_Update(TipsBox* tips)
{
    FollowTimeline(tips->tipsBox, tips->framesFound, tips->frames, kTipsFrames, std::size(kTipsFrames),
                   [tips](const char16_t* frame) { TipsBox_HandleTimelineEvent(tips, frame); });
}

// 0x82584AC0
void TipsBox_HandleTimelineEvent(TipsBox* tips, const char16_t* frame)
{
    const auto play = [tips](int32_t start, int32_t end) {
        if (tips->framesFound)
            XuiElementPlayTimeline(tips->tipsBox, tips->frames[start], tips->frames[start], tips->frames[end], 0, 0);
    };
    switch (tips->state)
    {
    case kBoxComingIn:
        if (WString_Compare(kTipsFrames[kTipsInDone], frame) == 0)
            tips->state = kBoxShown;
        break;
    case kBoxShown:
        if (tips->isWanted)
            return;
        play(kTipsOutStart, kTipsOutEnd);
        tips->state = kBoxGoingOut;
        break;
    case kBoxGoingOut:
        if (WString_Compare(kTipsFrames[kTipsOutDone], frame) == 0)
            tips->state = kBoxHidden;
        break;
    case kBoxHidden:
        if (tips->isWanted)
        {
            play(kTipsInStart, kTipsInEnd);
            tips->state = kBoxComingIn;
        }
        break;
    default:
        break;
    }
}

// 0x8256FF78, MultiPlayerMenu_c_RegisterClasses
void MultiPlayerMenu_RegisterClasses()
{
    struct ClassEntry
    {
        const char16_t* name;
        const char16_t* base;
        int32_t (*create)(void* object, void** instance);
        int32_t (*destroy)(void* instance);
        void** classGlobal;
        void** baseGlobal;
    };
    const ClassEntry entries[] = {
        {u"MultiPlayerMenu_c", u"XuiScene", MultiPlayerMenu_c_CreateInstance, XuiCppScene_DestroyInstance,
         &g_multiplayerMenuClass, &g_multiplayerMenuBaseClass},
        {u"MultiPlayerMenu_MainMenu_c", u"XuiList", MultiPlayerMenu_MainMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_mainMenuClass, &g_mainMenuBaseClass},
        {u"MultiPlayerMenu_NetworkMenu_c", u"XuiList", MultiPlayerMenu_NetworkMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_networkMenuClass, &g_networkMenuBaseClass},
        {u"MultiPlayerMenu_MatchTypeMenu_c", u"XuiList", MultiPlayerMenu_MatchTypeMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_matchTypeMenuClass, &g_matchTypeMenuBaseClass},
        {u"MultiPlayerMenu_AdvancedOptionsMenu_c", u"XuiList", MultiPlayerMenu_AdvancedOptionsMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_advancedOptionsMenuClass, &g_advancedOptionsMenuBaseClass},
        {u"MultiPlayerMenu_MatchMakingOptionsMenu_c", u"XuiList",
         MultiPlayerMenu_MatchMakingOptionsMenu_c_CreateInstance, XuiCppList_DestroyInstance, &g_matchMakingOptionsMenuClass,
         &g_matchMakingOptionsMenuBaseClass},
        {u"MultiPlayerMenu_PrivateSeriesTypeMenu_c", u"XuiList", MultiPlayerMenu_PrivateSeriesTypeMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_privateSeriesTypeMenuClass, &g_privateSeriesTypeMenuBaseClass},
        {u"MultiPlayerMenu_SpecificChallengeMenu_c", u"XuiList", MultiPlayerMenu_SpecificChallengeMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_specificChallengeMenuClass, &g_specificChallengeMenuBaseClass},
        {u"MultiPlayerMenu_SeriesSpecificChallengeMenu_c", u"XuiList",
         MultiPlayerMenu_SeriesSpecificChallengeMenu_c_CreateInstance, XuiCppList_DestroyInstance, &g_seriesChallengeMenuClass,
         &g_seriesChallengeMenuBaseClass},
        {u"MultiPlayerMenu_VehicleTypeMenu_c", u"XuiList", MultiPlayerMenu_VehicleTypeMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_vehicleTypeMenuClass, &g_vehicleTypeMenuBaseClass},
        {u"MultiPlayerMenu_TeamPlayMenu_c", u"XuiList", MultiPlayerMenu_TeamPlayMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_teamPlayMenuClass, &g_teamPlayMenuBaseClass},
        {u"MultiPlayerMenu_ChallengeTypeMenu_c", u"XuiList", MultiPlayerMenu_ChallengeTypeMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_challengeTypeMenuClass, &g_challengeTypeMenuBaseClass},
        {u"MultiPlayerMenu_PartyList_c", u"XuiList", MultiPlayerMenu_PartyList_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_partyListClass, &g_partyListBaseClass},
        {u"MultiPlayerMenu_FriendsList_c", u"XuiList", MultiPlayerMenu_FriendsList_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_friendsListClass, &g_friendsListBaseClass},
        {u"MultiPlayerMenu_MatchList_c", u"XuiList", MultiPlayerMenu_MatchList_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_matchListClass, &g_matchListBaseClass},
        {u"MultiPlayerMenu_StartLobby_c", u"XuiList", MultiPlayerMenu_StartLobby_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_startLobbyClass, &g_startLobbyBaseClass},
        {u"MultiPlayerMenu_PrivateCustomSeriesMenu_c", u"XuiList",
         MultiPlayerMenu_PrivateCustomSeriesMenu_c_CreateInstance, XuiCppList_DestroyInstance, &g_customSeriesMenuClass,
         &g_customSeriesMenuBaseClass},
        {u"MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c", u"XuiList",
         MultiPlayerMenu_PrivateCustomSeriesOptionsMenu_c_CreateInstance, XuiCppList_DestroyInstance, &g_customSeriesOptionsMenuClass,
         &g_customSeriesOptionsMenuBaseClass},
        {u"MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c", u"XuiList",
         MultiPlayerMenu_PrivateCustomSeriesLoadSaveList_c_CreateInstance, XuiCppList_DestroyInstance, &g_seriesLoadSaveListClass,
         &g_seriesLoadSaveListBaseClass},
        {u"MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c", u"XuiList",
         MultiPlayerMenu_PrivateCustomSeriesLoadSavePreviewList_c_CreateInstance, XuiCppList_DestroyInstance,
         &g_seriesPreviewListClass, &g_seriesPreviewListBaseClass},
        {u"MultiPlayerMenu_ComponentOptionsMenu_c", u"XuiList", MultiPlayerMenu_ComponentOptionsMenu_c_CreateInstance,
         XuiCppList_DestroyInstance, &g_componentOptionsMenuClass, &g_componentOptionsMenuBaseClass},
    };
    for (const ClassEntry& entry : entries)
    {
        XuiClassInfo info{};
        info.name = entry.name;
        info.baseName = entry.base;
        info.objectProc = XuiCpp_ObjectProc;
        info.create = entry.create;
        info.destroy = entry.destroy;
        void* handle = nullptr;
        XuiRegisterClass(&info, &handle);
        *entry.classGlobal = XuiFindClass(entry.name);
        *entry.baseGlobal = XuiFindClass(entry.base);
    }
}
