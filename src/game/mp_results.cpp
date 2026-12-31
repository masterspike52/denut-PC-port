#include "game/mp_results.h"

#include <algorithm>
#include <string>

#include "core/memory.h"
#include "game/achievements.h"
#include "game/app.h"
#include "game/engine.h"
#include "game/live_session.h"
#include "game/loading_screen.h"
#include "game/mp_menu.h"
#include "game/mp_objectives.h"
#include "game/multiplayer.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"
#include "libraries/xui.h"

namespace
{
constexpr int32_t kPlacePoints[8] = {10, 8, 7, 6, 5, 4, 3, 2}; // dword_82101A2C
constexpr int32_t kResultsScene = 97;
constexpr int32_t kWinCue = 14;
constexpr int32_t kLoseCue = 15;
constexpr int32_t kWinsCounter = 4;
constexpr int32_t kWinsForTrophyThomas = 20;
constexpr uint32_t kDlcMapFlagFirst = 1407; // one flag a DLC map, seven of them
constexpr uint32_t kDlcMapFlagCount = 7;

// Signed in, kept, not a guest and not skipping storage.
bool CanEarn(const Profile* player)
{
    return player->isLocal && !player->isAI && !player->isGuest && !player->isSignedOut;
}

// g_slaveParty's state 5 with its session's isRankedMatch set.
bool InLiveSession()
{
    return g_slaveParty->state == 5 && g_slaveParty->session->isRankedMatch;
}

template <typename Visit>
void ForEachResult(const MatchResults* block, Visit visit)
{
    for (const std::vector<PlayerMatchResult>& results : block->resultsByPlace)
        for (const PlayerMatchResult& result : results)
            visit(result);
}

std::u16string Widen(const std::string& text)
{
    return std::u16string(text.begin(), text.end());
}

// The font tag of a g_playerColours colour, the first's for an unknown one.
std::u16string ColourTag(uint32_t colour)
{
    uint32_t index = 0;
    for (uint32_t i = 0; i < 8; ++i)
    {
        if (g_playerColours[i] == colour)
        {
            index = i;
            break;
        }
    }
    return u"<font color=[" + Widen(g_playerColourNames[index]) + u"]>";
}
} // namespace

// 0x824DE080. The std::sort order of a series' players (by key) or sides, most points first.
struct SeriesPointsOrder
{
    SeriesResults* series;
    bool players;

    bool operator()(uint32_t a, uint32_t b) const
    {
        if (players)
            return static_cast<uint32_t>(series->players[b].points) < static_cast<uint32_t>(series->players[a].points);
        return static_cast<uint32_t>(series->sides[b].points) < static_cast<uint32_t>(series->sides[a].points);
    }
};

// 0x824DF6B0. The Xbox clears the side entries, the multimaps and the vectors again after making them.
MatchResults::MatchResults(uint8_t hasSides, uint32_t scoreMode, uint32_t lowerIsBetter, uint32_t sideScoreRule, uint32_t sidePlaceRule, uint8_t showsDnf)
    : hasSides(hasSides), scoreMode(scoreMode), lowerIsBetter(lowerIsBetter), sideScoreRule(sideScoreRule), sidePlaceRule(sidePlaceRule), resultCount(0), showsDnf(showsDnf), playedAgainstDev(0)
{
    for (int i = 0; i < 2; ++i)
    {
        sides[i].side = 0;
        sides[i].score = 0;
        sides[i].place = 0;
        sides[i].finishedCount = 0;
        scorersBySide[i].clear();
    }
    for (std::vector<PlayerMatchResult>& results : resultsByPlace)
        results.clear();
}

void* MatchResults::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void MatchResults::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

// 0x824DF968. The Xbox clears the map, the entries and the vectors again after making them.
SeriesResults::SeriesResults(uint32_t rounds, uint8_t hasSides) : roundCount(rounds), currentRound(0), finishedRounds(0), hasSides(hasSides), sides()
{
    for (uint32_t i = 0; i < 2; ++i)
    {
        sides[i].side = i;
        sidesByPoints.push_back(i);
    }
}

void* SeriesResults::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void SeriesResults::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

// 0x824DCCB0
void SeriesResults_Destroy(SeriesResults* block)
{
    delete block;
}

// 0x82D010C8
MultiplayerResultsState::~MultiplayerResultsState()
{
    delete gameResults;
    if (seriesResults)
        SeriesResults_Destroy(seriesResults);
}

