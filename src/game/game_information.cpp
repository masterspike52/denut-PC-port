#include "game/game_information.h"

#include "core/array.h"
#include "core/string_util.h"
#include "game/achievements.h"
#include "game/engine.h"
#include "game/frontend.h"
#include "game/game_main.h"
#include "game/graphics_options.h"
#include "game/leaderboard.h"
#include "game/level_load.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/replay_download.h"
#include "game/session.h"
#include "game/trophy_thomas.h"
#include "game/ui.h"
#include "game/world_challenges.h"
#include "game/world_info.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kGameInformationScene = 27;
constexpr uint8_t kSharedSlot = 255;
constexpr uint8_t kAnyUser = 255;
constexpr int32_t kTextSize = 256;
constexpr int32_t kFirstWorld = 2;
constexpr int32_t kLastWorld = 7;
constexpr int32_t kDlcWorld = 8;
constexpr int32_t kShowdownTown = 1;

// GameInformation::currentPage's pages.
constexpr uint32_t kStateLeaderboardSelect = 0;
constexpr uint32_t kStateLeaderboardView = 1;
constexpr uint32_t kStateGameStats = 2;
constexpr uint32_t kStateDetailedStats = 3;
constexpr uint32_t kStateShowdownTownStats = 4;
constexpr uint32_t kStateMenu = 5;

// g_infoMenuEntries's entries.
constexpr int32_t kEntryStats = 0;
constexpr int32_t kEntryLeaderboards = 1;
constexpr int32_t kEntryAchievements = 2;
constexpr int32_t kEntryCredits = 3;

// Leaderboard::state and readMode.
constexpr int32_t kBoardIdle = 0;
constexpr int32_t kBoardReading = 1;
constexpr int32_t kBoardErrorClosed = 3;
constexpr uint32_t kReadTop = 0;
constexpr uint32_t kReadAround = 1;
constexpr uint32_t kReadFriends = 2;

// Profile::multiplayerPrivilege: whether the player may play online.
constexpr int32_t kPrivilegeGranted = 2;
constexpr int32_t kPrivilegeDenied = 1;

constexpr int32_t kSelectSound = 0;  // frontend sound 0
constexpr int32_t kBackSound = 1;    // frontend sound 1
constexpr int32_t kMoveSound = 2;    // frontend sound 2
constexpr int32_t kCantSound = 5;    // frontend sound 5

// The first player's counters GameStatsList reads, Profile::counters's indices.
constexpr int32_t kCounterJiggiesBanked = 57;
constexpr int32_t kCounterShowdownUnbanked = 60;
constexpr int32_t kCounterTimeTrophies = 64;
constexpr int32_t kCounterJinjoBits = 73;
constexpr int32_t kCounterShowdownNotes = 94;
constexpr int32_t kCounterShowdownTime = 237;
constexpr int32_t kCounterTTTokens = 241;

constexpr int32_t kShowdownJiggies = 34;
constexpr int32_t kShowdownNotes = 900;
constexpr int32_t kShowdownJinjos = 6;
constexpr int32_t kShowdownCrates = 57;

// A stats row's icon asset and its text key.
struct StatsRow
{
    const char* icon;
    const char* text;
};

// 0x82D8BD60, a world's page; 0x82D8BE00, the totals', holds the same.
const StatsRow kWorldRows[6] = {
    {"jiggyicon", "pause_gamestatsjiggieswon"},      {"jiggyicon", "pause_gamestatsjiggiesbanked"},
    {"bluejinjoicon", "pause_gamestatsjinjoscompleted"}, {"noteicon", "pause_gamestatsnotescollected"},
    {"tticon", "pause_gamestatstttokenswon"},        {"clockicon", "pause_gamestatstimespent"},
};

// 0x82D8BD90, Showdown Town's page.
const StatsRow kShowdownTownRows[7] = {
    {"jiggyicon", "pause_gamestatsjiggieswon"},         {"jiggyicon", "pause_gamestatsjiggiesbanked"},
    {"noteicon", "pause_gamestatsnotescollected"},      {"bluejinjoicon", "pause_gamestatsjinjosreleased"},
    {"minjoicon", "pause_gamestatsminjosimprisoned"},   {"mumbocrateicon", "pause_gamestatscratesreturned"},
    {"clockicon", "pause_gamestatstimespent"},
};

// 0x82D8BDC8, Showdown Town's detailed page.
const StatsRow kShowdownTownDetailedRows[4] = {
    {"jiggyicon", "pause_gamestatsttjiggies"},
    {"jiggyicon", "pause_gamestatsjdjiggies"},
    {"jiggyicon", "pause_gamestatstamperedjiggies"},
    {"jiggyicon", "pause_gamestatstotal"},
};

// 0x82D8BE30, the menu's entries.
const StatsRow kMenuRows[4] = {
    {"gameinfoviewstats", "pause_viewstats"},
    {"gameinfoviewleaderboards", "pause_viewleaderboards"},
    {"gameinfoviewachievements", "pause_viewachievements"},
    {"gameinfoviewcredits", "startmenu_viewcredits"},
};

// 0x82D8BCE4, the stats pages' titles.
const char* const kStatsTitles[9] = {
    "pause_gamestatsgametotals", "pause_gamestatsshowdowntown", "pause_gamestatsnuttyacres",
    "pause_gamestatscpu",        "pause_gamestatsbanjoland",    "pause_gamestatsworldofsport",
    "pause_gamestatsterrorium",  "pause_gamestatsspiralmountain", "pause_gamestatsdlc1",
};

// 0x82D8BE50, the leaderboards' titles by world.
const char* const kLeaderboardTitles[9] = {
    "",
    "",
    "leaderboards_nuttyacres",
    "leaderboards_cpu",
    "leaderboards_banjoland",
    "leaderboards_worldofsport",
    "leaderboards_terrorium",
    "leaderboards_spiralmountain",
    "leaderboards_dlc1",
};

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

bool FlagSet(uint32_t flag)
{
    const ProfileVolatileData* const flags = g_session.players[0]->flags;
    return flag && (flags->data[flag >> 3] & (1u << (flag & 7)));
}

int32_t Counter(int32_t index)
{
    return g_session.players[0]->counters[index];
}

bool DlcInstalled()
{
    return g_loadedDlcCount > 0;
}

void PlaySound(int32_t sound)
{
    Audio_PlayCueFromTable(g_frontendSounds, sound);
}

