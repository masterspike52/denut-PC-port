#include "game/mp_postgame_results.h"

#include <bit>
#include <iterator>
#include <string>

#include "core/array.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "core/system_clock.h"
#include "game/challenge_select.h"
#include "game/content_albums.h"
#include "game/level_script.h"
#include "game/live_challenges.h"
#include "game/loading_screen.h"
#include "game/mp_prompts.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "libraries/xui.h"

uint32_t g_replaySavingBox = kNoScene; // 0x82D8B838
uint32_t g_albumFullBox = kNoScene;    // 0x82D8B83C

namespace
{
constexpr int32_t kPostGameResultsScene = 86;
constexpr int32_t kRows = 8;
constexpr int32_t kSides = 2;
constexpr int32_t kScorers = 4;
constexpr int32_t kNoStatus = 6;
constexpr uint8_t kSharedSlot = 255;
constexpr int32_t kConnected = 5;
constexpr int32_t kBackSound = 1; // frontend sound 1
constexpr int32_t kLeaveReason = 34;
constexpr uint64_t kAutoLeaveTime = 5000;  // milliseconds
constexpr uint64_t kPartyUpTime = 15000;   // milliseconds
constexpr uint32_t kSceneIdLimit = 0x6B0000; // ids from the scene table's last bucket on aren't closed as children
constexpr uint32_t kQuitColour = 0x60;
constexpr int32_t kTimeDecimals = 2;
constexpr int32_t kShortTextSize = 16;
constexpr int32_t kTitleSize = 64;
constexpr int32_t kStatusSize = 256;
constexpr int32_t kReplayNameSize = 260;
constexpr int32_t kFullTextSize = 2048;
constexpr uint32_t kReplaySaveKind = 3;
constexpr uint32_t kNoAsset = 0; // 0x82108278

constexpr const char16_t* kRowNames[kRows] = {u"first", u"second", u"third",   u"fourth",
                                              u"fifth", u"sixth",  u"seventh", u"eighth"};
constexpr const char16_t* kScorerNames[kScorers] = {u"First", u"Second", u"Third", u"Fourth"};
constexpr const char16_t* kSideNames[kSides] = {u"winning", u"losing"};
constexpr const char16_t* kPlaces[kRows] = {u"1st", u"2nd", u"3rd", u"4th", u"5th", u"6th", u"7th", u"8th"};

// off_82D8B840: the party up caption's keys.
constexpr const char* kStatusKeys[kNoStatus] = {"partyuppresstojoin",         "partyupwaitingforothers",
                                                "partyupcalculatingnewparty", "partyupconnecting",
                                                "partyupsuccess",             "partyupfailed"};

std::u16string Widen(const std::string& text)
{
    std::u16string wide;
    for (const char c : text)
        wide += static_cast<char16_t>(static_cast<unsigned char>(c));
    return wide;
}

// The place's text, null past the eighth.
const char16_t* Place(uint32_t place)
{
    return place < kRows ? kPlaces[place] : nullptr;
}

// The player's name as the Xbox's 16-character "%S" printf cuts it.
void SetNameText(void* element, const Profile* player)
{
    char16_t name[kShortTextSize] = {};
    WString_Printf(name, kShortTextSize, u"%S", player->userName.c_str());
    XuiTextElement_SetText(element, name);
}

bool InSeries()
{
    const MultiplayerInfo* const info = Multiplayer_GetInfo();
    return info->isSeries && info->isSeriesRunning;
}

bool LastGame()
{
    return Multiplayer_GetRound(Multiplayer_GetInfo()) == Multiplayer_GetInfo()->seriesGames - 1;
}

bool CanSaveReplay()
{
    const LevelScript* const script = Level_CurrentScript();
    return script && script->hasRecording && script->hasRecordingArena;
}

// Shows and enables the button, or hides and disables it, when it isn't already.
void SetButton(void* button, uint8_t& shown, bool show)
{
    if (shown == static_cast<uint8_t>(show))
        return;
    XuiElementSetShow(button, show);
    XuiSend_XM_CONTROL_SET_ENABLE(button, show);
    shown = static_cast<uint8_t>(show);
}

void HideCaption(MultiPlayerPostGameResults* scene)
{
    if (!scene->showsPartyUpCaption)
        return;
    XuiElementSetShow(scene->partyUpCaption, 0);
    scene->showsPartyUpCaption = 0;
}

void CloseBox(uint32_t& id)
{
    if (id == kNoScene)
        return;
    const uint32_t scene = id;
    App_CloseScene(g_app, &scene, 1);
    id = kNoScene;
}

// Has each frame hide the row's place, colour, name, score and series score.
void HideRow(MultiPlayerPostGameResults* scene, int32_t row)
{
    scene->elementsShown[&scene->positionTexts[row]] = false;
    scene->elementsShown[&scene->playerTeamFigures[row]] = false;
    scene->elementsShown[&scene->nameTexts[row]] = false;
    scene->elementsShown[&scene->scoreOrTimeTexts[row]] = false;
    scene->elementsShown[&scene->seriesScoreTexts[row]] = false;
}
} // namespace