// 0x824DCC38
MultiplayerResultsState* MultiplayerResults_Get()
{
    static MultiplayerResultsState prompts;
    return &prompts;
}

// 0x824DCD68. Closes the scene, then frees both blocks.
void MultiplayerResults_Clear(MultiplayerResultsState* prompts)
{
    if (prompts->sceneId != kNoScene)
    {
        App_CloseScene(g_app, &prompts->sceneId, 1);
        prompts->sceneId = kNoScene;
    }
    delete prompts->gameResults;
    prompts->gameResults = nullptr;
    if (prompts->seriesResults)
        SeriesResults_Destroy(prompts->seriesResults);
    prompts->seriesResults = nullptr;
}

// 0x824DF8E0. Past the last result it returns an empty one.
const PlayerMatchResult& MatchResults_GetResult(const MatchResults* block, uint32_t index)
{
    static const PlayerMatchResult kEmptyResult{}; // 0x82E2B974
    uint32_t before = 0;
    for (const std::vector<PlayerMatchResult>& results : block->resultsByPlace)
    {
        if (index < results.size() + before)
            return results[index - before];
        before += static_cast<uint32_t>(results.size());
    }
    return kEmptyResult;
}

// 0x824DCE18. Records the player's result by place, in a side game also under each side it scored for, and adds it
// to the series; then the series and online achievements.
void MultiplayerResults_RecordPlayer(MultiplayerResultsState* prompts, Profile* player, int32_t side, int32_t colour, int32_t place,
                              int32_t score, const uint32_t* sideScores, float time, uint8_t finished, uint8_t stayed)
{
    MatchResults* const block = prompts->gameResults;
    const bool scored = block->scoreMode == 1 || block->scoreMode == 2;
    PlayerMatchResult result{};
    result.playerId = player->profileKey;
    result.side = side;
    result.colour = colour;
    if (!scored)
        result.score = kPlacePoints[place];
    else if (block->hasSides)
        result.score = static_cast<int32_t>(sideScores[side]);
    else
        result.score = score;
    result.firstSideScore = sideScores[0];
    result.secondSideScore = sideScores[1];
    result.time = time;
    result.place = place;
    result.finished = finished;
    result.stayed = stayed;
    block->resultsByPlace[place].push_back(result);
    ++block->resultCount;
    if (player->hasDevAchievement)
        block->playedAgainstDev = 1;
    if (block->hasSides)
    {
        for (int32_t i = 0; i < 2; ++i)
        {
            const bool take = scored ? static_cast<int32_t>(sideScores[i]) > 0 : side == i;
            if (!take)
                continue;
            const uint32_t key = scored ? sideScores[i] : static_cast<uint32_t>(kPlacePoints[place]);
            block->scorersBySide[i].insert({key, SideScorer{player->profileKey, key, side, time, finished}});
        }
    }

    const bool earns = CanEarn(player);
    if (prompts->isSeries)
    {
        SeriesResults* const series = prompts->seriesResults;
        const int32_t points = stayed ? kPlacePoints[place] : 0;
        const uint32_t key = player->profileKey;
        if (!series->players.count(key))
        {
            SeriesPlayerTotal& entry = series->players[key];
            entry.side = side;
            entry.colour = colour;
            entry.playerId = key;
            series->playersByPoints.push_back(key);
        }
        SeriesPlayerTotal& entry = series->players[key];
        entry.lastPoints = points;
        entry.points += points;
        entry.lastRound = series->currentRound;
        entry.stayed = stayed;
        if (static_cast<uint32_t>(series->finishedRounds + 1) == series->roundCount && earns)
        {
            Player_AwardAchievement(player, 39);
            if (!Multiplayer_GetInfo()->seriesType)
                Player_AwardAchievement(player, 40);
        }
    }
    if (!earns || !InLiveSession() || place != 0)
        return;
    MultiplayerObject* const net = NetPlayer_FindByProfile(player);
    if (!net)
        return;
    if (net->pickedCustomVehicle && !Multiplayer_IsTeamGame())
        Player_AwardAchievement(player, 47);
    if (!Multiplayer_IsTeamGame())
    {
        if (net->goesBackwards)
            Player_AwardAchievement(player, 48);
        if (net->hasNoRide)
            Player_AwardAchievement(player, 49);
    }
}

