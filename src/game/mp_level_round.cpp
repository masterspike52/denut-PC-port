#include "game/mp_level_game.h"

#include <algorithm>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "core/frame_timer.h"
#include "core/system_clock.h"
#include "game/chal_score_time.h"
#include "game/entity.h"
#include "game/finish_positions.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/mp_objectives.h"
#include "game/mp_results.h"
#include "game/multiplayer.h"
#include "game/net_game_fields.h"
#include "game/objects.h"
#include "game/party_slave.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"

// Never written; state 18's finish countdown starts from it when the start record's usesCustomFinishLimit is set.
int32_t g_finishTimeLimit;

namespace
{
constexpr int32_t kGameRecordStart = 1;
constexpr uint32_t kPlayerValues = 8;
constexpr int kSides = 2;
constexpr int32_t kNoSide = -1;
constexpr int32_t kGameStateOver = 5; // LevelGameObject_GetLoadState's state once the game is over
constexpr uint32_t kTimeColour = 0xFFFFFFFF;      // dword_82D9F07C
constexpr uint32_t kTimeLimitColour = 0xE02020FF; // dword_82D9F080
constexpr uint32_t kRowColour = 255;
constexpr uint32_t kPressedPositions = 0x1; // the pad bit that shows and hides the finish positions
constexpr int32_t kCueMovedUp = 9;
constexpr int32_t kCueMovedDown = 10;
constexpr int32_t kCueRoundOver = 16;
constexpr int32_t kCueGameOver = 17; // also a group's time being up
constexpr int32_t kCueTimeRunningOut = 18;
constexpr int32_t kCountdownStyle = 6;
constexpr int32_t kNoRating = 4;
constexpr uint32_t kRefreshMs = 1000;
constexpr uint32_t kPositionsShownMs = 5000;
constexpr uint32_t kEndHoldMs = 1500;
constexpr float kCountdownFrom = 30.5f;
constexpr float kNoLimit = 100000000.0f;
constexpr float kFullScoreTime = 60.0f; // below it, a group's time up waits for every player's 0x420 field
constexpr int32_t kPlacePoints[8] = {10, 8, 7, 6, 5, 4, 3, 2}; // dword_82101A2C, by place
constexpr int32_t kSideWidths[2] = {1, 16};                   // dword_82122040
constexpr uint32_t kElementTime = 0xC8; // the score and time scene's time text

// The inlined walk to the game's first type 1 record; null without one.
const ChallengeGameRecord* StartRecord(const WorldLevel* level)
{
    const ChallengeGameRecord* record = level->gameRecords;
    while (record && record->type && record->type != kGameRecordStart)
        record = reinterpret_cast<const ChallengeGameRecord*>(reinterpret_cast<const uint8_t*>(record) +
                                                                   record->size);
    return record && record->type == kGameRecordStart ? record : nullptr;
}

// The level's 0x1DD0 entry for the group, or null.
const ObjectiveGroupLink* FindFollow(const WorldLevel* level, int32_t group)
{
    for (uint32_t i = 0; i < level->groupLinkCount; ++i)
    {
        if (level->groupLinks[i].groupId == group)
            return &level->groupLinks[i];
    }
    return nullptr;
}

std::u16string Widen(const std::string& text)
{
    return std::u16string(text.begin(), text.end());
}

std::u16string Digits(uint32_t value)
{
    return Widen(std::to_string(value));
}

void PlayCue(WorldLevel* level, int32_t cue)
{
    if (level->world)
        LevelGame_PlayCue(level, level->world, cue);
}

// Online, closes the pause menu while it's open and not closing.
void ClosePauseMenu()
{
    if (g_isOnline && g_pauseScene != 0xFFFFFFFFu && g_pauseMenuClosing == 0)
        PauseMenu_Close(PauseMenu_GetPlayer(), 1);
}

// Inlined on the Xbox, with the queued check on.
void QueueDialog(WorldLevel* level, uint32_t id, Profile* player, const std::u16string& text)
{
    Dialog_QueueAsset(level->world->level->dialogQueue, &id, nullptr, player, "", 1, nullptr, 0, text.c_str(), 0,
                         1, 0, 0);
}

uint32_t RoundedSeconds(float time)
{
    return static_cast<uint32_t>(static_cast<int64_t>(time + 0.5f));
}

void HideRow(Profile* player, uint32_t row)
{
    if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player))
        ChalScoreTime_c_HideRow(scene, row);
}
} // namespace

// 0x82503930. The end countdown's callback, with the level as its context.
void LevelGame_OnEndCountdownDone(GameWorld* context, Profile* player)
{
    ChallengePlayer& placed =
        reinterpret_cast<WorldLevel*>(context)->players[Session_LookupPlayerValue(player)];
    placed.endCountdownDone = 1;
    placed.allowsScoreScenes = 1;
    placed.wantsFinishPositions = 1;
}