// 0x82585718
int32_t MultiPlayerPostGameResults_CreateInstance(void* object, void** instance)
{
    *instance = nullptr;
    auto* const scene = new MultiPlayerPostGameResults();
    if (!scene)
        return static_cast<int32_t>(0x8007000Eu);
    scene->object = object;
    *instance = scene;
    return 0;
}

// 0x82585798
MultiPlayerPostGameResults::MultiPlayerPostGameResults() : UIScene(kPostGameResultsScene)
{
    skipsDisabledControls = 1;
    AssetId id = 0;
    NamedAssets_Find("mpfrontend_loctext", &id);
    LocTextReader_Open(&texts, &id, "frontend");
    g_replaySavingBox = kNoScene;
    g_albumFullBox = kNoScene;
}

// 0x825859C8 is the deleting form: it lets the loctext go, empties elementsShown and destroys the scene.
MultiPlayerPostGameResults::~MultiPlayerPostGameResults()
{
    if (texts.data)
    {
        Asset_Release(texts.data);
        texts.data = nullptr;
    }
}

// The vtable holds UIScene_ProcessMessageWithMoveSound itself here.
int32_t MultiPlayerPostGameResults::ProcessMessage(XuiMessage* message)
{
    return UIScene_ProcessMessageWithMoveSound(this, message);
}

