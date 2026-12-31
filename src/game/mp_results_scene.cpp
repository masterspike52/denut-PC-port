#include "game/mp_results.h"

#include <string>

#include "core/array.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/content_albums.h"
#include "game/hud_indicators.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/live_challenges.h"
#include "game/live_session.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/mp_loading.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/pause.h"
#include "game/profiles.h"
#include "game/replay_recorder.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xam.h"
#include "libraries/xui.h"

MultiPlayerResults* g_multiplayerResults = nullptr;
uint64_t g_nextGameTime = 0;
uint32_t g_resultsButtonBar = kNoScene;
uint32_t g_unusedResultsBox = kNoScene; // 0x82D8B810
uint32_t g_noSpaceBox = kNoScene;
int32_t g_pickedReplay = -1;
uint32_t g_replayAlbumScene = kNoScene;
void* g_teamResultsListClass;
void* g_teamResultsListBaseClass;
void* g_playerResultsListClass;
void* g_playerResultsListBaseClass;
void* g_seriesPlayerResultsClass;
void* g_seriesPlayerResultsBaseClass;
void* g_seriesTeamResultsClass;
void* g_seriesTeamResultsBaseClass;

namespace
{
constexpr int32_t kResultsScene = 97;
constexpr int32_t kReplayAlbumScene = 31;
constexpr int32_t kResultsTable = 1;
constexpr int32_t kScoresTable = 2;
constexpr int32_t kLeagueTable = 3;
constexpr int32_t kNoPrompt = 6;
constexpr int32_t kPromptCount = 6;
constexpr int32_t kSides = 2;
constexpr int32_t kTeamGame = 1; // the results' sidePlaceRule in a team game
constexpr int32_t kTimeMode = 0;
constexpr int32_t kScoreMode = 1;
constexpr int32_t kBothMode = 2;
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kConnected = 5;
constexpr int32_t kBarA = 2;
constexpr int32_t kLeaveReason = 34;
constexpr int32_t kSelectSound = 0;
constexpr int32_t kBackSound = 1;
constexpr int32_t kFocusSound = 2;
constexpr int32_t kErrorSound = 5;
constexpr uint32_t kMessageNotify = 14;
constexpr int32_t kNotifyFocusMoved = 4;
constexpr uint64_t kPartyUpTime = 15000;   // milliseconds
constexpr uint32_t kSceneIdLimit = 0x6B0000; // ids from the scene table's last bucket on aren't closed as children
constexpr uint32_t kMsPerSecond = 1000;
constexpr int32_t kTextSize = 256;
constexpr int32_t kTitleSize = 64;
constexpr int32_t kReplayNameSize = 260;
constexpr int32_t kFillTextSize = 2048;
constexpr int32_t kKeySize = 32;
constexpr int32_t kTimeDecimals = 2;
constexpr uint32_t kReplaySaveKind = 3;
constexpr uint32_t kNoAsset = 0; // 0x82108278

// off_82D8B820: the party up prompt's keys.
constexpr const char* kPromptKeys[kPromptCount] = {"partyuppresstojoin",         "partyupwaitingforothers",
                                                   "partyupcalculatingnewparty", "partyupconnecting",
                                                   "partyupsuccess",             "partyupfailed"};

std::u16string Widen(const std::string& text)
{
    return std::u16string(text.begin(), text.end());
}

uint64_t NowMs()
{
    return SystemClock_GetInstance()->GetMilliseconds();
}

Profile* Owner(const UIScene* scene)
{
    return scene->userIndex == kSharedSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
}

bool InSeries()
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    return info->isSeries && info->isSeriesRunning;
}

// The frontend or active world's level script, else the current one.
const LevelScript* Script()
{
    GameWorld* const world = g_uiWorld ? g_uiWorld
                                                    : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
    if (!world)
        return Level_CurrentScript();
    // The Xbox reads a world with no level at offset 0x1D0.
    return world->level ? &world->level->script : nullptr;
}

bool ScriptPaused()
{
    const LevelScript* const script = Script();
    return script && script->isReplay;
}

// Only the frontend world's script counts here.
bool FrontendScriptPaused()
{
    GameWorld* const world = g_uiWorld;
    return world && world->level && world->level->script.isReplay;
}

void CloseBox(uint32_t& id)
{
    if (id == kNoScene)
        return;
    const uint32_t scene = id;
    App_CloseScene(g_app, &scene, 1);
    id = kNoScene;
}

// Closes the child scene, then the scene itself.
void CloseScene(MultiPlayerResults* scene)
{
    if (scene->childSceneId != kNoScene && (scene->childSceneId & 0xFFFF0000u) < kSceneIdLimit)
    {
        UIScene_Destroy(UIScene_FromObject(App_FindScene(scene->app, scene->childSceneId)), 1);
        scene->childSceneId = kNoScene;
    }
    App_CloseScene(scene->app, &scene->sceneId, 1);
}

void* ListInstance(void* object, void*& listClass, void*& baseClass, const char16_t* name)
{
    if (!listClass)
    {
        listClass = XuiFindClass(name);
        baseClass = XuiFindClass(u"XuiList");
    }
    void* instance = nullptr;
    XuiCpp_InstanceFromHandle(object, &instance);
    return instance;
}

void ShowPartyUpIcon(void* control, bool show)
{
    void* visual = nullptr;
    XuiControlGetVisual(control, &visual);
    void* icon = nullptr;
    XuiElementGetChildById(visual, u"partyUpIcon", &icon);
    XuiElementSetShow(icon, show);
}

// The row's player, by the series or else the game's results.
Profile* RowPlayer(const MultiPlayerResults_List* list, uint32_t index)
{
    if (list->seriesResults)
        return Profile_FindByKey(SeriesResults_GetPlayerByRank(list->seriesResults, index).playerId);
    if (list->gameResults)
        return Profile_FindByKey(MatchResults_GetResult(list->gameResults, index).playerId);
    return nullptr;
}