void DeleteAllItems(XuiClassList* list)
{
    const int32_t count = static_cast<int32_t>(Array_Count(list->listItems));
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

void SetLabels(const GameInformation* scene, const char* a, const char* b, const char* x, const char* y)
{
    ButtonBar_SetALabel(scene->buttonBarSceneId, a);
    ButtonBar_SetBLabel(scene->buttonBarSceneId, b);
    ButtonBar_SetXLabel(scene->buttonBarSceneId, x);
    ButtonBar_SetYLabel(scene->buttonBarSceneId, y);
}

void ShowAndEnable(void* control, int32_t on)
{
    XuiElementSetShow(control, on);
    XuiSend_XM_CONTROL_SET_ENABLE(control, on);
}

// The bar's first item for the world, when it starts with the totals and Showdown Town.
int32_t ToolBarIndex(const WorldToolBar* bar, int32_t index)
{
    return bar->worldsOnly ? index - 2 : index;
}

// A row's text in column 0 and, when it names one, its icon too.
void SetRowHeader(GameListItem* item, const StatsRow& row, int32_t iconColumn, char16_t* text)
{
    GameText_GetFrontEnd(row.text, text, kTextSize, 1);
    ListItem_SetText(item, 0, text);
    AssetId icon = 0;
    if (row.icon[0] && NamedAssets_Find(row.icon, &icon))
        ListItem_SetImageAsset(item, iconColumn, &icon);
}

void SetCount(GameListItem* item, char16_t* text, int32_t value, int32_t total)
{
    WString_Printf(text, kTextSize, u"(%d/%d)", value, total);
    ListItem_SetText(item, 1, text);
}

void SetTime(GameListItem* item, char16_t* text, uint32_t ms)
{
    char time[304] = {};
    String_FormatMsAsHMS(time, ms);
    String_AsciiToWide(text, time, kTextSize);
    ListItem_SetText(item, 1, text);
}

int32_t ShowdownTownJiggiesWon()
{
    return GameStatsList_CountTTJiggies() + GameStatsList_CountJollyDodgerJiggies() + GameStatsList_CountTamperedJiggies();
}
} // namespace

int32_t g_infoMenuEntries[4];                                                              // 0x82E102B0
int32_t g_infoMenuEntryCount;                                                              // 0x82E102AC
uint32_t g_gameInformationSceneId = kNoScene;                                              // 0x82D8BE74
const uint32_t kStatsPageFlags[9] = {0, 0, 0x714, 0x713, 0x712, 0x718, 0x716, 0x13, 0xDE}; // 0x821019D8

void* g_gameInformationClass;     // 0x82E102CC
void* g_gameInformationBaseClass; // 0x82E102C8
void* g_infoMenuListClass;        // 0x82E102C4
void* g_infoMenuListBaseClass;    // 0x82E102C0
void* g_gameStatsListClass;       // 0x82E102DC
void* g_gameStatsListBaseClass;   // 0x82E102D8
void* g_townStatsListClass;       // 0x82E102D4
void* g_townStatsListBaseClass;   // 0x82E102D0
void* g_worldToolBarClass;        // 0x82E105A8
void* g_worldToolBarBaseClass;    // 0x82E105A4

// 0x825611B8
int32_t GameInformation_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new GameInformation();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82561238. Notify 4 goes to the page's lists; the rest to UIScene.
int32_t GameInformation::ProcessMessage(XuiMessage* message)
{
    constexpr uint32_t kMessageNotify = 14;
    constexpr int32_t kNotifyFocusMoved = 4;
    if (message->id == kMessageNotify)
    {
        const auto* const notify = static_cast<const XuiNotifyData*>(message->payload);
        if (notify->kind == kNotifyFocusMoved)
            return GameInformation_OnSelectionChanged(this, notify->source, static_cast<const int32_t*>(notify->payload),
                                                       &message->isHandled);
    }
    return UIScene::ProcessMessage(message);
}

// 0x82561268
int32_t GameInformationMenuList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new GameInformationMenuList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825612E8
GameInformation::GameInformation() : UIScene(kGameInformationScene)
{
    skipsDisabledControls = 1;
}