// 0x82585B10. Finds its elements, hides the buttons, fills in the results and names the back button for where it
// leads: the series' standings after a series game, the next game or, after the last, the lobby.
int32_t MultiPlayerPostGameResults::OnInit(const void* data)
{
    const auto find = [this](const std::u16string& id, void** child) {
        XuiElementGetChildById(object, id.c_str(), child);
    };
    find(u"seriesCurrentMatchText", &seriesCurrentMatchText);
    find(u"seriesNumMatchesText", &seriesNumMatchesText);
    for (int32_t side = 0; side < kSides; ++side)
        find(std::u16string(kSideNames[side]) + u"TeamScoreText", &teamScoreTexts[side]);
    for (int32_t side = 0; side < kSides; ++side)
        find(std::u16string(kSideNames[side]) + u"TeamFigure", &teamFigures[side]);
    for (int32_t side = 0; side < kSides; ++side)
        find(std::u16string(kSideNames[side]) + u"TeamSeriesScoreText", &teamSeriesScoreTexts[side]);
    for (int32_t row = 0; row < kRows; ++row)
        find(std::u16string(kRowNames[row]) + u"PositionText", &positionTexts[row]);
    for (int32_t row = 0; row < kRows; ++row)
        find(std::u16string(kRowNames[row]) + u"PlayerTeamFigure", &playerTeamFigures[row]);
    for (int32_t row = 0; row < kRows; ++row)
        find(std::u16string(kRowNames[row]) + u"NameText", &nameTexts[row]);
    for (int32_t row = 0; row < kRows; ++row)
        find(std::u16string(kRowNames[row]) + u"ScoreOrTimeText", &scoreOrTimeTexts[row]);
    for (int32_t row = 0; row < kRows; ++row)
        find(std::u16string(kRowNames[row]) + u"SeriesScoreText", &seriesScoreTexts[row]);
    for (int32_t side = 0; side < kSides; ++side)
        find(std::u16string(kSideNames[side]) + u"TeamScorersText", &teamScorersTexts[side]);
    for (int32_t side = 0; side < kSides; ++side)
        find(std::u16string(kSideNames[side]) + u"TeamScorersFigure", &teamScorersFigures[side]);
    for (int32_t side = 0; side < kSides; ++side)
    {
        for (int32_t i = 0; i < kScorers; ++i)
        {
            find(std::u16string(kSideNames[side]) + u"TeamScorers" + kScorerNames[i] + u"NameText",
                 &scorerNameTexts[side * kScorers + i]);
        }
    }
    for (int32_t side = 0; side < kSides; ++side)
    {
        for (int32_t i = 0; i < kScorers; ++i)
        {
            find(std::u16string(kSideNames[side]) + u"TeamScorers" + kScorerNames[i] + u"ScoreText",
                 &scorerScoreTexts[side * kScorers + i]);
        }
    }
    find(u"waitingForMatchEndText", &waitingText);
    find(u"navButton_BackToLobby", &backButton);
    find(u"PartyUp", &partyUpButton);
    find(u"partyUpCaption", &partyUpCaption);
    find(u"saveReplayButton", &saveReplayButton);

    showsBackButton = 0;
    XuiSend_XM_CONTROL_SET_ENABLE(backButton, 0);
    XuiElementSetShow(backButton, showsBackButton);
    showsPartyUpCaption = 0;
    partyUpStatus = kNoStatus;
    XuiElementSetShow(partyUpCaption, 0);
    XuiTextElement_SetText(partyUpCaption, u"");
    showsPartyUpButton = 0;
    XuiSend_XM_CONTROL_SET_ENABLE(partyUpButton, 0);
    XuiElementSetShow(partyUpButton, 0);
    XuiElementSetShow(waitingText, 1);
    openTime = SystemClock_GetInstance()->GetMilliseconds();

    const auto* const params = static_cast<const ResultsSceneParams*>(data);
    if (params->isSeries)
        MultiPlayerPostGameResults_ShowSeriesResults(this, params->seriesResults);
    else
        MultiPlayerPostGameResults_ShowGameResults(this, params->gameResults);

    if (InSeries() && !showsSeries)
    {
        XuiControlSetText_Inline(backButton, u"Show series standings");
        backShowsSeries = 1;
    }
    else if (InSeries() && !LastGame())
    {
        XuiControlSetText_Inline(backButton, u"Start next game");
    }
    else
    {
        XuiControlSetText_Inline(backButton, u"Back to lobby");
    }

    XuiElementSetOpacity(saveReplayButton, CanSaveReplay() ? 1.0f : 0.0f);
    XuiSend_XM_CONTROL_SET_ENABLE(saveReplayButton, CanSaveReplay());
    g_replaySavingBox = kNoScene;
    g_albumFullBox = kNoScene;
    return 1;
}

// 0x82585A80, MultiPlayerPostGameResults_CloseSubScenes. Forgets itself as the results scene and closes its boxes.
void MultiPlayerPostGameResults::OnDestroy()
{
    MultiplayerResultsState* const prompts = MultiplayerResults_Get();
    if (sceneId == prompts->sceneId)
        prompts->sceneId = kNoScene;
    CloseBox(g_replaySavingBox);
    CloseBox(g_albumFullBox);
}