// Saves the game's replay under its challenge's names into the album's entry, or its first free one; a failed save
// says so to the scene's owner.
void SaveReplay(MultiPlayerResults* scene, ReplayAlbum* album, int32_t entry)
{
    const CurrentLiveChallenge* const game = Multiplayer_Get();
    if (!game)
        return;
    char16_t name[kReplayNameSize] = {};
    WString_Printf(name, kReplayNameSize, u"%ls - %ls", game->worldName.c_str(), game->gameName.c_str());
    if (!ReplayAlbum_SaveReplay(album, entry, name, 1, &kNoAsset, 0, kReplaySaveKind, MultiPlayerResults_OnReplaySaved,
                                nullptr))
        return;
    char16_t title[kTitleSize] = {};
    GameText_GetIngame("saving_failed_title", title, kTitleSize, 1);
    IngameView_ShowMsgBoxOneButton(Owner(scene), title, "replay_saving_done_button", nullptr, nullptr, 0, nullptr, nullptr);
}

void ShowGamercard(uint8_t user, const Profile* player)
{
    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    XamShowGamerCardUIForXUID(user, player->xuid);
}
} // namespace

// 0x825882C0, MultiPlayerResultsEntry_Init
MultiPlayerResultsEntry::MultiPlayerResultsEntry() = default;

// 0x82587F10
int32_t MultiPlayerResults_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerResults();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82587F90. A focus move plays the focus sound and goes no further.
int32_t MultiPlayerResults::ProcessMessage(XuiMessage* message)
{
    if (message->id != kMessageNotify ||
        static_cast<const XuiNotifyData*>(message->payload)->kind != kNotifyFocusMoved)
        return UIScene::ProcessMessage(message);
    Audio_PlayCueFromTable(g_frontendSounds, kFocusSound);
    message->isHandled = 0;
    return 0;
}

// 0x82588000
int32_t MultiPlayerTeamResults_List_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerTeamResults_List();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->showsPlace = 1;
    list->showsScore = 1;
    list->showsPlaceChange = 0;
    list->showsLastPoints = 0;
    list->showsName = 1;
    list->showsTime = 0;
    list->showsFinished = 0;
    list->showsSeriesPoints = 0;
    list->showsVoice = 0;
    list->showsTrueSkill = 0;
    list->showsPartyUp = 1;
    list->object = object;
    *instance = list;
    return 0;
}

// 0x825880A0. The showsName column shows in a Live ranked session.
int32_t MultiPlayerPlayerResults_List_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerPlayerResults_List();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->showsPlace = 1;
    list->showsScore = 1;
    list->showsPlaceChange = 0;
    list->showsLastPoints = 0;
    list->showsName = 1;
    list->showsTime = 1;
    list->showsFinished = 0;
    list->showsSeriesPoints = 0;
    list->showsVoice = 1;
    list->showsTrueSkill = g_slaveParty->state == kConnected && g_slaveParty->session->isRankedMatch;
    list->showsPartyUp = 1;
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82588170
int32_t MultiPlayerSeriesPlayerResults_List_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerSeriesPlayerResults_List();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->showsPlace = 1;
    list->showsScore = 1;
    list->showsPlaceChange = 1;
    list->showsLastPoints = 1;
    list->showsName = 1;
    list->showsTime = 0;
    list->showsFinished = 0;
    list->showsSeriesPoints = 0;
    list->showsVoice = 1;
    list->showsTrueSkill = 0;
    list->showsPartyUp = 0;
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82588218
int32_t MultiPlayerSeriesTeamResults_List_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const list = new MultiPlayerSeriesTeamResults_List();
    if (!list)
        return static_cast<int32_t>(0x8007000Eu);
    list->showsPlace = 1;
    list->showsScore = 1;
    list->showsPlaceChange = 1;
    list->showsLastPoints = 1;
    list->showsName = 1;
    list->showsTime = 0;
    list->showsFinished = 0;
    list->showsSeriesPoints = 0;
    list->showsVoice = 0;
    list->showsTrueSkill = 0;
    list->showsPartyUp = 0;
    list->object = object;
    *instance = list;
    return 0;
}

// 0x82588340
MultiPlayerResults::MultiPlayerResults() : UIScene(kResultsScene)
{
    g_multiplayerResults = this;
    g_pickedReplay = -1;
    g_replayAlbumScene = kNoScene;
}

// 0x82588430 is the deleting form: it forgets itself as the open results scene.
MultiPlayerResults::~MultiPlayerResults()
{
    g_multiplayerResults = nullptr;
}

// 0x82588498, MultiPlayerResults_CloseSubScenes. Forgets itself as the results scene and closes its bar and boxes.
void MultiPlayerResults::OnDestroy()
{
    const uint32_t id = sceneId;
    g_multiplayerResults = nullptr;
    MultiplayerResultsState* const prompts = MultiplayerResults_Get();
    if (id == prompts->sceneId)
        prompts->sceneId = kNoScene;
    CloseBox(g_resultsButtonBar);
    CloseBox(g_unusedResultsBox);
    CloseBox(g_noSpaceBox);
    if (g_replayAlbumScene != kNoScene)
    {
        App_CloseScene(g_app, &g_replayAlbumScene, 1);
        g_replayAlbumScene = kNoScene;
    }
}