// 0x82553A08. Replaces the player's countdown with the round's end one, with the level as its context.
void LevelGame_ShowEndCountdown(Profile* player, WorldLevel* level)
{
    if (IngameView_GetCountdownScene(g_app->layoutStack, player))
        IngameView_HideCountdown(g_app->layoutStack, player, 1);
    ChallengeCountdownParams params{};
    params.onDone = LevelGame_OnEndCountdownDone;
    params.context = reinterpret_cast<GameWorld*>(level);
    params.player = player;
    params.state = kCountdownStyle;
    params.rating = kNoRating;
    params.result = 0.0f;
    params.isScore = 0;
    params.nameKey = "";
    params.showsMedals = 0;
    params.endsByItself = 1;
    IngameView_ShowCountdown(g_app->layoutStack, player, &params);
}

// 0x825043B0. The player's score: in a team game, its pair's entry for its side.
int32_t LevelGame_GetPlayerScore(const WorldLevel* level, Profile* player)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    const ChallengePlayer& placed = level->players[value];
    return level->isTeamGame ? placed.sideScores[placed.side] : level->playerScores[value].score;
}

// 0x82504298. Times the round; past the start record's limit it stops there and says so. Unfinished players keep
// the round's time, and a timed group its own.
bool LevelGame_UpdateRoundTime(WorldLevel* level, ObjectiveGroup* group)
{
    bool over = false;
    const uint64_t now = PausableTimer_GetElapsed(Multiplayer_GetPlayTimer());
    const float elapsed = static_cast<float>(static_cast<double>(now - level->roundStartTime)) * 0.001f;
    level->gameTime = elapsed;
    const ChallengeGameRecord* const record = StartRecord(level);
    if (record->timeLimit > 0.0f && elapsed > record->timeLimit)
    {
        level->gameTime = record->timeLimit;
        over = true;
    }
    for (uint32_t v = 0; v < kPlayerValues; ++v)
    {
        if (level->playerScores[v].isPlaying && !level->players[v].hasFinished[0])
            level->playerScores[v].time = level->gameTime;
    }
    if (group->hasTimeLimit)
        group->elapsedTime = static_cast<float>(static_cast<double>(now - static_cast<uint64_t>(group->startTime))) * 0.001f;
    return over;
}

// 0x82504418. Whether a places before b: by being in the round, then by the start record's rankMode (0 finishing
// and time, 1 score, 2 finishing and score) in its lowerIsBetter's order.
bool LevelGame_IsPlayerAhead(WorldLevel* level, Profile* a, Profile* b)
{
    const uint32_t va = Session_LookupPlayerValue(a);
    const uint32_t vb = Session_LookupPlayerValue(b);
    const bool inA = level->playersInRound[va] != 0;
    if (inA != (level->playersInRound[vb] != 0))
        return inA;
    const uint32_t mode = static_cast<uint32_t>(StartRecord(level)->rankMode);
    const int32_t order = StartRecord(level)->lowerIsBetter;
    const uint8_t doneA = level->players[va].hasFinished[0];
    const uint8_t doneB = level->players[vb].hasFinished[0];
    const float timeA = level->playerScores[va].time;
    const float timeB = level->playerScores[vb].time;
    if (mode == 0)
    {
        if (doneA != doneB)
            return order == 1 ? doneA != 0 : doneA == 0;
        if (doneA)
            return order == 1 ? timeA < timeB : timeA > timeB;
        return LevelGame_GetPlayerScore(level, a) > LevelGame_GetPlayerScore(level, b);
    }
    if (mode == 1)
    {
        if (order == 1 && doneA != doneB)
            return doneA != 0;
        const int32_t scoreA = LevelGame_GetPlayerScore(level, a);
        const int32_t scoreB = LevelGame_GetPlayerScore(level, b);
        if (order == 0)
        {
            // The Xbox reads the follow entry unchecked.
            if (doneA == doneB && scoreA == scoreB && FindFollow(level, level->currentGroupId)->combineMode == 2)
                return timeA > timeB;
            return scoreA > scoreB;
        }
        if (order != 1)
            return false;
        return scoreA != scoreB ? scoreA < scoreB : timeA < timeB;
    }
    if (mode != 2)
        return false;
    if (doneA != doneB)
        return doneA != 0;
    if (!doneA)
        return false;
    const int32_t scoreA = LevelGame_GetPlayerScore(level, a);
    const int32_t scoreB = LevelGame_GetPlayerScore(level, b);
    if (scoreA == scoreB)
        return timeA < timeB;
    if (order == 0)
        return scoreA > scoreB;
    return order == 1 && scoreA < scoreB;
}

// 0x82504728. The game over order of two player values: by the place the game object sent, those without one last.
bool LevelGame_IsPlayerAheadInResults(WorldLevel* level, uint32_t a, uint32_t b)
{
    LevelGameNetFields* const fields = LevelGameFields(level->netGame);
    bool hasA = false;
    bool hasB = false;
    int32_t placeA = 0;
    int32_t placeB = 0;
    int32_t score = 0;
    int32_t pair[2] = {};
    float time = 0.0f;
    bool finished = false;
    bool stayed = false;
    LevelGameObject_ReadPlayerResult(&fields->playerResults[a], &hasA, &placeA, &score, pair, &time, &finished, &stayed);
    LevelGameObject_ReadPlayerResult(&fields->playerResults[b], &hasB, &placeB, &score, pair, &time, &finished, &stayed);
    if (hasA != hasB)
        return hasA;
    return hasA && static_cast<uint32_t>(placeA) < static_cast<uint32_t>(placeB);
}