// 0x825862E0. Shows or hides the elements elementsShown lists, then leaves once back is pressed, the party's search
// wants it or, while info's leavesAutomatically is set, 5 seconds after it opened.
void MultiPlayerPostGameResults::Update(float)
{
    for (const auto& [field, show] : elementsShown)
    {
        if (XuiElementIsShown(*field) != show)
            XuiElementSetShow(*field, show);
    }
    XuiElementSetShow(waitingText, 0);
    XuiElement_FocusForUser(backButton, userIndex);

    if (!wasBackPressed && g_partyParty->state == kConnected)
    {
        const MatchmakingState* const search = UIManager_Get()->matchmaking;
        wasBackPressed = search->manager->party->state == kConnected && MultiplayerPrompts_GetHostMachineMMState(search);
    }
    const uint64_t elapsed = SystemClock_GetInstance()->GetMilliseconds() - openTime;
    wasBackPressed = wasBackPressed || (Multiplayer_GetInfo()->leavesAutomatically && !transitionState && elapsed >= kAutoLeaveTime);
    if (wasBackPressed)
    {
        if (!hasLeft)
        {
            hasLeft = 1;
            // After a series game, back closes it so the next update shows the series' standings.
            if (backShowsSeries && !showsSeries && InSeries())
            {
                if (childSceneId != kNoScene && (childSceneId & 0xFFFF0000u) < kSceneIdLimit)
                {
                    UIScene_Destroy(UIScene_FromObject(App_FindScene(app, childSceneId)), 1);
                    childSceneId = kNoScene;
                }
                App_CloseScene(app, &sceneId, 1);
                Multiplayer_GetInfo()->showsSeriesResults = 1;
            }
            else
            {
                Audio_PlayCueFromTable(g_frontendSounds, kBackSound);
                SlaveParty_Leave(kLeaveReason);
            }
        }
        wasBackPressed = 0;
    }

    if (!showsSeries)
    {
        MultiPlayerPostGameResults_UpdatePartyUp(this);
        return;
    }
    if (InSeries())
    {
        // Only the host moves the series on; the others wait for it, except after the last game.
        const NetMachine* const local = g_partyParty->localMachine;
        const bool canLeave = LastGame() || (local && local->isHost);
        SetButton(backButton, showsBackButton, canLeave);
        if (canLeave)
        {
            XuiElementSetShow(waitingText, 0);
        }
        else
        {
            XuiElementSetShow(waitingText, 1);
            XuiTextElement_SetText(waitingText, u"Waiting for next game to start");
        }
    }
    else
    {
        XuiElementSetShow(waitingText, 0);
        XuiControlSetText_Inline(backButton, u"Back to lobby");
        SetButton(backButton, showsBackButton, true);
    }
}

// 0x82586760
void MultiPlayerPostGameResults_UpdatePartyUp(MultiPlayerPostGameResults* scene)
{
    if (InSeries() && scene->showsSeries)
        return;
    const PartyMove* const ui = UIManager_Get()->partyMove;
    if (!ui->offersPartyUp)
    {
        SetButton(scene->partyUpButton, scene->showsPartyUpButton, false);
        if (ui->isMoving)
        {
            MultiPlayerPostGameResults_SetStatusText(scene, 3);
            return;
        }
        if (ui->moveEnded)
            MultiPlayerPostGameResults_SetStatusText(scene, ui->moveSucceeded ? 4 : 5);
        else
            HideCaption(scene);
        SetButton(scene->backButton, scene->showsBackButton, true);
        return;
    }
    if (SystemClock_GetInstance()->GetMilliseconds() - ui->offerTime >= kPartyUpTime)
    {
        SetButton(scene->partyUpButton, scene->showsPartyUpButton, false);
        if (ui->wantsPartyUp)
            MultiPlayerPostGameResults_SetStatusText(scene, 2);
        else
            HideCaption(scene);
        return;
    }
    if (ui->wantsPartyUp)
    {
        SetButton(scene->partyUpButton, scene->showsPartyUpButton, false);
        SetButton(scene->backButton, scene->showsBackButton, false);
        MultiPlayerPostGameResults_SetStatusText(scene, 1);
    }
    else
    {
        SetButton(scene->partyUpButton, scene->showsPartyUpButton, true);
        SetButton(scene->backButton, scene->showsBackButton, true);
        MultiPlayerPostGameResults_SetStatusText(scene, 0);
    }
}