// 0x82588588. Finds its elements and lists, opens its button bar unless the loading scene opened
// it, and shows the series' table or the game's, starting the countdown to the series' next game.
int32_t MultiPlayerResults::OnInit(const void* data)
{
    const auto* const params = static_cast<const ResultsSceneParams*>(data);
    XuiElementGetChildById(object, u"titleText", &titleText);
    XuiElementGetChildById(object, u"seriesResultsList", &seriesListElement);
    XuiElementGetChildById(object, u"teamSeriesResultsList", &teamSeriesListElement);
    XuiElementGetChildById(object, u"resultsList", &resultsListElement);
    XuiElementGetChildById(object, u"teamResultsList", &teamResultsListElement);
    XuiElementGetChildById(object, u"bButton", &bButton);
    XuiElementGetChildById(object, u"xButton", &xButton);
    XuiElementGetChildById(object, u"yButton", &yButton);
    XuiElementGetChildById(object, u"rightShoulderButton", &rightShoulderButton);
    XuiElementGetChildById(object, u"partyUpText", &partyUpText);
    XuiElementGetChildById(object, u"partyUpBackdrop", &partyUpBackdrop);
    XuiElementGetChildById(object, u"partyUpIcon", &partyUpIcon);
    XuiElementGetChildById(object, u"timeToNextGameGroup", &nextGameGroup);
    XuiElementGetChildById(nextGameGroup, u"text", &nextGameText);
    XuiElementGetChildById(nextGameGroup, u"clockDial", &nextGameDial);
    XuiElementSetShow(partyUpIcon, 0);
    usesSceneStacks = 1;

    playerList = static_cast<MultiPlayerPlayerResults_List*>(
        ListInstance(resultsListElement, g_playerResultsListClass, g_playerResultsListBaseClass, u"MultiPlayerPlayerResults_List"));
    teamList = static_cast<MultiPlayerTeamResults_List*>(
        ListInstance(teamResultsListElement, g_teamResultsListClass, g_teamResultsListBaseClass, u"MultiPlayerTeamResults_List"));
    seriesList = static_cast<MultiPlayerSeriesPlayerResults_List*>(
        ListInstance(seriesListElement, g_seriesPlayerResultsClass, g_seriesPlayerResultsBaseClass, u"MultiPlayerSeriesPlayerResults_List"));
    teamSeriesList = static_cast<MultiPlayerSeriesTeamResults_List*>(
        ListInstance(teamSeriesListElement, g_seriesTeamResultsClass, g_seriesTeamResultsBaseClass, u"MultiPlayerSeriesTeamResults_List"));

    fromLoading = params->fromLoading;
    partyUpPrompt = kNoPrompt;
    showsPartyUp = 0;
    XuiElementSetShow(partyUpText, 0);
    XuiTextElement_SetText(partyUpText, u"");
    XuiElementSetShow(partyUpBackdrop, showsPartyUp);
    owner = Owner(this);
    if (!fromLoading && g_resultsButtonBar == kNoScene && !ScriptPaused())
    {
        g_resultsButtonBar = ButtonBar_Open(owner, kBarA, 1);
        ButtonBar_SetAllLabels(g_resultsButtonBar, "", "", "", "", "", "", "");
    }

    const uint64_t now = NowMs();
    const uint32_t untilNext = g_liveGameTypes.nextGameSeconds * kMsPerSecond;
    if (params->isSeries)
    {
        gameResults = nullptr;
        seriesResults = params->seriesResults;
        MultiPlayerResults_SetTableMode(this, kLeagueTable);
    }
    else
    {
        seriesResults = nullptr;
        gameResults = params->gameResults;
        MultiPlayerResults_SetTableMode(this, kResultsTable);
        continuesSeries = InSeries();
        g_nextGameTime = now + untilNext;
    }
    XuiElementSetShow(nextGameGroup, 0);
    StatusDial_SetBandForValue(StatusDial_FromHandle(nextGameDial), static_cast<float>(untilNext) * 0.001f, true);

    char16_t text[kTextSize] = {};
    LocTextReader_Get(&g_multiplayerText, "results_timetillnextgame", text, kTextSize, 1);
    XuiTextElement_SetText(nextGameText, text);
    openTime = now;
    g_unusedResultsBox = kNoScene;
    g_noSpaceBox = kNoScene;
    return 1;
}

// 0x82588AB0. While the frontend's script is paused only the gamercard label is kept. Otherwise it
// leaves once asked, when the party's search ends or the series' countdown runs out, and labels its button bar.
void MultiPlayerResults::Update(float)
{
    if (FrontendScriptPaused())
    {
        if (!g_session.hasFirstPlayer)
            return;
        FullButtonMenu_SetXLabel(g_session.players[0], "");
        const MultiPlayerResults_List* const list = shownList;
        if (!list)
            return;
        const int32_t current = XuiList_GetCurrentItem(list->object);
        if (current < 0)
            return;
        const Profile* const player = RowPlayer(list, static_cast<uint32_t>(current));
        if (!player)
            return;
        Profile* const owner = g_session.players[0];
        if (!owner || g_isSignOutPending || owner->profileViewingPrivilege || !owner->multiplayerPrivilege || !Profile_HasGamercard(player))
            return;
        FullButtonMenu_SetXLabel(owner, "mpfrontend_gamercard");
        return;
    }

    if (fromLoading)
    {
        wantsLeave = !InSeries();
    }
    else
    {
        bool searchDone = false;
        if (g_partyParty->state == kConnected)
        {
            const MatchmakingState* const search = UIManager_Get()->matchmaking;
            searchDone = search->manager->party->state == kConnected && MultiplayerPrompts_GetHostMachineMMState(search);
        }
        wantsLeave = wantsLeave || searchDone;
        if (searchDone)
            continuesSeries = 0;
        const uint64_t now = NowMs();
        const MultiplayerResultsState* const prompts = MultiplayerResults_Get();
        if (InSeries() && prompts->isSeries &&
            static_cast<uint32_t>(MultiplayerResults_Get()->seriesResults->finishedRounds) <
                static_cast<uint32_t>(Multiplayer_GetInfo()->seriesGames))
        {
            XuiElementSetShow(nextGameGroup, 1);
            const uint64_t left = g_nextGameTime > now ? g_nextGameTime - now : 0;
            StatusDial* const dial = StatusDial_FromHandle(nextGameDial);
            StatusDial_ValueToNeedle(dial, static_cast<float>(left) * 0.001f, &dial->targetNeedle);
            wantsLeave = wantsLeave || left == 0;
        }
    }
    if (wantsLeave)
    {
        MultiPlayerResults_LeaveOrContinue(this);
        wantsLeave = 0;
    }
    if (isLeaving)
        return;
    if (!fromLoading && !Transitions_IsIdle())
    {
        CloseScene(this);
        return;
    }

    if (seriesList)
        seriesList->OnUpdate();
    if (teamList)
        teamList->OnUpdate();
    if (g_resultsButtonBar != kNoScene)
    {
        ButtonBarLabels labels;
        ButtonBarLabels_Clear(&labels);
        if (shownList)
            MultiPlayerResults_AddGamercardButtonLabels(this, &labels);
        const uint64_t elapsed = NowMs() - openTime;
        const bool partyUp = UIManager_Get()->partyMove->offersPartyUp;
        const bool joining = partyUp && UIManager_Get()->partyMove->wantsPartyUp;
        const uint32_t autoContinue = g_liveGameTypes.autoContinueSeconds * kMsPerSecond;
        bool canContinue = true;
        if (shownTable != kLeagueTable)
        {
            const bool alone = g_partyParty->state != kConnected || MultiplayerSession_CountPresentMachines(g_partyParty) <= 1;
            canContinue = !(partyUp && joining) && (alone || elapsed > autoContinue);
        }
        offersContinue = canContinue;
        if (canContinue)
            labels.a = "continue";
        Profile* const first = g_session.players[0];
        if (LevelScript_CanSaveReplay(Script()) && g_session.hasFirstPlayer && !first->isGuest && !first->isSignedOut &&
            Profile_IsContentDeviceReady(first) && shownTable != kLeagueTable && XuiControlIsEnabled(bButton))
            labels.b = "mpfrontend_savereplay";
        ButtonBar_SetAllLabels(g_resultsButtonBar, labels.a.c_str(), labels.b.c_str(), labels.x.c_str(),
                             labels.y.c_str(), labels.rightBumper.c_str(), "", "");

        // Until continue is offered, A counts down to it.
        if (!offersContinue && !partyUp)
        {
            char16_t format[kTextSize] = {};
            GameText_GetButtonMenu("mpresults_continuein", format, kTextSize, 0);
            char16_t text[kTextSize] = {};
            WString_Printf(text, kTextSize, format,
                           static_cast<uint32_t>((autoContinue - elapsed + kMsPerSecond) / kMsPerSecond));
            if (static_cast<uint32_t>(g_languageIndex) < 2)
            {
                for (int32_t i = 0; i < kTextSize && text[i]; ++i)
                {
                    if (text[i] >= u'a' && text[i] <= u'z')
                        text[i] = static_cast<char16_t>(text[i] - (u'a' - u'A'));
                }
            }
            if (FullButtonMenu* const menu =
                    Frontend_FullButtonMenu_c_FromHandle(App_FindScene(g_app, g_resultsButtonBar)))
            {
                menu->labelHidden[0] = 0;
                XuiElementSetOpacity(menu->buttons[0], 1.0f);
                XuiTextElement_SetText(menu->labels[8], text);
                XuiTextElement_SetText(menu->labels[12], text);
            }
        }
    }
    if (shownTable != kLeagueTable)
        MultiPlayerResults_UpdatePartyUpPrompt(this);
}