// 0x825613A8. Finds its parts, builds the menu for what this game offers, and opens on the menu.
int32_t GameInformation::OnInit(const void* data)
{
    const auto* const params = static_cast<const GameInformationParams*>(data);
    const WorldLevel* const level = app->activeWorld->level;
    Profile* const owner = Owner(this);
    buttonBarSceneId = params->buttonBarSceneId;
    backLabelKey = params->backLabelKey;
    menuControl = params->menuControl;
    boardHiddenElement = params->boardHiddenElement;
    titleText = params->titleText;
    WString_CopyS(openingTitle, kTextSize, XuiTextElement_GetText(titleText));
    XuiElementGetChildById(object, u"leaderboard", &leaderboardHandle);
    XuiElementGetChildById(object, u"leaderboardsList", &leaderboardsListHandle);
    XuiElementGetChildById(object, u"gameInformationList", &menuListHandle);
    XuiElementGetChildById(object, u"gameStatsList", &gameStatsListHandle);
    XuiElementGetChildById(object, u"detailedStatsList", &detailedStatsListHandle);
    XuiElementGetChildById(object, u"showdownTownDetailedStatsList", &townStatsListHandle);
    XuiElementGetChildById(object, u"worldToolBarList", &worldToolBarHandle);
    XuiElementGetChildById(object, u"aButton", &aButton);
    XuiElementGetChildById(object, u"backButton", &backButton);
    XuiElementGetChildById(object, u"leaderboardErrorText", &leaderboardErrorText);
    XuiElementGetChildById(object, u"leftButton", &leftButton);
    XuiElementGetChildById(object, u"rightButton", &rightButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"yButton", &yButton);
    XuiElementGetChildById(object, u"subtitleBackdrop", &subtitleBackdrop);
    XuiElementGetChildById(object, u"subtitleText", &subtitleText);
    XuiElementGetChildById(object, u"subSubtitleText", &subSubtitleText);
    XuiSend_XM_CONTROL_SET_ENABLE(aButton, 1);

    // Leaderboards only outside a game's own level; achievements for a profile with its storage.
    int32_t count = 0;
    g_infoMenuEntries[count++] = kEntryStats;
    g_infoMenuEntryCount = count;
    if (!level->gameId)
    {
        g_infoMenuEntries[count++] = kEntryLeaderboards;
        g_infoMenuEntryCount = count;
    }
    if (owner && !owner->isSignedOut)
    {
        g_infoMenuEntries[count++] = kEntryAchievements;
        g_infoMenuEntryCount = count;
    }
    if (params->offersCredits)
    {
        g_infoMenuEntries[count++] = kEntryCredits;
        g_infoMenuEntryCount = count;
    }

    auto* const menu = static_cast<GameInformationMenuList*>(
        ListFromHandle(menuListHandle, g_infoMenuListClass, g_infoMenuListBaseClass, u"GameInformationMenuList"));
    DeleteAllItems(menu);
    showsGraphics = params->showsGraphics;
    menu->showsGraphics = showsGraphics;
    graphicsPage = wantedGraphicsPage = menu->graphicsPage = params->graphicsPage;
    menu->itemCount = showsGraphics ? GraphicsOptions_Count(graphicsPage) : g_infoMenuEntryCount;
    XuiClassList_InsertItemsAtTop(menu, menu->itemCount);
    XuiList_SetCurrentItem(menu->object, 0);
    // The mods are a page of the toolbar, which left and right still turn and which has their title.
    if (showsGraphics && graphicsPage != GraphicsPage::Mods)
    {
        XuiTextElement_SetText(titleText, GraphicsOptions_Title(graphicsPage));
        XuiSend_XM_CONTROL_SET_ENABLE(menuControl, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(leftButton, 1);
        XuiSend_XM_CONTROL_SET_ENABLE(rightButton, 1);
        SetLabels(this, "select", "back", "", "");
    }

    worldToolBar = static_cast<WorldToolBar*>(ListFromHandle(worldToolBarHandle, g_worldToolBarClass, g_worldToolBarBaseClass, u"WorldToolBar"));
    leaderboard = static_cast<Leaderboard*>(ListFromHandle(leaderboardHandle, g_leaderboardClass, g_leaderboardBaseClass, u"Leaderboard"));
    leaderboardsList = static_cast<LeaderboardSelectionList*>(
        ListFromHandle(leaderboardsListHandle, g_leaderboardSelectionListClass, g_leaderboardSelectionListBaseClass, u"LeaderboardSelectionList"));
    gameStatsList = static_cast<GameStatsList*>(ListFromHandle(gameStatsListHandle, g_gameStatsListClass, g_gameStatsListBaseClass, u"GameStatsList"));
    detailedStatsList = static_cast<TrophyThomas_ListChallenges*>(
        ListFromHandle(detailedStatsListHandle, g_ttChallengeListClass, g_ttChallengeXuiListClass, u"TrophyThomas_ListChallenges"));
    townStatsList = static_cast<ShowdownTownDetailedStatsList*>(
        ListFromHandle(townStatsListHandle, g_townStatsListClass, g_townStatsListBaseClass, u"ShowdownTownDetailedStatsList"));
    LeaderboardSelectionList_Rebuild(leaderboardsList);
    worldToolBar->itemCount = DlcInstalled() ? 9 : 8;
    XuiClassList_InsertItemsAtTop(worldToolBar, worldToolBar->itemCount);

    XuiElementSetShow(menuListHandle, 1);
    XuiElement_FocusForUser(menuListHandle, kAnyUser);
    XuiList_SetCurrentItem(worldToolBarHandle, 0);
    g_gameInformationSceneId = sceneId;
    if (DlcInstalled())
    {
        // The DLC world's icon makes the bar wider.
        XuiElementSetBounds(worldToolBar->object, 1000.0f, 50.0f);
        const float scale[3] = {0.9f, 0.9f, 0.9f};
        XuiElementSetScale(worldToolBar->object, scale);
    }
    return 1;
}

// 0x82561950
void GameInformation::OnDestroy()
{
    g_gameInformationSceneId = kNoScene;
}

// 0x82561960. A press goes to the page; on the menu, A or the menu opens the entry.
int32_t GameInformation::OnPressing(void* source, int32_t, uint8_t)
{
    if (startedCredits || showsNotConnected)
        return 1;
    if (showsGraphics)
        return GameInformation_OnGraphicsPress(this, source);
    switch (currentPage)
    {
    case kStateLeaderboardSelect:
        return GameInformation_OnLeaderboardSelectPress(this, source);
    case kStateLeaderboardView:
        return GameInformation_OnLeaderboardViewPress(this, source);
    case kStateGameStats:
        return GameInformation_OnGameStatsPress(this, source);
    case kStateDetailedStats:
    case kStateShowdownTownStats:
        if (source == backButton)
        {
            PlaySound(kBackSound);
            GameInformation_SetState(this, kStateGameStats);
        }
        return 1;
    default:
        break;
    }

    if (source != menuListHandle && source != aButton)
        return 0;
    switch (g_infoMenuEntries[XuiList_GetCurrentItem(menuListHandle)])
    {
    case kEntryStats:
        XuiList_SetCurrentItem(worldToolBar->object, 0);
        GameInformation_SetState(this, kStateGameStats);
        break;
    case kEntryLeaderboards:
    {
        const Profile* const owner = Owner(this);
        if (owner && (owner->multiplayerPrivilege == kPrivilegeGranted || owner->multiplayerPrivilege == kPrivilegeDenied))
        {
            XuiList_SetCurrentItem(worldToolBar->object, 0);
            GameInformation_SetState(this, kStateLeaderboardSelect);
        }
        else
        {
            GameInformation_ShowNotConnectedMessage(this);
        }
        break;
    }
    case kEntryAchievements:
        if (g_session.hasFirstPlayer)
        {
            const Profile* const owner = Owner(this);
            if (owner && !owner->isAI && !owner->isSignedOut && !owner->isGuest)
                XamShowAchievementsUI(userIndex);
        }
        break;
    case kEntryCredits:
    {
        AssetId script = 0;
        NamedAssets_Find("creditsscript", &script);
        Level_LoadScene(&script, 0);
        startedCredits = 1;
        break;
    }
    default:
        break;
    }
    PlaySound(kSelectSound);
    return 1;
}

int32_t GameInformation_OnGraphicsPress(GameInformation* scene, void* source)
{
    if (source == scene->backButton)
    {
        GameInformation_GoBackInGraphics(scene);
        return 1;
    }
    // On the mods' page they turn the pause menu's page, which gets the presses that nothing here takes.
    if (scene->graphicsPage == GraphicsPage::Mods && (source == scene->leftButton || source == scene->rightButton))
        return 0;
    int32_t direction = 0;
    if (source == scene->leftButton)
    {
        direction = -1;
    }
    else if (source == scene->rightButton)
    {
        direction = 1;
    }
    else if ((source == scene->menuListHandle || source == scene->aButton) && scene->lastSelectFrame != g_frameCount)
    {
        direction = 1;
        scene->lastSelectFrame = g_frameCount;
    }
    const GraphicsPage page = scene->graphicsPage;
    const int32_t index = XuiList_GetCurrentItem(scene->menuListHandle);
    if (!direction || index < 0 || index >= GraphicsOptions_Count(page) || scene->wantedGraphicsPage != page)
        return 1;
    if (GraphicsOptions_OpensRtx(page, index))
    {
        if (source != scene->leftButton)
            scene->wantedGraphicsPage = GraphicsPage::Rtx;
        return 1;
    }

    GraphicsOptions_Step(page, index, direction);
    const XuiClassList* const menu =
        ListFromHandle(scene->menuListHandle, g_infoMenuListClass, g_infoMenuListBaseClass, u"GameInformationMenuList");
    for (int32_t row = 0; row < GraphicsOptions_Count(page); ++row) // all, as an option can change what others say
    {
        char16_t text[kTextSize] = {};
        GraphicsOptions_GetText(page, row, text, kTextSize);
        GameListItem* const item = menu->Item(row);
        ListItem_SetText(item, 0, text);
        if (void* const control = XuiList_GetItemControl(scene->menuListHandle, row))
            XuiControlSetText(control, item->columns[0].text);
    }
    PlaySound(kMoveSound);
    return 1;
}

void GameInformation_GoBackInGraphics(GameInformation* scene)
{
    if (scene->graphicsPage == GraphicsPage::Rtx)
        scene->wantedGraphicsPage = GraphicsPage::Options;
    else
        scene->wantsBack = 1;
}

// The list's items change here and not at the press, which comes from inside the list.
static void TurnGraphicsPage(GameInformation* scene)
{
    const GraphicsPage page = scene->wantedGraphicsPage;
    const bool isRtx = page == GraphicsPage::Rtx;
    scene->graphicsPage = page;
    auto* const menu = static_cast<GameInformationMenuList*>(
        ListFromHandle(scene->menuListHandle, g_infoMenuListClass, g_infoMenuListBaseClass, u"GameInformationMenuList"));
    DeleteAllItems(menu);
    menu->graphicsPage = page;
    menu->itemCount = GraphicsOptions_Count(page);
    XuiClassList_InsertItemsAtTop(menu, menu->itemCount);
    XuiList_SetCurrentItemInView(menu->object, isRtx ? 0 : GraphicsOptions_Count(page) - 1); // back on the row it was opened from
    XuiTextElement_SetText(scene->titleText, GraphicsOptions_Title(page));
    PlaySound(isRtx ? kSelectSound : kBackSound);
}

void GameInformation_LeaveGraphics(GameInformation* scene)
{
    XuiSend_XM_CONTROL_SET_ENABLE(scene->menuControl, 1);
    XuiTextElement_SetText(scene->titleText, scene->openingTitle);
}

// 0x82561B98
void GameInformation_SetState(GameInformation* scene, uint32_t state)
{
    switch (scene->currentPage)
    {
    case kStateLeaderboardSelect:
        XuiElementSetShow(scene->leaderboardsListHandle, 0);
        ShowAndEnable(scene->worldToolBarHandle, 0);
        break;
    case kStateLeaderboardView:
        XuiElementSetShow(scene->leaderboardHandle, 0);
        XuiElementSetShow(scene->subtitleText, 0);
        XuiElementSetShow(scene->subtitleBackdrop, 0);
        XuiElementSetShow(scene->subSubtitleText, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->yButton, 0);
        XuiElementSetShow(scene->leaderboardErrorText, 0);
        XuiElementSetShow(scene->boardHiddenElement, 1);
        break;
    case kStateGameStats:
        XuiElementSetShow(scene->gameStatsListHandle, 0);
        ShowAndEnable(scene->worldToolBarHandle, 0);
        break;
    case kStateDetailedStats:
        XuiElementSetShow(scene->detailedStatsListHandle, 0);
        ShowAndEnable(scene->worldToolBarHandle, 0);
        break;
    case kStateShowdownTownStats:
        XuiElementSetShow(scene->townStatsListHandle, 0);
        ShowAndEnable(scene->worldToolBarHandle, 0);
        break;
    case kStateMenu:
        XuiElementSetShow(scene->menuListHandle, 0);
        break;
    default:
        break;
    }

    switch (state)
    {
    case kStateLeaderboardSelect:
        GameInformation_EnterLeaderboardSelect(scene);
        break;
    case kStateLeaderboardView:
        GameInformation_EnterLeaderboardView(scene);
        break;
    case kStateGameStats:
        GameInformation_EnterGameStats(scene);
        break;
    case kStateDetailedStats:
        GameInformation_EnterDetailedStats(scene);
        break;
    case kStateShowdownTownStats:
        GameInformation_EnterShowdownTownStats(scene);
        break;
    case kStateMenu:
    {
        const uint32_t old = scene->currentPage;
        if (old == kStateLeaderboardSelect || old == kStateGameStats || old == kStateLeaderboardView)
        {
            XuiElementSetShow(scene->menuListHandle, 1);
            XuiElement_FocusForUser(scene->menuListHandle, scene->userIndex);
            ShowAndEnable(scene->menuControl, 1);
            XuiTextElement_SetText(scene->titleText, scene->openingTitle);
        }
        XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 0);
        XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 0);
        SetLabels(scene, "select", scene->backLabelKey, "", "");
        break;
    }
    default:
        break;
    }
    scene->currentPage = state;
}