// 0x825869D0. Back asks to leave; party up hides both buttons and starts it; save replay saves the game's replay
// under its challenge's names, or says the album is full.
int32_t MultiPlayerPostGameResults::OnPress(void* source, int32_t, uint8_t user)
{
    if (source == backButton)
    {
        if (showsBackButton)
            wasBackPressed = 1;
    }
    else if (source == partyUpButton)
    {
        PartyMove* const ui = UIManager_Get()->partyMove;
        if (ui->offersPartyUp && !ui->wantsPartyUp)
        {
            SetButton(partyUpButton, showsPartyUpButton, false);
            SetButton(backButton, showsBackButton, false);
            PartyMove_RequestPartyUp(ui);
        }
    }
    else if (source == saveReplayButton && CanSaveReplay())
    {
        Profile* const owner = user == kSharedSlot ? g_session.players[0] : Profile_FindLocal(user);
        ReplayAlbum* const album = ReplayAlbum_Get();
        XuiSend_XM_CONTROL_SET_ENABLE(saveReplayButton, 0);
        XuiElementSetOpacity(saveReplayButton, 0.0f);
        const auto saved = static_cast<int32_t>(Array_Count(album->SaveSlotAlbum::usedSlots));
        if (saved < static_cast<int32_t>(album->SaveSlotAlbum::slotCount) && owner)
        {
            char16_t title[kTitleSize] = {};
            GameText_GetIngame("saving_title", title, kTitleSize, 1);
            g_replaySavingBox = MessageBox_ShowWithoutButtons(owner, reinterpret_cast<void*>(ownerWorld), title);
            const CurrentLiveChallenge* const game = Multiplayer_Get();
            char16_t name[kReplayNameSize] = {};
            WString_Printf(name, kReplayNameSize, u"%ls - %ls", game->worldName.c_str(), game->gameName.c_str());
            ReplayAlbum_SaveReplay(album, -1, name, 1, &kNoAsset, 0, kReplaySaveKind, MultiPlayerPostGameResults_OnReplaySaved,
                                   nullptr);
        }
        else
        {
            char16_t text[kFullTextSize] = {};
            LocTextReader_Get(&g_multiplayerText, "mpmenus_SaveReplayAlbumFull", text, kFullTextSize, 1);
            if (owner)
            {
                g_albumFullBox = static_cast<uint32_t>(
                    MessageBox_ShowOneButton(owner, reinterpret_cast<void*>(ownerWorld), text, "replay_saving_full_button",
                                             MultiPlayerPostGameResults_OnAlbumFullClosed, nullptr));
            }
        }
    }
    return 1;
}

// 0x82586D08
void MultiPlayerPostGameResults_ShowSeriesResults(MultiPlayerPostGameResults* scene, const SeriesResults* series)
{
    scene->showsSeries = 1;
    XuiTextElement_SetText(scene->seriesCurrentMatchText, Widen(std::to_string(static_cast<uint32_t>(series->currentRound))).c_str());
    XuiTextElement_SetText(scene->seriesNumMatchesText, Widen(std::to_string(series->roundCount)).c_str());

    for (int32_t i = 0; i < kSides; ++i)
    {
        if (series->hasSides)
        {
            const auto& side = series->sides[series->sidesByPoints[i]];
            MultiPlayerPostGameResults_SetNumberText(&scene->teamScoreTexts[i], static_cast<uint32_t>(side.points), false);
            MultiPlayerPostGameResults_SetFigureColour(&scene->teamFigures[i], g_playerColours[g_sideColours[side.side]]);
            MultiPlayerPostGameResults_SetNumberText(&scene->teamSeriesScoreTexts[i], static_cast<uint32_t>(side.lastPoints), true);
        }
        else
        {
            scene->elementsShown[&scene->teamScoreTexts[i]] = false;
            scene->elementsShown[&scene->teamFigures[i]] = false;
            scene->elementsShown[&scene->teamSeriesScoreTexts[i]] = false;
        }
    }

    const size_t count = series->players.size();
    for (int32_t row = 0; row < kRows; ++row)
    {
        if (static_cast<size_t>(row) >= count)
        {
            HideRow(scene, row);
            continue;
        }
        const SeriesPlayerTotal& entry = SeriesResults_GetPlayerByRank(series, static_cast<uint32_t>(row));
        const Profile* const player = Profile_FindByKey(entry.playerId);
        XuiTextElement_SetText(scene->positionTexts[row], Place(static_cast<uint32_t>(entry.place)));
        MultiPlayerPostGameResults_SetFigureColour(&scene->playerTeamFigures[row], static_cast<uint32_t>(entry.colour));
        SetNameText(scene->nameTexts[row], player);
        MultiPlayerPostGameResults_SetNumberText(&scene->scoreOrTimeTexts[row], static_cast<uint32_t>(entry.points), false);
        MultiPlayerPostGameResults_SetNumberText(&scene->seriesScoreTexts[row], static_cast<uint32_t>(entry.lastPoints), true);
    }
}