// 0x825892C0. The X label and prompt follow the party up: while it's offered, waiting, being worked out, moving the
// party, or how the move ended; in a series it's left alone.
void MultiPlayerResults_UpdatePartyUpPrompt(MultiPlayerResults* scene)
{
    if (InSeries())
        return;
    const PartyMove* const ui = UIManager_Get()->partyMove;
    if (!ui->offersPartyUp)
    {
        if (g_resultsButtonBar != kNoScene)
            ButtonBar_SetXLabel(g_resultsButtonBar, "");
        if (ui->isMoving)
        {
            MultiPlayerResults_SetPartyUpText(scene, 3);
            return;
        }
        if (ui->moveEnded)
        {
            MultiPlayerResults_SetPartyUpText(scene, ui->moveSucceeded ? 4 : 5);
            return;
        }
    }
    else if (NowMs() - ui->offerTime < kPartyUpTime)
    {
        if (ui->wantsPartyUp)
        {
            ButtonBar_SetXLabel(g_resultsButtonBar, "");
            MultiPlayerResults_SetPartyUpText(scene, 1);
        }
        else
        {
            if (g_resultsButtonBar != kNoScene)
                ButtonBar_SetXLabel(g_resultsButtonBar, "mpfrontend_partyup");
            MultiPlayerResults_SetPartyUpText(scene, 0);
        }
        return;
    }
    else
    {
        if (g_resultsButtonBar != kNoScene)
            ButtonBar_SetXLabel(g_resultsButtonBar, "");
        if (ui->wantsPartyUp)
        {
            MultiPlayerResults_SetPartyUpText(scene, 2);
            return;
        }
    }
    if (scene->showsPartyUp)
    {
        XuiElementSetShow(scene->partyUpText, 0);
        XuiElementSetShow(scene->partyUpBackdrop, 0);
        XuiElementSetShow(scene->partyUpIcon, 0);
        scene->showsPartyUp = 0;
    }
}

// 0x82589468. Shows the prompt with the index's text.
void MultiPlayerResults_SetPartyUpText(MultiPlayerResults* scene, uint32_t index)
{
    if (!scene->showsPartyUp)
    {
        XuiElementSetShow(scene->partyUpText, 1);
        XuiElementSetShow(scene->partyUpBackdrop, 1);
        XuiElementSetShow(scene->partyUpIcon, 1);
        scene->showsPartyUp = 1;
    }
    if (static_cast<int32_t>(index) == scene->partyUpPrompt)
        return;
    char16_t text[kTextSize];
    LocTextReader_Get(&g_multiplayerText, kPromptKeys[index], text, kTextSize, 1);
    XuiTextElement_SetText(scene->partyUpText, text);
    scene->partyUpPrompt = static_cast<int32_t>(index);
}

// 0x82589528
void MultiPlayerResults_LeaveOrContinue(MultiPlayerResults* scene)
{
    if (scene->isLeaving)
        return;
    scene->isLeaving = 1;
    if (scene->continuesSeries)
    {
        const SeriesResults* const series = MultiplayerResults_Get()->seriesResults;
        if (!InSeries() && static_cast<uint32_t>(series->finishedRounds) != series->roundCount)
            scene->continuesSeries = 0;
    }
    if (!scene->continuesSeries || scene->shownTable == kLeagueTable)
    {
        Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
        SlaveParty_Leave(kLeaveReason);
        scene->hasContinued = 0;
        CloseBox(g_resultsButtonBar);
        CloseScene(scene);
        return;
    }
    CloseScene(scene);
    Multiplayer_GetInfo()->showsSeriesResults = 1;
    scene->hasContinued = 1;
}

// 0x825896C0. Hides the table shown, and the button bar with it, then shows the mode's.
void MultiPlayerResults_SetTableMode(MultiPlayerResults* scene, int32_t mode)
{
    const int32_t old = scene->shownTable;
    if (old == kResultsTable || old == kScoresTable || old == kLeagueTable)
    {
        if (old == kLeagueTable)
        {
            XuiElementSetShow(scene->seriesListElement, 0);
            XuiElementSetShow(scene->teamSeriesListElement, 0);
        }
        else
        {
            XuiElementSetShow(scene->resultsListElement, 0);
            XuiElementSetShow(scene->teamResultsListElement, 0);
        }
        CloseBox(g_resultsButtonBar);
    }
    if (mode == kResultsTable)
        MultiPlayerResults_ShowResultsTable(scene);
    else if (mode == kLeagueTable)
        MultiPlayerResults_ShowLeagueTable(scene);
    scene->shownTable = mode;
}