// 0x82561DA8. The Xbox lets the text run to 2048 characters in its 256.
void GameInformation_ShowNotConnectedMessage(GameInformation* scene)
{
    char16_t text[kTextSize] = {};
    Profile* const owner = Owner(scene);
    GameText_GetFrontEnd("leaderboards_notconnected", text, kTextSize, 1);
    scene->pageBeforeBox = scene->currentPage;
    MessageBox_ShowOneButton(owner, g_uiWorld, text, "ok", GameInformation_OnNotConnectedClosed, scene);
    scene->showsNotConnected = 1;
    XuiSend_XM_CONTROL_SET_ENABLE(scene->menuControl, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 0);
}

// 0x82561EA0
bool GameInformation_OnNotConnectedClosed(void* data, Profile*)
{
    auto* const scene = static_cast<GameInformation*>(data);
    scene->currentPage = scene->pageBeforeBox;
    XuiSend_XM_CONTROL_SET_ENABLE(scene->menuControl, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 1);
    scene->showsNotConnected = 0;
    return true;
}

// 0x82561F10. The world's challenges, for the world the bar has current.
void GameInformation_EnterDetailedStats(GameInformation* scene)
{
    ShowAndEnable(scene->worldToolBarHandle, 1);
    TrophyThomas_ListChallenges_BuildRows(scene->detailedStatsList);
    XuiElementSetShow(scene->detailedStatsListHandle, 1);
    XuiElement_FocusForUser(scene->detailedStatsListHandle, scene->userIndex);
    TrophyThomas_ListChallenges* const list = scene->detailedStatsList;
    list->world = XuiList_GetCurrentItem(scene->worldToolBarHandle);
    DeleteAllItems(list);
    TrophyThomas_ListChallenges_BuildRows(list);
    XuiList_SetCurrentItem(list->object, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 1);
    SetLabels(scene, "", "back", "", "");
}

// 0x82562028
void GameInformation_EnterShowdownTownStats(GameInformation* scene)
{
    constexpr int32_t kRows = 4;
    ShowAndEnable(scene->worldToolBarHandle, 1);
    XuiElementSetShow(scene->townStatsListHandle, 1);
    XuiElement_FocusForUser(scene->townStatsListHandle, scene->userIndex);
    ShowdownTownDetailedStatsList* const list = scene->townStatsList;
    DeleteAllItems(list);
    list->itemCount = kRows;
    XuiClassList_InsertItemsAtTop(list, kRows);
    XuiList_SetCurrentItem(list->object, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 1);
    SetLabels(scene, "", "back", "", "");
}