// 0x825870D8. Players who quit show "QUIT!" greyed; with showsDnf set, those without finished show "DNF". Modes 1 and 2
// show a score, the others a time with the series score after it.
void MultiPlayerPostGameResults_ShowGameResults(MultiPlayerPostGameResults* scene, const MatchResults* results)
{
    scene->showsSeries = 0;
    if (results->sidePlaceRule == 1)
    {
        // Each side's score and its top four scorers.
        for (int32_t i = 0; i < kSides; ++i)
        {
            const auto& team = results->sides[i];
            const uint32_t colour = g_playerColours[g_sideColours[team.side]];
            MultiPlayerPostGameResults_SetLongText(&scene->teamScoreTexts[i], team.score);
            MultiPlayerPostGameResults_SetFigureColour(&scene->teamFigures[i], colour);
            MultiPlayerPostGameResults_SetFigureColour(&scene->teamScorersFigures[i], colour);
            const auto& scorers = results->scorersBySide[team.side];
            for (int32_t j = 0; j < kScorers; ++j)
            {
                const int32_t slot = i * kScorers + j;
                if (static_cast<size_t>(j) >= scorers.size())
                {
                    scene->elementsShown[&scene->scorerNameTexts[slot]] = false;
                    scene->elementsShown[&scene->scorerScoreTexts[slot]] = false;
                    continue;
                }
                const SideScorer& entry = std::next(scorers.begin(), j)->second;
                SetNameText(scene->scorerNameTexts[slot], Profile_FindByKey(entry.playerId));
                XuiElement_SetTextColor(&scene->scorerNameTexts[slot], g_playerColours[g_sideColours[entry.side]]);
                MultiPlayerPostGameResults_SetLongText(&scene->scorerScoreTexts[slot], static_cast<int32_t>(entry.score));
            }
        }
        return;
    }

    for (int32_t i = 0; i < kSides; ++i)
    {
        if (results->hasSides)
        {
            MultiPlayerPostGameResults_SetLongText(&scene->teamScoreTexts[i], results->sides[i].score);
            MultiPlayerPostGameResults_SetFigureColour(&scene->teamFigures[i], g_playerColours[g_sideColours[results->sides[i].side]]);
        }
        else
        {
            scene->elementsShown[&scene->teamScoreTexts[i]] = false;
            scene->elementsShown[&scene->teamFigures[i]] = false;
        }
    }
    if (results->sidePlaceRule != 0)
    {
        for (int32_t row = 0; row < kRows; ++row)
            HideRow(scene, row);
        return;
    }

    const auto count = static_cast<uint32_t>(results->resultCount);
    for (int32_t row = 0; row < kRows; ++row)
    {
        if (static_cast<uint32_t>(row) >= count)
        {
            HideRow(scene, row);
            continue;
        }
        const PlayerMatchResult& result = MatchResults_GetResult(results, static_cast<uint32_t>(row));
        const Profile* const player = Profile_FindByKey(result.playerId);
        XuiTextElement_SetText(scene->positionTexts[row], Place(static_cast<uint32_t>(result.place)));
        MultiPlayerPostGameResults_SetFigureColour(&scene->playerTeamFigures[row], result.colour);
        SetNameText(scene->nameTexts[row], player);
        if (!result.stayed)
        {
            XuiTextElement_SetText(scene->scoreOrTimeTexts[row], u"QUIT!");
            XuiElement_SetTextColor(&scene->nameTexts[row], kQuitColour);
            XuiElement_SetTextColor(&scene->scoreOrTimeTexts[row], kQuitColour);
            XuiElement_SetTextColor(&scene->seriesScoreTexts[row], kQuitColour);
        }
        const bool dnf = results->showsDnf && !result.finished;
        const bool byScore = results->scoreMode == 1 || results->scoreMode == 2;
        if (byScore)
        {
            if (result.stayed)
            {
                if (dnf)
                    XuiTextElement_SetText(scene->scoreOrTimeTexts[row], u"DNF");
                else
                    MultiPlayerPostGameResults_SetLongText(&scene->scoreOrTimeTexts[row], result.score);
            }
            scene->elementsShown[&scene->seriesScoreTexts[row]] = false;
            continue;
        }
        if (result.stayed)
        {
            if (dnf)
            {
                XuiTextElement_SetText(scene->scoreOrTimeTexts[row], u"DNF");
            }
            else
            {
                char time[kShortTextSize] = {};
                String_AppendTimeMinSec(time, kShortTextSize, result.time, kTimeDecimals);
                XuiTextElement_SetText(scene->scoreOrTimeTexts[row], Widen(time).c_str());
            }
        }
        if (results->hasSides)
            MultiPlayerPostGameResults_SetLongText(&scene->seriesScoreTexts[row], result.score);
        else
            scene->elementsShown[&scene->seriesScoreTexts[row]] = false;
    }
}