// 0x82504A10. The game over order of the sides, by the place the game object sent.
bool LevelGame_IsSideAheadInResults(WorldLevel* level, uint32_t a, uint32_t b)
{
    int32_t placeA = 0;
    int32_t placeB = 0;
    int32_t score = 0;
    LevelGameObject_ReadTeamResult(level->netGame, static_cast<int32_t>(a), &placeA, &score);
    LevelGameObject_ReadTeamResult(level->netGame, static_cast<int32_t>(b), &placeB, &score);
    return static_cast<uint32_t>(placeA) < static_cast<uint32_t>(placeB);
}

// 0x82504840. Whether side a places before side b, by the start record's rankMode, lowerIsBetter and sideScoreRule.
bool LevelGame_IsSideAhead(WorldLevel* level, uint32_t a, uint32_t b)
{
    const ChallengeGameRecord* const record = StartRecord(level);
    const int32_t mode = record->rankMode;
    const int32_t order = record->lowerIsBetter;
    const uint32_t sum = record->sideScoreRule;
    const auto& sideA = level->sides[a];
    const auto& sideB = level->sides[b];
    if (mode == 2)
    {
        if (sideA.finishedCount != sideB.finishedCount)
            return static_cast<uint32_t>(sideA.finishedCount) > static_cast<uint32_t>(sideB.finishedCount);
        if (sideA.finishedScore == sideB.finishedScore)
            return false;
        if (order == 0)
            return sideA.finishedScore > sideB.finishedScore;
        return order == 1 && sideA.finishedScore < sideB.finishedScore;
    }
    if (sideA.score == sideB.score && sum == 2)
    {
        if (sideA.finishedCount == sideB.finishedCount)
            return sideA.slowestTime < sideB.slowestTime;
        return static_cast<uint32_t>(sideA.finishedCount) > static_cast<uint32_t>(sideB.finishedCount);
    }
    if (mode && (mode != 1 || order))
    {
        if (sideA.allFinished != sideB.allFinished)
            return sideA.allFinished != 0;
        return sideA.score < sideB.score;
    }
    return sideA.score > sideB.score;
}

// 0x82507E20. Unless the player has left or is an AI, plays the round's end cue, hides the score and time scene and
// shows the end countdown once; after the last round its award and finish positions go too.
void LevelGame_EndPlayersRound(WorldLevel* level, Profile* player, bool last)
{
    const uint32_t value = Session_LookupPlayerValue(player);
    MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(value));
    if (!net || static_cast<uint8_t>(PlayerFields(net)->isAi()->GetLocalValue()))
        return;
    ChallengePlayer& placed = level->players[value];
    if (placed.endCountdownShown)
        return;
    PlayCue(level, last ? kCueGameOver : kCueRoundOver);
    placed.allowsScoreScenes = 0;
    LevelGame_ShowEndCountdown(player, level);
    placed.endCountdownShown = 1;
    if (last)
    {
        IngameView_HideScoreTimeAward(player);
        placed.scoreTimeShown = 0;
        IngameView_HideFinishPositions(player);
        placed.finishPositionsShown = 0;
    }
}

// 0x82506208. Ends the round: shows its last state, the end countdown to every player, ends the group's objectives
// and moves the game to state 19.
void LevelGame_EndRound(WorldLevel* level, const std::vector<uint32_t>& players,
                                const std::vector<uint32_t>& sides)
{
    ClosePauseMenu();
    ObjectiveGroup* const group = LevelGame_FindObjectiveGroup(level, level->currentGroupId);
    LevelGame_UpdateScoreScenes(level, group, players, sides, true);
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
        LevelGame_EndPlayersRound(level, g_session.players[i], true);
    if (group)
    {
        for (uint32_t i = 0; i < group->objectiveCount; ++i)
            Objective_Stop(group->objectives[i]);
    }
    LevelGame_SetState(level, 19);
}