// 0x824DD340. Settles the sides' order, awards the win achievements, ranks the series' players and sides, and with
// one result's player holding achievement 41 hands it to every player.
void MultiplayerResults_RankAndAward(MultiplayerResultsState* prompts)
{
    MatchResults* const block = prompts->gameResults;
    if (block->hasSides)
    {
        ForEachResult(block, [block](const PlayerMatchResult& result) {
            if (result.finished)
                ++block->sides[result.side].finishedCount;
        });
        if (static_cast<uint32_t>(block->sides[0].place) > static_cast<uint32_t>(block->sides[1].place))
            std::swap(block->sides[0], block->sides[1]);
        if (block->sides[0].place != block->sides[1].place)
        {
            const int32_t winner = block->sides[0].side;
            ForEachResult(block, [winner](const PlayerMatchResult& result) {
                if (result.side != winner)
                    return;
                Profile* const player = Profile_FindByKey(result.playerId);
                if (CanEarn(player) && InLiveSession())
                    Player_AwardAchievement(player, 46);
            });
        }
    }

    ForEachResult(block, [block](const PlayerMatchResult& result) {
        Profile* const player = Profile_FindByKey(result.playerId);
        if (!CanEarn(player))
            return;
        bool won;
        if (block->hasSides)
            won = block->sides[0].place != block->sides[1].place && result.side == block->sides[0].side;
        else
            won = result.place == 0;
        if (!won)
            return;
        ++player->counters[kWinsCounter];
        Player_NoteProgressTime(player);
        if (static_cast<uint32_t>(player->counters[kWinsCounter]) >= kWinsForTrophyThomas)
            Player_AwardAchievement(player, 50);
        const CurrentLiveChallenge* const game = Multiplayer_Get();
        if (!game->isDlc)
            return;
        if (InLiveSession())
            Player_AwardAchievement(player, 59);
        if (game->id + kDlcMapFlagFirst != 0)
            Player_SetFlag(player, 0, game->id + kDlcMapFlagFirst, true);
        bool all = true;
        for (uint32_t flag = kDlcMapFlagFirst; flag < kDlcMapFlagFirst + kDlcMapFlagCount; ++flag)
            all = all && (player->flags->data[flag >> 3] & (1 << (flag & 7)));
        if (all)
            Player_AwardAchievement(player, 60);
    });

    if (prompts->isSeries)
    {
        SeriesResults* const series = prompts->seriesResults;
        if (!series->players.empty())
        {
            std::stable_sort(series->playersByPoints.begin(), series->playersByPoints.end(),
                             SeriesPointsOrder{series, true});
            int32_t place = 0;
            int32_t index = 0;
            int32_t last = series->players[series->playersByPoints.front()].points;
            for (uint32_t key : series->playersByPoints)
            {
                SeriesPlayerTotal& entry = series->players[key];
                if (entry.points != last)
                    place = index;
                last = entry.points;
                entry.previousPlace = entry.place;
                entry.place = place;
                if (entry.lastRound != series->currentRound)
                {
                    entry.lastPoints = 0;
                    entry.stayed = 0;
                }
                ++index;
            }
            ++series->finishedRounds;
            if (series->hasSides)
            {
                const bool tie = block->sides[1].place == block->sides[0].place;
                for (int32_t j = 0; j < 2; ++j)
                {
                    int32_t points = 1;
                    if (!tie)
                        points = static_cast<uint32_t>(block->sides[j].place) >=
                                         static_cast<uint32_t>(block->sides[j ^ 1].place)
                                     ? 0
                                     : 2;
                    auto& entry = series->sides[block->sides[j].side];
                    entry.points += points;
                    entry.lastPoints = points;
                }
                std::stable_sort(series->sidesByPoints.begin(), series->sidesByPoints.end(),
                                 SeriesPointsOrder{series, false});
                int32_t rank = 0;
                int32_t previous = series->sides[series->sidesByPoints.front()].points;
                for (uint32_t sideIndex : series->sidesByPoints)
                {
                    auto& entry = series->sides[sideIndex];
                    if (entry.points != previous)
                        ++rank;
                    previous = entry.points;
                    entry.previousPlace = entry.place;
                    entry.place = rank;
                }
            }
        }
    }

    if (block->playedAgainstDev)
    {
        ForEachResult(block, [](const PlayerMatchResult& result) {
            Profile* const player = Profile_FindByKey(result.playerId);
            player->hasDevAchievement = 1;
            Player_AwardAchievement(player, 41);
        });
    }
}