// 0x82587978
void MultiPlayerPostGameResults_SetFigureColour(void* const* figure, uint32_t colour)
{
    constexpr int32_t kSolid = 1;
    const float scale[2] = {1.0f, 1.0f};
    const float offset[2] = {0.0f, 0.0f};
    XuiFigure_SetFill(*figure, kSolid, std::rotr(colour, 8), nullptr, 0, 0.0f, scale, offset);
}

// 0x825879D8. Shows the party up caption with the status' text.
void MultiPlayerPostGameResults_SetStatusText(MultiPlayerPostGameResults* scene, uint32_t index)
{
    if (!scene->showsPartyUpCaption)
    {
        XuiElementSetShow(scene->partyUpCaption, 1);
        scene->showsPartyUpCaption = 1;
    }
    if (static_cast<int32_t>(index) == scene->partyUpStatus)
        return;
    char16_t text[kStatusSize] = {};
    LocTextReader_Get(&scene->texts, kStatusKeys[index], text, kStatusSize, 1);
    XuiTextElement_SetText(scene->partyUpCaption, text);
    scene->partyUpStatus = static_cast<int32_t>(index);
}

// 0x82587A78
bool MultiPlayerPostGameResults_OnAlbumFullClosed(void*, Profile*)
{
    g_albumFullBox = kNoScene;
    return true;
}

// 0x82587A98
void MultiPlayerPostGameResults_OnReplaySaved(bool, void*)
{
    CloseBox(g_replaySavingBox);
}

// 0x82587DF0
void MultiPlayerPostGameResults_SetNumberText(void* const* element, uint32_t value, bool plus)
{
    std::u16string text = plus && value ? u"+" : u"";
    text += Widen(std::to_string(value));
    XuiTextElement_SetText(*element, text.c_str());
}

// 0x82587E88
void MultiPlayerPostGameResults_SetLongText(void* const* element, int32_t value)
{
    XuiTextElement_SetText(*element, Widen(std::to_string(value)).c_str());
}