// 0x82506320. Shows or hides each player's finish positions: the pad toggles them while allowsScoreScenes lets them
// show, and they refresh each second; an unfinished player's go 5 seconds after they showed.
void LevelGame_UpdateFinishPositions(WorldLevel* level, const std::vector<uint32_t>& players,
                                          uint64_t now)
{
    if (!level->gameRecords)
        return;
    const ChallengeGameRecord* const record = StartRecord(level);
    if (level->isTeamGame && record->sidePlaceRule)
        return;
    bool refresh = false;
    for (ChallengePlayer& placed : level->players)
    {
        if (placed.refreshesFinishPositions)
        {
            refresh = true;
            placed.refreshesFinishPositions = 0;
        }
    }
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        ChallengePlayer& placed = level->players[value];
        if (placed.profile->isAI)
            continue;
        Entity* const entity = level->playerEntities[value];
        if (Entity_IsLocalHumanPlayer(entity))
        {
            const PadState& pad = entity->pad->state;
            const bool pressed = (pad.samples[pad.latestIndex].pressed & kPressedPositions) != 0;
            bool fill = false;
            if (placed.finishPositionsShown)
            {
                if (pressed || !placed.allowsScoreScenes)
                {
                    IngameView_HideFinishPositions(player);
                    placed.finishPositionsShown = 0;
                }
                else
                {
                    fill = static_cast<uint32_t>(now - level->scoreRefreshTime) >= kRefreshMs;
                }
                if (refresh)
                    placed.finishPositionsTime = now;
            }
            else if ((pressed || refresh || placed.wantsFinishPositions) && placed.allowsScoreScenes)
            {
                const int32_t mode = StartRecord(level)->rankMode;
                IngameView_ShowFinishPositions(player, static_cast<int32_t>(level->onlinePlayerCount), mode == 1 || mode == 2);
                fill = true;
                placed.wantsFinishPositions = 0;
                placed.finishPositionsShown = 1;
                placed.finishPositionsTime = now;
            }
            if (fill)
            {
                uint32_t row = 0;
                for (const uint32_t other : players)
                {
                    const ChallengePlayer& entry = level->players[other];
                    const int32_t score = LevelGame_GetPlayerScore(level, entry.profile);
                    bool shown = entry.hasFinished[0] != 0;
                    if (entry.profile->isLocal)
                        shown = entry.hasFinished[0] && !entry.finishScoreSent;
                    IngameView_SetFinishPositionsRow(player, row, shown, entry.place,
                                                                  static_cast<uint32_t>(entry.color),
                                                                  entry.profile->userName.c_str(), score,
                                                                  level->playersInRound[other] != 0);
                    ++row;
                }
            }
        }
        if (!placed.hasFinished[0] && placed.finishPositionsShown && static_cast<uint32_t>(now - placed.finishPositionsTime) > kPositionsShownMs)
        {
            IngameView_HideFinishPositions(player);
            placed.finishPositionsShown = 0;
        }
    }
}