// 0x82562138. The board reads as the player; the Xbox doesn't check the player is there.
void GameInformation_EnterLeaderboardView(GameInformation* scene)
{
    Leaderboard* const board = scene->leaderboard;
    board->pad = scene->userIndex;
    board->playerXuid = Owner(scene)->xuid;
    board->noEntriesText = scene->leaderboardErrorText;
    board->filterText = scene->subSubtitleText;
    board->buttonBarScene = scene->buttonBarSceneId;
    XuiElementSetShow(scene->leaderboardHandle, 1);
    XuiElement_FocusForUser(scene->leaderboardHandle, kAnyUser);
    XuiElementSetShow(scene->boardHiddenElement, 0);
    XuiElementSetShow(scene->subtitleText, 1);
    XuiElementSetShow(scene->subtitleBackdrop, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->yButton, 1);
    ShowAndEnable(scene->menuControl, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 0);
    XuiList_GetCurrentItem(scene->leaderboardsList->object);
    GameInformation_SetLeaderboardHeaderText(scene, scene->leaderboardsList->world);
}

// 0x82562250. While a read runs, only B goes back, dropping the reads still queued.
int32_t GameInformation_OnLeaderboardViewPress(GameInformation* scene, void* source)
{
    Leaderboard* const board = scene->leaderboard;
    if (board->state == kBoardIdle)
    {
        if (source == scene->leaderboardHandle || source == scene->aButton)
        {
            Leaderboard_ShowSelectedGamerCard(board, scene->userIndex);
            PlaySound(kSelectSound);
        }
        else if (source == scene->backButton)
        {
            GameInformation_SetState(scene, kStateLeaderboardSelect);
            PlaySound(kBackSound);
        }
        else if (source == scene->yButton)
        {
            Leaderboard_DownloadSelectedReplay(board);
        }
        else if (source == scene->xButton)
        {
            // X steps what's read: the top, around the player, the friends.
            XuiElementSetShow(scene->leaderboardErrorText, 0);
            if (board->readMode == kReadTop)
                board->readMode = kReadAround;
            else if (board->readMode == kReadAround)
                board->readMode = kReadFriends;
            else if (board->readMode == kReadFriends)
                board->readMode = kReadTop;
            Leaderboard_SelectBoard(board, board->world, board->act, board->challenge, true);
            if (board->filterText)
                XuiElementSetShow(board->filterText, 0);
            PlaySound(kSelectSound);
        }
        return 1;
    }

    if (board->state == kBoardReading && source == scene->backButton)
    {
        GameInformation_SetState(scene, kStateLeaderboardSelect);
        board->state = kBoardIdle;
        if (board->friendsReadRunning)
        {
            StatsReadQueue_RemoveRequest(StatsReadQueue_GetInstance(), board->friendsReadId);
            board->friendsReadRunning = 0;
        }
        if (board->aroundReadRunning)
        {
            StatsReadQueue_RemoveRequest(StatsReadQueue_GetInstance(), board->aroundReadId);
            board->aroundReadRunning = 0;
        }
        if (board->topReadRunning)
        {
            StatsReadQueue_RemoveRequest(StatsReadQueue_GetInstance(), board->topReadId);
            board->topReadRunning = 0;
        }
    }
    return 1;
}

// 0x825623F0
void GameInformation_EnterLeaderboardSelect(GameInformation* scene)
{
    XuiElementSetShow(scene->leaderboardsListHandle, 1);
    XuiElement_FocusForUser(scene->leaderboardsListHandle, scene->userIndex);
    ShowAndEnable(scene->worldToolBarHandle, 1);
    XuiElementSetShow(scene->menuControl, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->menuControl, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 1);
    SetLabels(scene, "select", "back", "", "");
    WorldToolBar* const bar = scene->worldToolBar;
    WorldToolBar_SetWorldsOnly(bar, 1);
    XuiList_SetCurrentItem(bar->object, ToolBarIndex(bar, scene->leaderboardWorld));
    scene->leaderboardsList->world = scene->leaderboardWorld;
    LeaderboardSelectionList_Rebuild(scene->leaderboardsList);
    GameInformation_SetLeaderboardHeaderText(scene, scene->leaderboardWorld);
}

// 0x82562518. A opens an unlocked challenge's board; left and right step the world.
int32_t GameInformation_OnLeaderboardSelectPress(GameInformation* scene, void* source)
{
    LeaderboardSelectionList* const list = scene->leaderboardsList;
    if (source == scene->leaderboardsListHandle || source == scene->aButton)
    {
        const LeaderboardSelectionEntry& entry = list->entries[XuiList_GetCurrentItem(list->object)];
        const int32_t world = list->world;
        const int32_t first = kWorldFirstActFlags[world];
        const int32_t act = entry.act;
        const int32_t challenge = entry.challenge;
        if (first && FlagSet(static_cast<uint32_t>(first + act)))
        {
            GameInformation_SetState(scene, kStateLeaderboardView);
            scene->leaderboard->readMode = kReadTop;
            Leaderboard_SelectBoard(scene->leaderboard, world, act, challenge, true);
            XuiTextElement_SetText(scene->subtitleText, g_worldChallenges[world]->acts[act].challenges[challenge].name);
            PlaySound(kSelectSound);
        }
        else
        {
            PlaySound(kCantSound);
        }
        return 1;
    }
    if (source == scene->backButton)
    {
        XuiList_SetCurrentItem(scene->worldToolBarHandle, 0);
        list->world = kFirstWorld;
        LeaderboardSelectionList_Rebuild(list);
        GameInformation_SetState(scene, kStateMenu);
        PlaySound(kBackSound);
        return 1;
    }

    int32_t step = 0;
    if (source == scene->leftButton)
        step = -1;
    else if (source == scene->rightButton)
        step = 1;
    else
        return 1;
    PlaySound(kMoveSound);
    const int32_t world = LeaderboardSelectionList_StepWorld(list, step);
    XuiList_SetCurrentItem(scene->worldToolBar->object, ToolBarIndex(scene->worldToolBar, world));
    XuiList_GetCurrentItem(list->object);
    scene->leaderboardWorld = list->world;
    GameInformation_SetLeaderboardHeaderText(scene, scene->leaderboardWorld);
    return 1;
}

// 0x82562700. The totals and Showdown Town always show their title; a world once its flag is set.
void GameInformation_SetStatsHeaderText(GameInformation* scene, int32_t page)
{
    char16_t text[kTextSize];
    const char16_t* shown = u"???";
    if (FlagSet(kStatsPageFlags[page]) || page <= kShowdownTown)
    {
        GameText_GetFrontEnd(kStatsTitles[page], text, kTextSize, 1);
        shown = text;
    }
    XuiTextElement_SetText(scene->titleText, shown);
}

// 0x825627A8. Gated by the same flags as the stats pages.
void GameInformation_SetLeaderboardHeaderText(GameInformation* scene, int32_t world)
{
    char16_t text[kTextSize];
    const char16_t* shown = u"???";
    if (FlagSet(kStatsPageFlags[world]))
    {
        GameText_GetFrontEnd(kLeaderboardTitles[world], text, kTextSize, 1);
        shown = text;
    }
    XuiTextElement_SetText(scene->titleText, shown);
}