// 0x824DE110. Whether a signed-in local player placed first or is on the winning side.
bool MultiplayerResults_HasLocalPlayerWonMatch(const MultiplayerResultsState* prompts)
{
    const MatchResults* const block = prompts->gameResults;
    for (uint32_t i = 0; i < static_cast<uint32_t>(block->resultCount); ++i)
    {
        const PlayerMatchResult result = MatchResults_GetResult(block, i);
        const Profile* const player = Profile_FindByKey(result.playerId);
        if (!player->isLocal || player->isAI)
            continue;
        if (!block->hasSides)
        {
            if (!result.place)
                return true;
            continue;
        }
        for (const auto& entry : block->sides)
        {
            if (entry.side == result.side && !entry.place)
                return true;
        }
    }
    return false;
}

// 0x824DE310. Plays the win or lose cue and, with more than one result, queues the win or draw dialog naming the
// winner in their colour; then opens the results scene and online offers the DLC.
void MultiplayerResults_ShowMatchResults(MultiplayerResultsState* prompts, WorldLevel* level)
{
    const MatchResults* const block = prompts->gameResults;
    if (level)
    {
        const bool won = MultiplayerResults_HasLocalPlayerWonMatch(prompts);
        if (level->world)
            LevelGame_PlayCue(level, level->world, won ? kWinCue : kLoseCue);
        if (static_cast<uint32_t>(block->resultCount) > 1)
        {
            std::u16string text;
            AssetId id;
            if (block->hasSides)
            {
                const bool win = block->sides[1].place != block->sides[0].place;
                id = LivePartyParams_Get(win ? "dialog_results_teammatchwin" : "dialog_results_teammatchdraw");
                if (win)
                {
                    const int32_t side = block->sides[0].place ? block->sides[1].side : block->sides[0].side;
                    text = ColourTag(g_playerColours[g_sideColours[side]]) + (side ? g_gruntysGangName : g_banjosBearsName) +
                           u"</font>";
                }
            }
            else
            {
                const bool win = block->resultsByPlace[0].size() == 1;
                id = LivePartyParams_Get(win ? "dialog_results_solomatchwin" : "dialog_results_solomatchdraw");
                if (win)
                {
                    const Profile* const winner = Profile_FindByKey(block->resultsByPlace[0][0].playerId);
                    text = ColourTag(winner->playerColour) + Widen(winner->userName) + u"</font>";
                }
            }
            // Inlined on the Xbox, with the queued check always on.
            Dialog_QueueAsset(level->world->level->dialogQueue, &id, nullptr, g_session.players[0], "", 1,
                                 nullptr, 1, text.empty() ? nullptr : text.c_str(), 0, 1, 0, 0);
        }
    }

    const ResultsSceneParams params{0, block, nullptr, 0};
    const uint32_t count = static_cast<uint32_t>(block->resultCount) + (block->hasSides ? 0 : 8);
    prompts->sceneId = App_OpenScene(g_app, kResultsScene, &params, static_cast<uint32_t>(g_firstPlayerPad),
                                   reinterpret_cast<uintptr_t>(prompts), count, count, 0, 0);
    const CurrentLiveChallenge* const game = Multiplayer_Get();
    if (!g_session.hasFirstPlayer || !game || g_loadedDlcCount > 0 || !game->isDlc)
        return;
    MultiPlayerMenu_c* const menu = UIManager_Get()->menu;
    if (!menu)
        return;
    const std::u16string purchase = MultiPlayerMenu_c_GetMenuText(menu, u"PurchaseDLCQuery", 1);
    const std::u16string finished = MultiPlayerMenu_c_GetMenuText(menu, u"FinishedDLCGameDownloadQuery", 1);
    MultiPlayerMenu_c_AskToBuyDlc(menu, g_session.players[0], finished + purchase);
}

// 0x824DFB10
const SeriesPlayerTotal& SeriesResults_GetPlayerByRank(const SeriesResults* series, uint32_t index)
{
    return series->players.at(series->playersByPoints.at(index));
}