// 0x82589780. The game's players, with the sides' table in a game with sides.
void MultiPlayerResults_ShowResultsTable(MultiPlayerResults* scene)
{
    char16_t text[kTextSize];
    LocTextReader_Get(&g_multiplayerText, "results_tablecaption", text, kTextSize, 1);
    XuiTextElement_SetText(scene->titleText, text);
    XuiElementSetShow(scene->resultsListElement, 1);
    MultiPlayerResultsList_SetSource(scene->playerList, scene->gameResults, scene->seriesResults, scene->gameResults->resultCount);
    if (scene->gameResults->hasSides)
    {
        XuiElementSetShow(scene->teamResultsListElement, 1);
        MultiPlayerResultsList_SetSource(scene->teamList, scene->gameResults, scene->seriesResults, kSides);
    }
    XuiElement_FocusForUser(scene->resultsListElement, scene->userIndex);
    scene->shownListElement = scene->resultsListElement;
    scene->shownList = scene->playerList;
}

// 0x82589848. The series' players under a caption with its game and games, with the sides' table in a series with
// sides.
void MultiPlayerResults_ShowLeagueTable(MultiPlayerResults* scene)
{
    char16_t format[kTextSize];
    LocTextReader_Get(&g_multiplayerText, "results_leaguetablecaption", format, kTextSize, 0);
    const SeriesResults* const series = scene->seriesResults;
    char16_t text[kTextSize];
    WString_Printf(text, kTextSize, format, series->currentRound, series->roundCount);
    XuiTextElement_SetText(scene->titleText, text);
    XuiElementSetShow(scene->seriesListElement, 1);
    MultiPlayerResultsList_SetSource(scene->seriesList, scene->gameResults, scene->seriesResults,
                                     static_cast<int32_t>(scene->seriesResults->players.size()));
    if (scene->seriesResults->hasSides)
    {
        XuiElementSetShow(scene->teamSeriesListElement, 1);
        MultiPlayerResultsList_SetSource(scene->teamSeriesList, scene->gameResults, scene->seriesResults, kSides);
    }
    XuiElement_FocusForUser(scene->seriesListElement, scene->userIndex);
    scene->shownListElement = scene->seriesListElement;
    scene->shownList = scene->seriesList;
}

// 0x82589928. While the frontend's script is paused only X's gamercard works; otherwise the
// table's own presses, the game's while no box is up.
int32_t MultiPlayerResults::OnPressing(void* source, int32_t, uint8_t user)
{
    if (FrontendScriptPaused())
    {
        if (source != xButton)
            return 1;
        const int32_t current = XuiList_GetCurrentItem(resultsListElement);
        const Profile* const player =
            Profile_FindByKey(MatchResults_GetResult(gameResults, static_cast<uint32_t>(current)).playerId);
        const Profile* const me = Profile_FindLocal(user);
        if (me && !g_isSignOutPending && !me->profileViewingPrivilege && me->multiplayerPrivilege && Profile_HasGamercard(player))
            ShowGamercard(user, player);
        else
            Audio_PlayCueFromTable(g_frontendSounds, kErrorSound);
        return 1;
    }
    if (shownTable == kResultsTable || shownTable == kScoresTable)
    {
        if (g_noSpaceBox == kNoScene)
            MultiPlayerResults_HandleResultsPress(this, source, user);
    }
    else if (shownTable == kLeagueTable)
    {
        MultiPlayerResults_HandleLeaguePress(this, source, user);
    }
    return 1;
}

// 0x82589A78. A on the list continues once offered; Y shows the row's gamercard, RB its player review, X parties up,
// and B, for the first player, saves the replay or opens the album to save over one when it's full.
int32_t MultiPlayerResults_HandleResultsPress(MultiPlayerResults* scene, void* source, uint8_t user)
{
    if (source == scene->resultsListElement)
    {
        if (scene->offersContinue)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            scene->wantsLeave = 1;
            return 1;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kErrorSound);
        return 1;
    }
    if (source == scene->yButton)
    {
        const int32_t current = XuiList_GetCurrentItem(scene->resultsListElement);
        const Profile* const player =
            Profile_FindByKey(MatchResults_GetResult(scene->gameResults, static_cast<uint32_t>(current)).playerId);
        const Profile* const me = Profile_FindLocal(user);
        if (me && !g_isSignOutPending && !me->profileViewingPrivilege && Profile_HasGamercard(player))
        {
            ShowGamercard(user, player);
            return 1;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kErrorSound);
        return 1;
    }
    if (source == scene->rightShoulderButton)
    {
        const int32_t current = XuiList_GetCurrentItem(scene->resultsListElement);
        const Profile* const player =
            Profile_FindByKey(MatchResults_GetResult(scene->gameResults, static_cast<uint32_t>(current)).playerId);
        if (Profile_HasGamercard(player))
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            XamShowPlayerReviewUI(user, player->xuid);
            return 1;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kErrorSound);
        return 1;
    }
    if (source == scene->xButton)
    {
        PartyMove* const ui = UIManager_Get()->partyMove;
        if (ui->offersPartyUp && !ui->wantsPartyUp)
        {
            Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
            PartyMove_RequestPartyUp(ui);
            XuiSend_XM_CONTROL_SET_ENABLE(scene->xButton, 0);
            return 1;
        }
        Audio_PlayCueFromTable(g_frontendSounds, kErrorSound);
        return 1;
    }
    if (source != scene->bButton || Profile_FindLocal(user) != g_session.players[0] || !MultiPlayerResults_CanSaveReplay(scene))
        return 1;

    Audio_PlayCueFromTable(g_frontendSounds, kSelectSound);
    Profile* const owner = user == kSharedSlot ? g_session.players[0] : Profile_FindLocal(user);
    ReplayAlbum* const album = ReplayAlbum_Get();
    XuiSend_XM_CONTROL_SET_ENABLE(scene->bButton, 0);
    ReplayAlbum_FindSaved(album);
    const auto saved = static_cast<int32_t>(Array_Count(album->SaveSlotAlbum::usedSlots));
    if (saved < static_cast<int32_t>(album->SaveSlotAlbum::slotCount) && owner)
    {
        SaveReplay(scene, album, -1);
        return 1;
    }
    if (g_replayAlbumScene != kNoScene)
        return 1;
    // The album is full: it opens to pick one to save over, with the scene and its bar out of the way.
    struct AlbumSceneParams
    {
        void (*unk00)(void* data);
        void* unk04;
        int32_t picksEntry; // 0x08, set, it picks an entry
        int32_t* pickedEntry; // 0x0C, where it puts it
    };
    g_pickedReplay = -1;
    ++scene->hideCount;
    CloseBox(g_resultsButtonBar);
    const AlbumSceneParams params{MultiPlayerResults_OnReplayAlbumClosed, scene, 1, &g_pickedReplay};
    g_replayAlbumScene = App_OpenScene(g_app, kReplayAlbumScene, &params, static_cast<uint32_t>(owner->padIndex), 0,
                                   0, 0, 0, 0);
    return 1;
}