// 0x82562848
void GameInformation_EnterGameStats(GameInformation* scene)
{
    XuiElementSetShow(scene->gameStatsListHandle, 1);
    GameStatsList_Rebuild(scene->gameStatsList);
    ShowAndEnable(scene->worldToolBarHandle, 1);
    ShowAndEnable(scene->menuControl, 0);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->aButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->leftButton, 1);
    XuiSend_XM_CONTROL_SET_ENABLE(scene->rightButton, 1);
    WorldToolBar_SetWorldsOnly(scene->worldToolBar, 0);
    XuiList_SetCurrentItem(scene->worldToolBarHandle, scene->statsPage);
    SetLabels(scene, scene->statsPage ? "detailedstatistics" : "", "back", "", "");
    GameInformation_SetStatsHeaderText(scene, scene->statsPage);
}

// 0x82562958. Left and right step the page; A opens a page's details, past the totals.
int32_t GameInformation_OnGameStatsPress(GameInformation* scene, void* source)
{
    if (source == scene->backButton)
    {
        XuiList_SetCurrentItem(scene->worldToolBarHandle, 0);
        GameInformation_SetState(scene, kStateMenu);
        PlaySound(kBackSound);
        return 1;
    }

    if (source == scene->leftButton || source == scene->rightButton)
    {
        const int32_t last = DlcInstalled() ? kDlcWorld : kLastWorld;
        int32_t page = scene->statsPage;
        if (source == scene->leftButton && page > 0)
            --page;
        else if (source == scene->rightButton && page < last)
            ++page;
        if (page != scene->statsPage)
        {
            scene->statsPage = page;
            scene->gameStatsList->statsPage = page;
            GameStatsList_Rebuild(scene->gameStatsList);
        }
        XuiList_SetCurrentItem(scene->worldToolBarHandle, scene->statsPage);
        GameInformation_SetStatsHeaderText(scene, scene->statsPage);
        PlaySound(kMoveSound);
        return 1;
    }

    if (source == scene->aButton && scene->statsPage)
    {
        GameInformation_SetState(scene, scene->statsPage == kShowdownTown ? kStateShowdownTownStats : kStateDetailedStats);
        PlaySound(kSelectSound);
    }
    return 1;
}

// 0x82562AA8. The Xbox checks the leaderboard selection's isMovingCurrent on the detailed page, not that page's list.
int32_t GameInformation_OnSelectionChanged(GameInformation* scene, void* source, const int32_t* data,
                                            int32_t* handled)
{
    switch (scene->currentPage)
    {
    case kStateLeaderboardSelect:
        if (source == scene->leaderboardsListHandle && XuiClassList_MoveToEnabledItem(scene->leaderboardsList, data) && !scene->leaderboardsList->isMovingCurrent)
            PlaySound(kMoveSound);
        break;
    case kStateLeaderboardView:
        if (source == scene->leaderboardHandle)
        {
            Leaderboard_SelectRowOrLoadPage(scene->leaderboard, data[0]);
            PlaySound(kMoveSound);
        }
        if (!scene->hadSelectionChange)
            scene->hadSelectionChange = 1;
        break;
    case kStateGameStats:
        if (source == scene->worldToolBarHandle)
            ButtonBar_SetALabel(scene->buttonBarSceneId, XuiList_GetCurrentItem(scene->worldToolBarHandle) ? "detailedstatistics" : "");
        break;
    case kStateDetailedStats:
        if (source == scene->detailedStatsListHandle)
        {
            if (XuiClassList_MoveToEnabledItem(scene->detailedStatsList, data) && !scene->leaderboardsList->isMovingCurrent)
                PlaySound(kMoveSound);
            TrophyThomas_ListChallenges_RefreshAllIcons(scene->detailedStatsList);
        }
        break;
    case kStateShowdownTownStats:
        if (source == scene->townStatsListHandle)
            PlaySound(kMoveSound);
        break;
    default:
        if (source == scene->menuListHandle)
        {
            PlaySound(kMoveSound);
            *handled = 1;
        }
        break;
    }
    return 0;
}

// 0x82562C50. Goes back to the menu once a board's error box closes, and keeps a replay downloading.
void GameInformation::Update(float)
{
    if (showsGraphics && graphicsPage != wantedGraphicsPage)
        TurnGraphicsPage(this);
    if (currentPage != kStateLeaderboardView)
        return;
    if (leaderboard->state == kBoardErrorClosed)
        GameInformation_SetState(this, kStateMenu);
    else if (leaderboard->isDownloading)
        Leaderboard_UpdateReplayDownload(leaderboard);
}

// 0x82562C90 is the deleting form: the base's destructor, then Mem_Free.
GameInformationMenuList::~GameInformationMenuList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t GameInformationMenuList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82562CE8. The entry's text, and its icon in column 1.
int32_t GameInformationMenuList::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    if (showsGraphics)
    {
        GraphicsOptions_GetText(graphicsPage, index, text, kTextSize);
        ListItem_SetText(item, 0, text);
        return 1;
    }
    SetRowHeader(item, kMenuRows[g_infoMenuEntries[index]], 1, text);
    return 1;
}

// 0x82CC58A8. Shared by the lists that keep their count at 0x1C.
int32_t GameInformationMenuList::GetItemCount()
{
    return itemCount;
}

// 0x82562DD0
void GameInformation_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"GameInformation";
    info.baseName = u"XuiScene";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = GameInformation_CreateInstance;
    info.destroy = XuiCppScene_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_gameInformationClass = XuiFindClass(u"GameInformation");
    g_gameInformationBaseClass = XuiFindClass(u"XuiScene");

    info = XuiClassInfo{};
    info.name = u"GameInformationMenuList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = GameInformationMenuList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_infoMenuListClass = XuiFindClass(u"GameInformationMenuList");
    g_infoMenuListBaseClass = XuiFindClass(u"XuiList");
}

// 0x82562F00
int32_t GameStatsList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new GameStatsList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82562F80
int32_t ShowdownTownDetailedStatsList_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new ShowdownTownDetailedStatsList();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82563000 is the deleting form: the base's destructor, then Mem_Free.
GameStatsList::~GameStatsList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t GameStatsList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82563058. Showdown Town's page has a row more.
void GameStatsList_Rebuild(GameStatsList* list)
{
    DeleteAllItems(list);
    list->itemCount = list->statsPage == kShowdownTown ? 7 : 6;
    XuiClassList_InsertItemsAtTop(list, list->itemCount);
    XuiList_SetCurrentItem(list->object, 0);
}