// 0x82506808. Each player's score and time scene while allowsScoreScenes is set, the time in a warning colour near a
// limit. Each second or when forced it shows the player's neighbours in the order (the sides' in a team game).
void LevelGame_UpdateScoreScenes(WorldLevel* level, ObjectiveGroup* group,
                                   const std::vector<uint32_t>& players, const std::vector<uint32_t>& sides,
                                   bool force)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    LevelGame_UpdateFinishPositions(level, players, now);
    const float limit = StartRecord(level)->timeLimit;
    ViewportLayoutStack* const owner = g_app->layoutStack;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        ChallengePlayer& placed = level->players[value];
        ChallengePlayerScores& scores = level->playerScores[value];
        if (placed.profile->isAI)
            continue;
        if (placed.allowsScoreScenes != placed.scoreTimeShown)
        {
            if (!placed.allowsScoreScenes)
            {
                IngameView_HideScoreTimeAward(player);
                placed.scoreTimeShown = 0;
                continue;
            }
            LevelGame_ShowScoreTime(level, player);
            force = true;
            placed.scoreTimeShown = 1;
        }
        uint32_t colour = kTimeColour;
        const bool award = StartRecord(level)->isTimeLimited && level->showsGameTime;
        const int32_t mode = StartRecord(level)->rankMode;
        const float left = limit <= 0.0f ? 0.0f : limit - level->gameTime;
        const bool counting = limit > 0.0f && left <= kCountdownFrom;
        float time;
        if (!counting && !level->finishCountdownRunning && (!group || !group->hasTimeLimit))
        {
            time = limit > 0.0f && mode == 1 ? left : scores.time;
        }
        else
        {
            // The Xbox reads the group unchecked here.
            if (!group->hasTimeLimit && !level->playedTimeRunningOutCue)
            {
                level->playedTimeRunningOutCue = 1;
                PlayCue(level, kCueTimeRunningOut);
            }
            time = kNoLimit;
            colour = kTimeLimitColour;
            if (counting && left <= kNoLimit)
                time = left;
            if (level->finishCountdownRunning && time >= level->finishTimeLeft)
                time = level->finishTimeLeft;
            if (group->hasTimeLimit && time >= group->timeLimit - group->elapsedTime)
                time = group->timeLimit - group->elapsedTime;
            if (level->finishCountdownRunning && !level->queuedFinishDialog)
            {
                const uint32_t id = Multiplayer_Get()->fastestFinisherDialog;
                if (id)
                {
                    Profile* const leader = level->players[level->fastestPlayer].profile;
                    uint32_t index = 0;
                    while (g_playerColours[index] != leader->playerColour)
                    {
                        if (++index >= 8)
                        {
                            index = 0;
                            break;
                        }
                    }
                    time = std::max(time, 0.0f);
                    const std::u16string text = u"<font color=[" + Widen(g_playerColourNames[index]) + u"]>" +
                                                Widen(leader->userName) + u"</font>" + u"|" +
                                                Digits(RoundedSeconds(time));
                    for (uint32_t slot = 0; slot < 2; ++slot)
                    {
                        Profile* const local = Session_GetLocalPlayerInSlot(slot, true);
                        if (local && local != leader)
                            QueueDialog(level, id, local, text);
                    }
                }
                level->queuedFinishDialog = 1;
            }
            if (counting && !level->queuedTimeRunningOutDialog)
            {
                const uint32_t id = LivePartyParams_Get("dialog_timerunningout");
                time = std::max(time, 0.0f);
                const std::u16string text = Digits(RoundedSeconds(time));
                for (uint32_t slot = 0; slot < 2; ++slot)
                {
                    if (Profile* const local = Session_GetLocalPlayerInSlot(slot, true))
                        QueueDialog(level, id, local, text);
                }
                level->queuedTimeRunningOutDialog = 1;
            }
        }
        time = std::max(time, 0.0f);
        scores.shownTime = time;
        if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
            ChalScoreTime_c_SetTime(scene, time);
        ChalScoreTime_c_ShowTimeForPlayer(player, award);
        if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(owner, player))
            XuiElement_SetTextColor(&static_cast<ChalScoreTime*>(scene)->elements[(kElementTime - 0xC0) / 4], colour);
    }

    if (!force && static_cast<uint32_t>(now - level->scoreRefreshTime) < kRefreshMs)
        return;
    level->scoreRefreshTime = now;
    for (uint32_t i = 0; i < level->sessionPlayerCount; ++i)
    {
        Profile* const player = g_session.players[i];
        const uint32_t value = Session_LookupPlayerValue(player);
        const ChallengePlayer& placed = level->players[value];
        if (placed.profile->isAI || !placed.scoreTimeShown)
            continue;
        if (Multiplayer_IsTeamGame())
        {
            // The player's side and the one before it, or the next one when it leads.
            int32_t rows[2] = {kNoSide, kNoSide};
            for (auto it = sides.begin(); it != sides.end(); ++it)
            {
                if (static_cast<int32_t>(*it) != placed.side)
                    continue;
                if (it == sides.begin())
                {
                    rows[0] = placed.side;
                    if (it + 1 != sides.end())
                        rows[1] = static_cast<int32_t>(*(it + 1));
                }
                else
                {
                    rows[1] = placed.side;
                    rows[0] = static_cast<int32_t>(*(it - 1));
                }
            }
            for (uint32_t row = 0; row < 2; ++row)
            {
                const int32_t side = rows[row];
                bool shown = true;
                if (!Multiplayer_IsCoopGame() && side != kNoSide)
                    shown = level->sides[side].playerCount != 0;
                if (side == kNoSide || !shown)
                {
                    HideRow(player, row);
                    continue;
                }
                const uint32_t sideColour = g_playerColours[g_sideColours[side]];
                const std::u16string name = side ? g_gruntysGangName : g_banjosBearsName;
                ChalScoreTime_c_ShowRowForPlayer(player, row, level->sides[side].score, level->sides[side].place,
                                         kRowColour, sideColour, name.c_str());
            }
            continue;
        }
        // The player and the one after it when it leads, else the leader and the player.
        int32_t rows[2] = {-1, -1};
        for (auto it = players.begin(); it != players.end(); ++it)
        {
            if (*it != value)
                continue;
            if (it == players.begin())
            {
                rows[0] = static_cast<int32_t>(value);
                if (it + 1 != players.end())
                    rows[1] = static_cast<int32_t>(*(it + 1));
            }
            else
            {
                rows[1] = static_cast<int32_t>(value);
                rows[0] = static_cast<int32_t>(players.front());
            }
        }
        for (uint32_t row = 0; row < 2; ++row)
        {
            const int32_t other = rows[row];
            if (other == -1 || !level->playersInRound[other])
            {
                HideRow(player, row);
                continue;
            }
            const ChallengePlayer& entry = level->players[other];
            const std::u16string name = Widen(entry.profile->userName);
            ChalScoreTime_c_ShowRowForPlayer(player, row, level->playerScores[other].score, entry.place, kRowColour,
                                     static_cast<uint32_t>(entry.color), name.c_str());
        }
    }
}