// 0x82589EE8. In the series' table, A on the list continues once offered; Y shows the row's gamercard and RB its
// player review, the latter not from the loading scene. Unhandled presses return 0.
int32_t MultiPlayerResults_HandleLeaguePress(MultiPlayerResults* scene, void* source, uint8_t user)
{
    if (source == scene->seriesListElement)
    {
        if (scene->fromLoading || !scene->offersContinue)
            return 0;
        scene->wantsLeave = 1;
        return 1;
    }
    if (source == scene->yButton)
    {
        const int32_t current = XuiList_GetCurrentItem(scene->seriesListElement);
        const Profile* const player =
            Profile_FindByKey(SeriesResults_GetPlayerByRank(scene->seriesResults, static_cast<uint32_t>(current)).playerId);
        const Profile* const me = Profile_FindLocal(user);
        if (me && !g_isSignOutPending && !me->profileViewingPrivilege && Profile_HasGamercard(player))
            XamShowGamerCardUIForXUID(user, player->xuid);
        return 1;
    }
    if (source != scene->rightShoulderButton || scene->fromLoading)
        return 0;
    const int32_t current = XuiList_GetCurrentItem(scene->seriesListElement);
    const Profile* const player =
        Profile_FindByKey(SeriesResults_GetPlayerByRank(scene->seriesResults, static_cast<uint32_t>(current)).playerId);
    if (Profile_HasGamercard(player))
        XamShowPlayerReviewUI(user, player->xuid);
    return 1;
}

// 0x8258A020. The first player can save: signed in, kept, with storage and room for the recording, which the level
// allows and the script's replaySave doesn't hold back. Without room it says so once.
bool MultiPlayerResults_CanSaveReplay(MultiPlayerResults* scene)
{
    char16_t text[kTextSize] = {};
    Profile* const first = g_session.players[0];
    if (!g_session.hasFirstPlayer || first->isGuest || first->isSignedOut || !Profile_IsContentDeviceReady(first))
        return false;
    if (!Storage_HasFreeSpace(first, Replay_CalcRecordingSize(), 0))
    {
        if (g_noSpaceBox == kNoScene)
        {
            GameText_GetFrontEnd("storage_nospace", text, kTextSize, 1);
            g_noSpaceBox = static_cast<uint32_t>(MessageBox_ShowOneButton(
                first, reinterpret_cast<void*>(scene->ownerWorld), text, "continue", MultiPlayerResults_OnNoSpaceBoxClosed,
                nullptr));
        }
        return false;
    }
    const LevelScript* const current = Level_CurrentScript();
    if (!current || !current->hasRecording || !current->hasRecordingArena)
        return false;
    const LevelScript* const script = Script();
    return !(script && script->replaySave->recording->isSaving);
}

// 0x8258A1B0
bool MultiPlayerResults_OnNoSpaceBoxClosed(void*, Profile*)
{
    if (g_noSpaceBox)
        g_noSpaceBox = kNoScene;
    return true;
}

// 0x8258A1D0. A failed save says so to the first player.
void MultiPlayerResults_OnReplaySaved(bool succeeded, void*)
{
    ReplayAlbum_FindSaved(ReplayAlbum_Get());
    if (succeeded || !g_session.hasFirstPlayer)
        return;
    char16_t title[kTextSize] = {};
    GameText_GetIngame("saving_failed_title", title, kTextSize, 1);
    MessageBox_ShowOneButton(g_session.players[0], g_currentWorldSlot ? g_currentWorldSlot->world : nullptr, title,
                             "replay_saving_done_button", nullptr, nullptr);
}

// 0x8258A290. Once the album closes on the open results scene, its bar comes back and the replay is saved over the
// entry picked, if any.
void MultiPlayerResults_OnReplayAlbumClosed(void* data)
{
    MultiPlayerResults* const scene = g_multiplayerResults;
    if (scene != data || !scene)
        return;
    g_replayAlbumScene = kNoScene;
    --scene->hideCount;
    if (g_resultsButtonBar == kNoScene)
    {
        g_resultsButtonBar = ButtonBar_Open(scene->owner, kBarA, 1);
        ButtonBar_SetAllLabels(g_resultsButtonBar, "", "", "", "", "", "", "");
    }
    if (!MultiPlayerResults_CanSaveReplay(g_multiplayerResults) || g_pickedReplay < 0)
        return;
    SaveReplay(g_multiplayerResults, ReplayAlbum_Get(), g_pickedReplay);
}

// 0x8258A4C8
MultiPlayerResults_List::MultiPlayerResults_List()
{
    NamedAssets_Find("multiplayer_voiceicon", &voiceIcon);
    NamedAssets_Find("multiplayer_voicespeakingicon", &voiceSpeakingIcon);
    NamedAssets_Find("multiplayer_muteicon", &muteIcon);
    NamedAssets_Find("multiplayer_trueskillicon", &trueSkillIcon);
    NamedAssets_Find("multiplayer_finishedicon", &finishedIcon);
    NamedAssets_Find("multiplayer_quiticon", &quitIcon);
    NamedAssets_Find("multiplayer_positionchangenoneicon", &placeSameIcon);
    NamedAssets_Find("multiplayer_positionchangeriseicon", &placeRiseIcon);
    NamedAssets_Find("multiplayer_positionchangefallicon", &placeFallIcon);
    NamedAssets_Find("multiplayer_teamzeroteamscoreicon", &teamZeroScoreIcon);
    NamedAssets_Find("multiplayer_teamoneteamscoreicon", &teamOneScoreIcon);
}