// 0x825630E8
int32_t GameStatsList::FillItem(int32_t index, GameListItem* item)
{
    if (statsPage == 0)
        GameStatsList_FillOverallItem(index, item);
    else if (statsPage == kShowdownTown)
        GameStatsList_FillShowdownTownItem(index, item);
    else
        GameStatsList_FillWorldItem(this, index, item);
    return 1;
}

// 0x82CC58A8, shared
int32_t GameStatsList::GetItemCount()
{
    return itemCount;
}

// 0x82563140. A world's jiggies, jinjos, notes, tokens and time against its totals; "??" until its flag is set.
void GameStatsList_FillWorldItem(GameStatsList* list, int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    SetRowHeader(item, kWorldRows[index], 0, text);
    const int32_t world = list->statsPage;
    const WorldChallenges* const challenges = g_worldChallenges[world];
    const WorldInfo& info = g_worldInfo[world];
    if (!FlagSet(kStatsPageFlags[world]))
    {
        if (index == 5)
            WString_Printf(text, kTextSize, u"(%s:%s:%s)", u"??", u"??", u"??");
        else
            WString_Printf(text, kTextSize, u"(%s/%s)", u"??", u"??");
        ListItem_SetText(item, 1, text);
        return;
    }

    switch (index)
    {
    case 0:
        SetCount(item, text, GameStatsList_CountWonJiggies(world), challenges->jiggyTotal);
        break;
    case 1:
        SetCount(item, text, GameStatsList_CountBankedJiggies(world), challenges->jiggyTotal);
        break;
    case 2:
        SetCount(item, text, GameStatsList_CountCompletedJinjoGames(world), challenges->extraCount);
        break;
    case 3:
        SetCount(item, text, Counter(static_cast<int32_t>(info.notesCounter)), info.noteCount);
        break;
    case 4:
        SetCount(item, text, GameStatsList_CountWonTTTokens(world), challenges->jiggyTotal);
        break;
    case 5:
        SetTime(item, text, static_cast<uint32_t>(Counter(static_cast<int32_t>(info.playTimeCounter))));
        break;
    default:
        ListItem_SetText(item, 1, text);
        break;
    }
}

// 0x82563390. Showdown Town's jiggies, notes, jinjos, minjos, crates and time.
void GameStatsList_FillShowdownTownItem(int32_t index, GameListItem* item)
{
    constexpr int32_t kJinjoFlagSet = 2;
    constexpr uint32_t kFirstCrateFlag = 1462;
    constexpr uint32_t kCrateFlags = 70;
    constexpr uint32_t kFirstExtraCrateFlag = 1657;
    constexpr uint32_t kExtraCrateFlags = 7;
    char16_t text[kTextSize] = {};
    SetRowHeader(item, kShowdownTownRows[index], 0, text);
    switch (index)
    {
    case 0:
        SetCount(item, text, ShowdownTownJiggiesWon(), kShowdownJiggies);
        break;
    case 1:
        SetCount(item, text, GameStatsList_CountBankedJiggies(kShowdownTown), kShowdownJiggies);
        break;
    case 2:
        SetCount(item, text, Counter(kCounterShowdownNotes), kShowdownNotes);
        break;
    case 3:
    {
        int32_t released = 0;
        for (int32_t i = 0; i < kShowdownJinjos; ++i)
        {
            if (Player_IsProgressFlagSet(g_session.players[0], kJinjoFlagSet, static_cast<uint32_t>(i)))
                ++released;
        }
        SetCount(item, text, released, kShowdownJinjos);
        break;
    }
    case 4:
    {
        // Three bits a minjo: neither none nor all of them.
        const uint32_t bits = static_cast<uint32_t>(Counter(kCounterJinjoBits));
        int32_t imprisoned = 0;
        for (uint32_t shift = 0; shift < 18; shift += 3)
        {
            const uint32_t state = (bits >> shift) & 7;
            if (state != 7 && state != 0)
                ++imprisoned;
        }
        SetCount(item, text, imprisoned, kShowdownJinjos);
        break;
    }
    case 5:
    {
        // The Xbox counts 77 flags against 57.
        int32_t returned = 0;
        for (uint32_t i = 0; i < kCrateFlags; ++i)
        {
            if (FlagSet(kFirstCrateFlag + i))
                ++returned;
        }
        for (uint32_t i = 0; i < kExtraCrateFlags; ++i)
        {
            if (FlagSet(kFirstExtraCrateFlag + i))
                ++returned;
        }
        SetCount(item, text, returned, kShowdownCrates);
        break;
    }
    case 6:
        SetTime(item, text, static_cast<uint32_t>(Counter(kCounterShowdownTime)));
        break;
    default:
        ListItem_SetText(item, 1, text);
        break;
    }
}

// 0x82563648. The game's totals: Showdown Town and the six worlds, and the DLC world's time.
void GameStatsList_FillOverallItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    SetRowHeader(item, kWorldRows[index], 0, text);
    int32_t jiggies = kShowdownJiggies;
    for (int32_t world = kFirstWorld; world <= kLastWorld; ++world)
        jiggies += g_worldChallenges[world]->jiggyTotal;
    switch (index)
    {
    case 0:
    {
        int32_t won = ShowdownTownJiggiesWon();
        for (int32_t world = kFirstWorld; world <= kLastWorld; ++world)
            won += GameStatsList_CountWonJiggies(world);
        SetCount(item, text, won, jiggies);
        break;
    }
    case 1:
        SetCount(item, text, Counter(kCounterJiggiesBanked), jiggies);
        break;
    case 2:
    {
        int32_t total = 0;
        int32_t completed = 0;
        for (int32_t world = kFirstWorld; world <= kLastWorld; ++world)
        {
            total += g_worldChallenges[world]->extraCount;
            completed += GameStatsList_CountCompletedJinjoGames(world);
        }
        SetCount(item, text, completed, total);
        break;
    }
    case 3:
    {
        int32_t total = kShowdownNotes;
        int32_t notes = Counter(kCounterShowdownNotes);
        for (int32_t world = kFirstWorld; world <= kLastWorld; ++world)
        {
            total += g_worldInfo[world].noteCount;
            notes += Counter(static_cast<int32_t>(g_worldInfo[world].notesCounter));
        }
        SetCount(item, text, notes, total);
        break;
    }
    case 4:
        SetCount(item, text, Counter(kCounterTTTokens), jiggies - kShowdownJiggies);
        break;
    case 5:
    {
        uint32_t ms = static_cast<uint32_t>(Counter(kCounterShowdownTime));
        for (int32_t world = kFirstWorld; world <= kDlcWorld; ++world)
            ms += static_cast<uint32_t>(Counter(static_cast<int32_t>(g_worldInfo[world].playTimeCounter)));
        SetTime(item, text, ms);
        break;
    }
    default:
        ListItem_SetText(item, 1, text);
        break;
    }
}