// 0x824DE208. Whether a signed-in local player placed first in the series or is on a first-placed side.
bool MultiplayerResults_HasLocalPlayerWonSeries(const MultiplayerResultsState* prompts)
{
    const SeriesResults* const series = prompts->seriesResults;
    const auto count = static_cast<uint32_t>(series->players.size());
    for (uint32_t i = 0; i < count; ++i)
    {
        const SeriesPlayerTotal entry = SeriesResults_GetPlayerByRank(series, i);
        const Profile* const player = Profile_FindByKey(entry.playerId);
        if (!player->isLocal || player->isAI)
            continue;
        if (!series->hasSides)
        {
            if (!entry.place)
                return true;
            continue;
        }
        for (uint32_t s = 0; s < 2; ++s)
        {
            const auto& side = series->sides[series->sidesByPoints.at(s)];
            if (side.side == static_cast<uint32_t>(entry.side) && !side.place)
                return true;
        }
    }
    return false;
}

// 0x824DEC90
void MultiplayerResults_ShowSeriesResults(MultiplayerResultsState* prompts, WorldLevel* level)
{
    SeriesResults* const series = prompts->seriesResults;
    if (level && static_cast<uint32_t>(series->finishedRounds) == series->roundCount)
    {
        const bool won = MultiplayerResults_HasLocalPlayerWonSeries(prompts);
        if (level->world)
            LevelGame_PlayCue(level, level->world, won ? kWinCue : kLoseCue);
        if (series->players.size() > 1)
        {
            std::u16string text;
            AssetId id;
            if (series->hasSides)
            {
                uint32_t first = 0;
                for (const uint32_t side : series->sidesByPoints)
                    first += series->sides[side].place == 0;
                const bool win = first == 1;
                id = LivePartyParams_Get(win ? "dialog_results_teamserieswin" : "dialog_results_teamseriesdraw");
                if (win)
                {
                    const uint32_t side = series->sides[series->sidesByPoints.at(0)].side;
                    text = ColourTag(g_playerColours[g_sideColours[side]]) + (side ? g_gruntysGangName : g_banjosBearsName) +
                           u"</font>";
                }
            }
            else
            {
                uint32_t first = 0;
                for (const uint32_t key : series->playersByPoints)
                    first += series->players[key].place == 0;
                const bool win = first == 1;
                id = LivePartyParams_Get(win ? "dialog_results_soloserieswin" : "dialog_results_soloseriesdraw");
                if (win)
                {
                    const Profile* const winner = Profile_FindByKey(series->players[series->playersByPoints.at(0)].playerId);
                    text = ColourTag(winner->playerColour) + Widen(winner->userName) + u"</font>";
                }
            }
            // Inlined on the Xbox, with the queued check always on.
            Dialog_QueueAsset(level->world->level->dialogQueue, &id, nullptr, g_session.players[0], "", 1,
                                 nullptr, 1, text.empty() ? nullptr : text.c_str(), 0, 1, 0, 0);
        }
    }

    const ResultsSceneParams params{1, prompts->gameResults, series, 0};
    const uint32_t count = static_cast<uint32_t>(series->players.size()) + (series->hasSides ? 0 : 8);
    prompts->sceneId = App_OpenScene(g_app, kResultsScene, &params, static_cast<uint32_t>(g_firstPlayerPad),
                                   reinterpret_cast<uintptr_t>(prompts), count, count, 0, 0);
}

// 0x825891B0. The current row's player, found by the series or else the game's results, must have a gamercard.
void MultiPlayerResults_AddGamercardButtonLabels(MultiPlayerResults* scene, ButtonBarLabels* labels)
{
    const MultiPlayerResults_List* const list = scene->shownList;
    const int32_t current = XuiList_GetCurrentItem(list->object);
    if (current < 0)
        return;
    uint32_t key = 0;
    if (list->seriesResults)
        key = SeriesResults_GetPlayerByRank(list->seriesResults, static_cast<uint32_t>(current)).playerId;
    else if (list->gameResults)
        key = MatchResults_GetResult(list->gameResults, static_cast<uint32_t>(current)).playerId;
    else
        return;
    const Profile* const player = Profile_FindByKey(key);
    if (!player)
        return;
    const Profile* const owner = scene->userIndex == kSharedSceneSlot ? g_session.players[0] : Profile_FindLocal(scene->userIndex);
    if (!owner || !Profile_HasGamercard(player))
        return;
    if (!g_isSignOutPending && !owner->profileViewingPrivilege)
        labels->y = scene->fromLoading ? "mpfrontend_gamercard" : "mpfrontend_shortgamercard";
    if (!scene->fromLoading)
        labels->rightBumper = "mpfrontend_playerfeedback";
}