// 0x8258A5F8. Points the list at the results and series and inserts its rows; the results' mode picks the columns.
void MultiPlayerResultsList_SetSource(MultiPlayerResults_List* list, const MatchResults* results,
                                      const SeriesResults* series, int32_t count)
{
    list->gameResults = results;
    list->seriesResults = series;
    list->itemCount = count;
    if (results)
    {
        const uint32_t mode = results->scoreMode;
        if (mode == kTimeMode)
        {
            list->showsTime = 1;
            list->showsFinished = 1;
            list->showsScore = results->hasSides != 0;
        }
        else if (mode == kScoreMode)
        {
            list->showsScore = 1;
            list->showsTime = 0;
        }
        else if (mode == kBothMode)
        {
            list->showsScore = 1;
            list->showsTime = 1;
            list->showsFinished = 1;
            if (results->hasSides)
                list->showsSeriesPoints = 1;
        }
    }
    if (series && MultiplayerResults_Get()->seriesResults->finishedRounds == 1)
        list->showsPlaceChange = 0;
    XuiClassList_InsertItemsAtTop(list, list->itemCount);
}

// 0x8258A6D0. Quitters are greyed with the quit icon, and their colour at half strength.
int32_t MultiPlayerResults_List::FillItem(int32_t index, GameListItem* item)
{
    char16_t text[kFillTextSize] = {};
    char key[kFillTextSize] = {};
    MultiPlayerResultsEntry entry;
    FillEntry(index, &entry);
    void* const control = XuiList_GetItemControl(object, index);
    if (showsPartyUp)
        ShowPartyUpIcon(control, false);
    if (entry.stayed)
    {
        ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 6);
    }
    else
    {
        XuiElementSetOpacity(control, 0.5f);
        ListItem_SetImageAsset(item, 6, &quitIcon);
    }
    if (showsPlaceChange)
        ListItem_SetImageAsset(item, 0, entry.placesRisen ? (entry.placesRisen > 0 ? &placeRiseIcon : &placeFallIcon) : &placeSameIcon);
    else
        ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 0);
    if (showsTrueSkill)
        ListItem_SetText(item, 8, Widen(std::to_string(entry.trueSkill)).c_str());
    ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 2);

    const bool bothMode = gameResults && gameResults->scoreMode == kBothMode;
    if (showsFinished && (entry.finished || (entry.isSide && bothMode)))
        ListItem_SetImageAsset(item, 3, &finishedIcon);
    else
        ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 3);
    if (showsSeriesPoints && entry.isSide)
        ListItem_SetText(item, 5, Widen(std::to_string(entry.seriesPoints)).c_str());
    if (showsTime && !entry.isSide)
    {
        if (!entry.showsDnf || entry.finished)
        {
            String_AppendTimeMinSec(key, kFillTextSize, entry.time, kTimeDecimals);
            ListItem_SetText(item, 2, Widen(key).c_str());
        }
        else
        {
            LocTextReader_Get(&g_multiplayerText, "mpmenus_ResultsBoard_DNF", text, kFillTextSize, 1);
            ListItem_SetText(item, 2, text);
        }
    }

    const bool teamGame = !entry.isSide && gameResults && gameResults->sidePlaceRule == kTeamGame;
    if (showsScore)
    {
        if (teamGame)
        {
            WString_Printf(text, kFillTextSize, u"%d", entry.firstSideScore);
            ListItem_SetText(item, 6, text);
            ListItem_SetImageAsset(item, 4, &teamZeroScoreIcon);
            WString_Printf(text, kFillTextSize, u"%d", entry.secondSideScore);
            ListItem_SetText(item, 7, text);
            ListItem_SetImageAsset(item, 5, &teamOneScoreIcon);
        }
        else
        {
            WString_Printf(text, kFillTextSize, u"%d", entry.score);
            ListItem_SetText(item, 3, text);
            ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 4);
            ListItem_ClearImage(XuiList_GetItemControl(object, index), item, 5);
        }
    }
    if (showsLastPoints)
    {
        WString_Printf(text, kFillTextSize, u"(+%d)", entry.lastPoints);
        ListItem_SetText(item, 4, text);
    }
    else
    {
        ListItem_SetText(item, 4, u"");
    }
    if (showsName)
        ListItem_SetText(item, 1, entry.name);
    if (showsPlace && !teamGame)
    {
        String_Printf(key, kKeySize, "position%d", entry.place + 1);
        GameText_GetChallenge(key, text, kFillTextSize, 1);
        ListItem_SetText(item, 0, text);
    }
    void* row = XuiList_GetItemControl(object, index);
    ListItem_SetBackgroundColour(&row, entry.colour, entry.stayed ? 1.0f : 0.5f);
    return 1;
}

// 0x8258AC58. Each player's trueSkill, voice icon and party up icon as they stand now.
void MultiPlayerResults_List::OnUpdate()
{
    const uint32_t count = XuiList_GetItemCount(object);
    for (uint32_t i = 0; i < count; ++i)
    {
        MultiPlayerResultsEntry entry;
        FillEntry(static_cast<int32_t>(i), &entry);
        if (entry.isSide)
            continue;
        GameListItem* const item = Item(static_cast<int32_t>(i));
        if (showsTrueSkill)
            ListItem_SetText(item, 8, Widen(std::to_string(entry.trueSkill)).c_str());
        bool partyUp = false;
        const Profile* const profile = RowPlayer(this, i);
        if (MultiplayerObject* const player = profile ? NetPlayer_FindByProfile(profile) : nullptr)
        {
            if (NetMachine* const machine = player->fields->owner)
                partyUp = UIManager_HasPartyAskedToPartyUp(UIManager_Get(), machine);
            if (showsVoice)
            {
                const int32_t voice = NetPlayer_GetVoiceIcon(player);
                if (voice != shownVoiceIcons[i])
                {
                    ListItem_ClearImage(XuiList_GetItemControl(object, static_cast<int32_t>(i)), item, 1);
                    constexpr int32_t kQuiet = 1;
                    constexpr int32_t kSpeaking = 2;
                    constexpr int32_t kMuted = 3;
                    if (voice == kQuiet)
                        ListItem_SetImageAsset(item, 1, &voiceIcon);
                    else if (voice == kSpeaking)
                        ListItem_SetImageAsset(item, 1, &voiceSpeakingIcon);
                    else if (voice == kMuted)
                        ListItem_SetImageAsset(item, 1, &muteIcon);
                    shownVoiceIcons[i] = voice;
                }
            }
        }
        if (showsPartyUp)
            ShowPartyUpIcon(XuiList_GetItemControl(object, static_cast<int32_t>(i)), partyUp);
    }
}