// 0x82563940 is the deleting form: the base's destructor, then Mem_Free.
ShowdownTownDetailedStatsList::~ShowdownTownDetailedStatsList() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t ShowdownTownDetailedStatsList::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82563998. Showdown Town's jiggies by where they were won.
int32_t ShowdownTownDetailedStatsList::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kTextSize] = {};
    SetRowHeader(item, kShowdownTownDetailedRows[index], 0, text);
    switch (index)
    {
    case 0:
        SetCount(item, text, GameStatsList_CountTTJiggies(), 24);
        break;
    case 1:
        SetCount(item, text, GameStatsList_CountJollyDodgerJiggies(), 5);
        break;
    case 2:
        SetCount(item, text, GameStatsList_CountTamperedJiggies(), 5);
        break;
    case 3:
        SetCount(item, text, ShowdownTownJiggiesWon(), kShowdownJiggies);
        break;
    default:
        ListItem_SetText(item, 1, text);
        break;
    }
    return 1;
}

// 0x82CC58A8, shared
int32_t ShowdownTownDetailedStatsList::GetItemCount()
{
    return itemCount;
}

// 0x82563AD0
void GameStatsList_RegisterClasses()
{
    XuiClassInfo info{};
    info.name = u"GameStatsList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = GameStatsList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    void* handle = nullptr;
    XuiRegisterClass(&info, &handle);
    g_gameStatsListClass = XuiFindClass(u"GameStatsList");
    g_gameStatsListBaseClass = XuiFindClass(u"XuiList");

    info = XuiClassInfo{};
    info.name = u"ShowdownTownDetailedStatsList";
    info.baseName = u"XuiList";
    info.objectProc = XuiCpp_ObjectProc;
    info.create = ShowdownTownDetailedStatsList_CreateInstance;
    info.destroy = XuiCppList_DestroyInstance;
    XuiRegisterClass(&info, &handle);
    g_townStatsListClass = XuiFindClass(u"ShowdownTownDetailedStatsList");
    g_townStatsListBaseClass = XuiFindClass(u"XuiList");
}

// 0x824A2060
int32_t GameStatsList_CountWonTTTokens(int32_t world)
{
    const WorldChallenges* const challenges = g_worldChallenges[world];
    int32_t total = 0;
    for (int32_t act = 0; act < challenges->actCount; ++act)
    {
        const WorldChallengesAct& entry = challenges->acts[act];
        for (int32_t i = 0; i < entry.challengeCount; ++i)
        {
            if (FlagSet(static_cast<uint32_t>(entry.challenges[i].trophyFlag)))
                total += entry.challenges[i].jiggyCount;
        }
    }
    return total;
}

// 0x824A2110
int32_t GameStatsList_CountWonJiggies(int32_t world)
{
    const WorldChallenges* const challenges = g_worldChallenges[world];
    int32_t total = 0;
    for (int32_t act = 0; act < challenges->actCount; ++act)
    {
        const WorldChallengesAct& entry = challenges->acts[act];
        for (int32_t i = 0; i < entry.challengeCount; ++i)
        {
            if (FlagSet(static_cast<uint32_t>(entry.challenges[i].jiggyFlag)))
                total += entry.challenges[i].jiggyCount;
        }
    }
    return total;
}

// 0x824A21C0
int32_t GameStatsList_CountCompletedJinjoGames(int32_t world)
{
    const WorldChallenges* const challenges = g_worldChallenges[world];
    int32_t total = 0;
    for (int32_t act = 0; act < challenges->actCount; ++act)
    {
        const WorldChallengesAct& entry = challenges->acts[act];
        for (int32_t i = 0; i < entry.extraCount; ++i)
        {
            if (FlagSet(static_cast<uint32_t>(entry.extras[i].wonFlag)))
                ++total;
        }
    }
    return total;
}

// 0x824A2428
int32_t GameStatsList_CountTamperedJiggies()
{
    int32_t count = 0;
    for (uint32_t flag = 1716; flag < 1722; ++flag)
    {
        if (FlagSet(flag))
            ++count;
    }
    return count;
}

// 0x824A2478. Every world's but the DLC's, from those with acts.
int32_t GameStatsList_CountTTJiggies()
{
    int32_t total = 0;
    for (int32_t world = 0; world < 9; ++world)
    {
        if (world != kDlcWorld && g_worldChallenges[world] && g_worldChallenges[world]->actCount)
            total += GameStatsList_CountWonTTTokens(world);
    }
    return total / 4;
}

// 0x824A24E8
int32_t GameStatsList_CountJollyDodgerJiggies()
{
    int32_t count = 0;
    for (uint32_t flag = 1727; flag < 1732; ++flag)
    {
        if (FlagSet(flag))
            ++count;
    }
    return count;
}

// 0x824A2538. What's won less what's still to be banked: for Showdown Town, two counters' worth.
int32_t GameStatsList_CountBankedJiggies(int32_t world)
{
    if (world != kShowdownTown)
        return GameStatsList_CountWonJiggies(world) - Counter(static_cast<int32_t>(g_worldInfo[world].jiggiesWonCounter));
    return GameStatsList_CountTamperedJiggies() - Counter(kCounterTimeTrophies) - Counter(kCounterShowdownUnbanked) +
           GameStatsList_CountTTJiggies() + GameStatsList_CountJollyDodgerJiggies();
}

// 0x825A3720
int32_t WorldToolBar_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const bar = new WorldToolBar();
    if (!bar)
        return static_cast<int32_t>(0x8007000Eu);
    bar->object = object;
    *instance = bar;
    return 0;
}

// 0x825A37A0 is the deleting form: it clears the count, then the base's destructor and Mem_Free.
WorldToolBar::~WorldToolBar()
{
    itemCount = 0;
}

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t WorldToolBar::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x825A3800. The stats icon, Showdown Town's, then each world's "worldicon_" asset where there's one.
int32_t WorldToolBar::FillItem(int32_t index, GameListItem* item)
{
    const int32_t world = worldsOnly == 1 ? index + 2 : index;
    AssetId icon = 0;
    if (world == 0)
    {
        NamedAssets_Find("gameinfoviewstats", &icon);
    }
    else if (world == kShowdownTown)
    {
        NamedAssets_Find("worldicon_showdowntown", &icon);
    }
    else
    {
        char name[64];
        String_Printf(name, sizeof(name), "worldicon_%s", g_worldInfo[world].name);
        NamedAssets_Find(name, &icon);
    }
    if (icon)
        ListItem_SetImageAsset(item, 0, &icon);
    return 1;
}

// 0x82CC58A8, shared
int32_t WorldToolBar::GetItemCount()
{
    return itemCount;
}

// 0x825A38D0
void WorldToolBar_SetWorldsOnly(WorldToolBar* bar, int32_t mode)
{
    bar->worldsOnly = mode;
    DeleteAllItems(bar);
    if (bar->worldsOnly)
        bar->itemCount = DlcInstalled() ? 7 : 6;
    else
        bar->itemCount = DlcInstalled() ? 9 : 8;
    XuiClassList_InsertItemsAtTop(bar, bar->itemCount);
}