// 0x82504EC8. State 18, online: once the game is over, ends the round in the game object's order. Else it times the
// round, places the players and sides, counts down after a finish, and decides when the round or game ends: the
// owner then sends every result, or else moves the round on once every machine has caught up.
void LevelGame_StepPlayingOnline(WorldLevel* level)
{
    MultiplayerObject* const game = level->netGame;
    if (LevelGameObject_GetLoadState(game) == kGameStateOver)
    {
        std::vector<uint32_t> players;
        for (uint32_t v = 0; v < kPlayerValues; ++v)
        {
            if (level->playerScores[v].isPlaying)
                players.push_back(v);
        }
        std::stable_sort(players.begin(), players.end(),
                         [level](uint32_t a, uint32_t b) { return LevelGame_IsPlayerAheadInResults(level, a, b); });
        std::vector<uint32_t> sides;
        if (Multiplayer_IsTeamGame())
        {
            sides = {0, 1};
            std::stable_sort(sides.begin(), sides.end(),
                             [level](uint32_t a, uint32_t b) { return LevelGame_IsSideAheadInResults(level, a, b); });
        }
        LevelGame_EndRound(level, players, sides);
        MultiplayerSession_SetMatchOver(g_slaveParty);
        return;
    }

    const uint64_t now = PausableTimer_GetElapsed(Multiplayer_GetPlayTimer());
    if (!static_cast<uint32_t>(level->roundStartTime))
        level->roundStartTime = now;
    GameWorld* const world = level->world;
    const float dt = level->clockHolds || world->clock.stopTime > 0.0f ? 0.0f : world->clock.timeScale * g_frameTime;
    LevelGame_UpdatePauseAndRewind(level);
    ObjectiveGroup* group = LevelGame_FindObjectiveGroup(level, level->currentGroupId);
    const bool timedOut = LevelGame_UpdateRoundTime(level, group);
    if (LevelGameObject_UpdateRound(game) > static_cast<uint32_t>(level->roundIndex))
    {
        LevelGame_StartNextGroup(level, group);
        group = LevelGame_FindObjectiveGroup(level, level->currentGroupId);
    }
    LevelGame_StepObjectives(level, group, dt);

    // The local players send their scores; once the game object has a player's final one, its round is over.
    std::vector<uint32_t> players;
    for (uint32_t v = 0; v < kPlayerValues; ++v)
    {
        if (!level->playerScores[v].isPlaying)
            continue;
        Profile* const player = Session_FindPlayerByValue(static_cast<int32_t>(v));
        if (level->playersInRound[v])
        {
            MultiplayerObject* const net = NetPlayer_FindBySlot(static_cast<int32_t>(v));
            if (!net)
                continue; // the player has just left
            if (NetObj_IsLocal(net))
            {
                LevelGame_UpdatePlayerTotals(level, player);
                NetPlayer_SetScore(net, level->playerScores[v].score, level->players[v].sideScores);
            }
            NetMachine* const machine = game->fields->owner;
            if (level->players[v].finishScoreSent && NetField_HasReachedMachine(&SlavePlayerFields(net)->playerState, machine))
            {
                ClosePauseMenu();
                LevelGame_EndPlayersRound(level, player, false);
                level->players[v].finishScoreSent = 0;
            }
        }
        players.push_back(v);
    }
    std::stable_sort(players.begin(), players.end(), [level](uint32_t a, uint32_t b) {
        return LevelGame_IsPlayerAhead(level, Session_FindPlayerByValue(static_cast<int32_t>(a)),
                                          Session_FindPlayerByValue(static_cast<int32_t>(b)));
    });

    // Places, shared by ties, with a cue as a local player's place changes; the fastest finisher leads.
    bool anyDone = false;
    float fastest = 0.0f;
    int32_t place = 0;
    for (uint32_t i = 0; i < players.size(); ++i)
    {
        const uint32_t value = players[i];
        ChallengePlayer& placed = level->players[value];
        if (placed.hasFinished[0])
        {
            anyDone = true;
            if (fastest == 0.0f || level->playerScores[value].time < fastest)
            {
                fastest = level->playerScores[value].time;
                level->fastestPlayer = static_cast<int32_t>(value);
            }
        }
        bool cues = false;
        if (level->gameRecords)
        {
            // The Xbox reads the record unchecked in a team game.
            cues = !level->isTeamGame || !StartRecord(level)->sidePlaceRule;
        }
        if (cues && placed.profile->isLocal && !placed.profile->isAI && placed.place != place)
            PlayCue(level, place < placed.place ? kCueMovedUp : kCueMovedDown);
        placed.place = place;
        if (i + 1 != players.size() &&
            LevelGame_IsPlayerAhead(level, Session_FindPlayerByValue(static_cast<int32_t>(value)),
                                       Session_FindPlayerByValue(static_cast<int32_t>(players[i + 1]))))
            place = static_cast<int32_t>(i + 1);
    }

    // After the first finish the rest have the start record's time, counted from the fastest finish.
    const ChallengeGameRecord* const record = StartRecord(level);
    const float finishLimit = record->usesCustomFinishLimit ? static_cast<float>(g_finishTimeLimit) : record->finishLimit;
    if (finishLimit > 0.0f && anyDone)
    {
        float since = static_cast<float>(static_cast<double>(now - level->roundStartTime)) * 0.001f - fastest;
        if (since <= 0.0f)
            since = 0.0f;
        level->finishTimeLeft = finishLimit - since;
        if (!level->finishCountdownRunning)
        {
            LevelScript* const script = world ? &world->level->script : Level_CurrentScript();
            if (script && script->keepsHandles && !script->isReplay)
                script->forcedTimeRecords = 3;
        }
        level->finishCountdownRunning = 1;
    }

    // With teams, the sides' totals by the record's rankMode and sideScoreRule (0 or 2 add up, 1 keeps the best), then
    // their places; a side reaching its targetScore has won.
    std::vector<uint32_t> sides;
    bool won = false;
    if (level->isTeamGame)
    {
        const int32_t mode = StartRecord(level)->rankMode;
        for (int s = 0; s < kSides; ++s)
        {
            auto& side = level->sides[s];
            if (!side.hasNoPlayers)
            {
                side.score = 0;
                side.finishedScore = 0;
            }
            side.slowestTime = 0.0f;
            side.finishedCount = 0;
            side.allFinished = 1;
            const uint32_t sum = StartRecord(level)->sideScoreRule;
            for (uint32_t v = 0; v < kPlayerValues; ++v)
            {
                if (!level->playerScores[v].isPlaying)
                    continue;
                const ChallengePlayer& placed = level->players[v];
                const bool counts = mode == 1 || placed.side == s;
                if (counts && !(placed.side == 1 && level->sides[1].hasNoPlayers))
                {
                    int32_t points;
                    if (mode == 1 || mode == 2)
                    {
                        points = placed.sideScores[s];
                    }
                    else
                    {
                        MultiplayerResults_Get();
                        points = kPlacePoints[placed.place];
                    }
                    if (sum == 1)
                    {
                        side.score = std::max(side.score, points);
                        // The Xbox adds the greater of the two to finishedScore.
                        if (placed.hasFinished[0])
                            side.finishedScore += std::max(side.finishedScore, points);
                    }
                    else if (sum < 3)
                    {
                        side.score += points;
                        if (placed.hasFinished[0])
                            side.finishedScore += points;
                    }
                }
                if (placed.side == s)
                {
                    if (placed.hasFinished[0])
                    {
                        ++side.finishedCount;
                        side.slowestTime = std::max(side.slowestTime, level->playerScores[v].time);
                    }
                    else
                    {
                        side.allFinished = 0;
                    }
                }
            }
        }
        sides = {0, 1};
        std::stable_sort(sides.begin(), sides.end(),
                         [level](uint32_t a, uint32_t b) { return LevelGame_IsSideAhead(level, a, b); });
        int32_t rank = 0;
        for (uint32_t i = 0; i < sides.size(); ++i)
        {
            level->sides[sides[i]].place = rank;
            if (i + 1 != sides.size() && LevelGame_IsSideAhead(level, sides[i], sides[i + 1]))
                ++rank;
        }
        for (const auto& side : level->sides)
        {
            if (!side.playerCount)
                continue;
            const bool reached = Multiplayer_IsCoopGame() ? side.score > side.targetScore : side.score >= side.targetScore;
            won = won || reached;
        }
    }
    if (Multiplayer_IsTeamGame() && StartRecord(level)->sidePlaceRule == 1)
    {
        for (uint32_t v = 0; v < kPlayerValues; ++v)
        {
            if (level->playerScores[v].isPlaying)
                level->players[v].place = level->sides[level->players[v].side].place;
        }
    }
    LevelGame_UpdateScoreScenes(level, group, players, sides, false);

    // Before the last group, cue 17 once its time is up.
    const ObjectiveGroupLink* const follow = FindFollow(level, group->groupId);
    const bool lastGroup = !follow || follow->nextGroupOnPass == -1;
    if (!lastGroup)
    {
        const ObjectiveGroup* current = level->gameRecords ? LevelGame_FindObjectiveGroup(level, level->currentGroupId) : nullptr;
        const bool timeUp = current && current->hasTimeLimit && current->elapsedTime >= current->timeLimit;
        if (timeUp && !group->playedTimeUpCue)
        {
            PlayCue(level, kCueGameOver);
            group->playedTimeUpCue = 1;
        }
    }
    if (!SlaveParty_IsHosting())
        return;

    // Who has finished: the whole game in the last group, else this round. The last of them, or an unfinished
    // player, is the one the third rule names.
    uint32_t active = 0;
    uint32_t done = 0;
    uint8_t allDone[kSides] = {1, 1};
    uint8_t present[kSides] = {0, 0};
    uint64_t slowest = 0;
    uint32_t last = kPlayerValues;
    for (uint32_t v = 0; v < kPlayerValues; ++v)
    {
        const ChallengePlayer& placed = level->players[v];
        if (!level->playerScores[v].isPlaying || !level->playersInRound[v])
            continue;
        ++active;
        const bool finished = lastGroup ? placed.hasFinished[0] != 0 : level->roundIndex + 1 == placed.finishedRound;
        if (finished)
        {
            const uint64_t time = lastGroup
                                      ? static_cast<uint64_t>(static_cast<int64_t>(level->playerScores[v].time * 1000.0f))
                                      : placed.finishTime;
            if (time > slowest)
            {
                slowest = time;
                last = v;
            }
            ++done;
        }
        else
        {
            slowest = ~0ull;
            last = v;
            if (placed.side != kNoSide)
                allDone[placed.side] = 0;
        }
        if (placed.side != kNoSide)
            present[placed.side] = 1;
    }
    const uint32_t sidesDone = static_cast<uint32_t>(allDone[0] != 0) + (allDone[1] != 0);
    const uint32_t sidesPresent = static_cast<uint32_t>(present[0] != 0) + (present[1] != 0);

    // The follow entry's combineMode: 0 ends on a finish, 1 once all finished, 2 once one is left.
    bool end = false;
    // The Xbox reads the follow entry unchecked.
    const uint32_t rule = static_cast<uint32_t>(FindFollow(level, level->currentGroupId)->combineMode);
    if (rule == 0)
    {
        end = done != 0;
    }
    else if (rule == 1)
    {
        end = active == done;
    }
    else if (rule < 3 && level->onlinePlayerCount > 1)
    {
        if (level->isTeamGame)
            end = !sidesPresent || sidesDone >= sidesPresent - 1;
        else
            end = !active || done >= active - 1;
        if (end)
        {
            // With no player the Xbox reads past the table, into side 0's place.
            const int32_t winner = !level->isTeamGame ? static_cast<int32_t>(last)
                                  : last < kPlayerValues ? level->players[last].side
                                                         : level->sides[0].place;
            LevelGameObject_WriteAwardPoints(game, winner);
        }
    }

    // Without that, a group whose time is up ends the round; early on, only once every player has scored.
    bool groupOver = false;
    if (!end && group->hasTimeLimit)
    {
        groupOver = group->elapsedTime >= group->timeLimit;
        if (g_isOnline && groupOver && group->elapsedTime < kFullScoreTime)
        {
            MultiplayerObjectCursor cursor;
            for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
            {
                if (!groupOver)
                    break;
                groupOver = static_cast<uint8_t>(SlavePlayerFields(cursor.current->second)->canGroupExpire.GetLocalValue()) != 0;
            }
        }
    }
    bool roundOver = end || groupOver;

    bool timeUp = false;
    if (level->finishCountdownRunning)
    {
        level->finishTimeLeft -= dt;
        if (level->finishTimeLeft <= 0.0f)
        {
            level->finishTimeLeft = 0.0f;
            timeUp = true;
        }
    }

    // The game ends with the last group's round or a side's win, after a moment to let the last results arrive.
    bool gameOver = (roundOver && lastGroup) || won;
    bool sendLate = timedOut;
    if (gameOver)
    {
        if (!static_cast<uint32_t>(level->roundEndTime))
            level->roundEndTime = now;
        if (static_cast<uint32_t>(now - level->roundEndTime) < kEndHoldMs)
        {
            roundOver = false;
            sendLate = false;
            timeUp = false;
            gameOver = false;
        }
    }
    const bool send = gameOver || sendLate || timeUp;

    if (roundOver && !send)
    {
        // Every machine has caught up with this round: move on to the next one.
        bool caughtUp = true;
        MultiplayerObjectCursor cursor;
        for (NetPlayers_Begin(&cursor); !NetPlayers_IsAtEnd(&cursor); ++cursor.current)
        {
            if (level->roundIndex != static_cast<uint8_t>(SlavePlayerFields(cursor.current->second)->challengeGroup.GetLocalValue()))
                caughtUp = false;
        }
        if (caughtUp)
        {
            LevelGameNetFields* const fields = LevelGameFields(game);
            caughtUp = NetField_HasReachedAll(&fields->teamScorer) && NetField_HasReachedAll(&fields->awardPoints);
        }
        const uint32_t next = static_cast<uint32_t>(level->roundIndex + 1);
        if (caughtUp && static_cast<uint32_t>(level->lastStartedRound) < next)
        {
            LevelGameObject_ScheduleRound(game, next, false);
            level->lastStartedRound = static_cast<int32_t>(next);
        }
        return;
    }
    if (!send)
        return;

    for (uint32_t v = 0; v < kPlayerValues; ++v)
    {
        if (level->playerScores[v].isPlaying)
            LevelGameObject_WritePlayerResult(game, v, level->players[v].place, level->playerScores[v].score,
                                       level->players[v].sideScores, level->playerScores[v].time, sendLate,
                                       level->players[v].hasFinished[0] != 0, level->playersInRound[v] != 0);
    }
    if (Multiplayer_IsTeamGame())
    {
        for (int s = 0; s < kSides; ++s)
        {
            const auto& side = level->sides[s];
            const int32_t score = StartRecord(level)->rankMode == 2 ? side.finishedScore : side.score;
            const uint32_t values[2] = {static_cast<uint32_t>(side.place), static_cast<uint32_t>(score + 100)};
            uint8_t bytes[3] = {};
            BitStream stream{0, 0, bytes, 3, bytes, 3};
            for (int k = 0; k < 2; ++k)
                BitStream_WriteBits(&stream, values[k], kSideWidths[k]);
            NetField_SetBytes3(&LevelGameFields(game)->teamResults[s], bytes);
        }
    }
    game->hasSentResults = 1;
    LevelGame_EndRound(level, players, sides);
}