// 0x8258AFF0 is the deleting form: the base's destructor and Mem_Free.
MultiPlayerResults_List::~MultiPlayerResults_List() = default;

// The vtable holds XuiClassList_HandleMessageAndCount itself here.
int32_t MultiPlayerResults_List::HandleMessage(XuiMessage* message)
{
    return XuiClassList_HandleMessageAndCount(this, message);
}

// 0x82CC58A8, shared
int32_t MultiPlayerResults_List::GetItemCount()
{
    return itemCount;
}

// 0x8258AF00. A side's place, score and finished count, by its name.
void MultiPlayerTeamResults_List::FillEntry(int32_t index, MultiPlayerResultsEntry* entry)
{
    const auto& side = gameResults->sides[index];
    entry->place = static_cast<uint8_t>(side.place);
    entry->score = side.score;
    entry->side = side.side;
    entry->stayed = 1;
    entry->isSide = 1;
    entry->colour = g_playerColours[g_sideColours[side.side]];
    entry->seriesPoints = static_cast<uint32_t>(side.finishedCount);
    entry->trueSkill = 0;
    const std::u16string name = side.side ? g_gruntysGangName : g_banjosBearsName;
    WString_CopyS(entry->name, 32, name.c_str());
}

// 0x8258B048. A team game keeps both of the result's side scores.
void MultiPlayerPlayerResults_List::FillEntry(int32_t index, MultiPlayerResultsEntry* entry)
{
    const PlayerMatchResult& result = MatchResults_GetResult(gameResults, static_cast<uint32_t>(index));
    const Profile* const player = Profile_FindByKey(result.playerId);
    entry->place = static_cast<uint8_t>(result.place);
    if (gameResults->sidePlaceRule == kTeamGame)
    {
        entry->firstSideScore = result.firstSideScore;
        entry->secondSideScore = result.secondSideScore;
    }
    else
    {
        entry->score = result.score;
    }
    entry->time = result.time;
    entry->finished = result.finished;
    entry->side = result.side;
    entry->showsDnf = gameResults->showsDnf;
    entry->colour = static_cast<uint32_t>(result.colour);
    entry->stayed = result.stayed;
    entry->isSide = 0;
    entry->trueSkill = static_cast<int32_t>(player->skillGames[0]);
    WString_Printf(entry->name, 16, u"%S", player->userName.c_str());
}

// 0x8258B130
void MultiPlayerSeriesPlayerResults_List::FillEntry(int32_t index, MultiPlayerResultsEntry* entry)
{
    const SeriesPlayerTotal& row = SeriesResults_GetPlayerByRank(seriesResults, static_cast<uint32_t>(index));
    const Profile* const player = Profile_FindByKey(row.playerId);
    entry->place = static_cast<uint8_t>(row.place);
    entry->placesRisen = static_cast<int8_t>(row.previousPlace - row.place);
    entry->score = row.points;
    entry->lastPoints = row.lastPoints;
    entry->side = row.side;
    entry->colour = static_cast<uint32_t>(row.colour);
    entry->isSide = 0;
    entry->trueSkill = 0;
    entry->stayed = row.stayed;
    WString_Printf(entry->name, 16, u"%S", player->userName.c_str());
}

// 0x8258B1F0. The sides in order of points.
void MultiPlayerSeriesTeamResults_List::FillEntry(int32_t index, MultiPlayerResultsEntry* entry)
{
    const auto& side = seriesResults->sides[seriesResults->sidesByPoints.at(static_cast<size_t>(index))];
    entry->place = static_cast<uint8_t>(side.place);
    entry->placesRisen = static_cast<int8_t>(side.previousPlace - side.place);
    entry->score = side.points;
    entry->lastPoints = side.lastPoints;
    entry->side = static_cast<int32_t>(side.side);
    entry->colour = g_playerColours[g_sideColours[side.side]];
    entry->stayed = 1;
    entry->isSide = 1;
    entry->trueSkill = 0;
    const std::u16string name = side.side ? g_gruntysGangName : g_banjosBearsName;
    WString_CopyS(entry->name, 32, name.c_str());
}

// 0x8258B308
void MultiPlayerResults_RegisterClasses()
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
        {u"MultiPlayerResults", u"XuiScene", MultiPlayerResults_CreateInstance, XuiCppScene_DestroyInstance,
         &g_multiplayerResultsClass, &g_multiplayerResultsBaseClass},
        {u"MultiPlayerTeamResults_List", u"XuiList", MultiPlayerTeamResults_List_CreateInstance,
         XuiCppList_DestroyInstance, &g_teamResultsListClass, &g_teamResultsListBaseClass},
        {u"MultiPlayerPlayerResults_List", u"XuiList", MultiPlayerPlayerResults_List_CreateInstance,
         XuiCppList_DestroyInstance, &g_playerResultsListClass, &g_playerResultsListBaseClass},
        {u"MultiPlayerSeriesPlayerResults_List", u"XuiList", MultiPlayerSeriesPlayerResults_List_CreateInstance,
         XuiCppList_DestroyInstance, &g_seriesPlayerResultsClass, &g_seriesPlayerResultsBaseClass},
        {u"MultiPlayerSeriesTeamResults_List", u"XuiList", MultiPlayerSeriesTeamResults_List_CreateInstance,
         XuiCppList_DestroyInstance, &g_seriesTeamResultsClass, &g_seriesTeamResultsBaseClass},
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
