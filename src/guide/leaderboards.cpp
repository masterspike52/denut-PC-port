#include "guide/leaderboards.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

#include "game/frontend.h"
#include "game/world_challenges.h"
#include "live.h"
#include "online/boards.h"
#include "online/service.h"
#include "xam/text.h"

namespace guide
{
namespace
{
using Clock = std::chrono::steady_clock;

constexpr int32_t kFirstWorld = 2; // the ones before have no challenges for everyone
constexpr int32_t kScoreTime = 0;
constexpr int32_t kScorePoints = 1;
constexpr uint32_t kMostRows = 100;
constexpr auto kAge = std::chrono::seconds(10);
constexpr size_t kNameLength = 80;

struct Challenge
{
    rexglue_guide::Leaderboard board;
    int32_t scoreKind = kScoreTime;
    bool isInverted = false; // the rating has 10000000 less the score
};

struct Kept
{
    rexglue_guide::LeaderboardRead read{.loading = true};
    Clock::time_point asked{};
    bool isReading = false;
};

std::mutex s_mutex;
std::vector<Challenge> s_challenges;
std::map<uint32_t, Kept> s_boards;

std::string TimeText(uint32_t milliseconds)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%u:%02u.%02u", milliseconds / 60000, milliseconds / 1000 % 60,
                  milliseconds / 10 % 100);
    return text;
}

// What game/leaderboard.cpp shows of a rating.
std::string ScoreText(const Challenge& challenge, int64_t rating)
{
    constexpr uint32_t kScoreMask = 0x0FFFFFFF;
    constexpr uint32_t kInvertedBase = 10'000'000;
    if (challenge.scoreKind == kScoreTime)
        return TimeText(0u - static_cast<uint32_t>(rating));
    const uint32_t score = static_cast<uint32_t>(rating >> 32) & kScoreMask;
    return std::to_string(challenge.isInverted ? kInvertedBase - score : score);
}

rexglue_guide::LeaderboardRead ReadBoard(const Challenge& challenge)
{
    online::BoardQuery query;
    query.boards = {challenge.board.id};
    query.count = kMostRows;
    std::optional<std::vector<online::Board>> top = online::ReadBoards(query);
    if (!top)
        return {.failed = true};
    online::Board& board = top->front();

    // The player's own row is there as well when it's further down.
    query.kind = online::BoardQuery::Kind::OfPlayers;
    query.players = {rexglue_guide::live::Snapshot().me.xuid};
    const std::optional<std::vector<online::Board>> own = online::ReadBoards(query);
    if (own && !own->front().rows.empty() && own->front().rows.front().rank > board.rows.size())
        board.rows.push_back(own->front().rows.front());

    rexglue_guide::LeaderboardRead read;
    read.total = board.total;
    for (const online::BoardRow& row : board.rows)
        read.rows.push_back({row.rank, row.player, row.name, ScoreText(challenge, row.rating)});
    return read;
}
} // namespace

void ListLeaderboards()
{
    std::vector<Challenge> challenges;
    for (int32_t i = kFirstWorld; i < static_cast<int32_t>(std::size(g_worldChallenges)); ++i)
    {
        const WorldChallenges* const world = g_worldChallenges[i];
        if (!world || !world->actCount)
            continue;
        const std::string worldName = xam::ToUtf8(xam::FromWide(world->worldName, kNameLength));
        const WorldChallenge* const first = world->acts->challenges;
        for (int32_t j = 0; j < world->challengeCount; ++j)
        {
            const WorldChallenge& known = first[j];
            if (known.leaderboardOrder <= 0 || (known.scoreKind != kScoreTime && known.scoreKind != kScorePoints))
                continue;
            Challenge challenge;
            challenge.board.id = static_cast<uint32_t>(known.leaderboardOrder);
            challenge.board.name = xam::ToUtf8(xam::FromWide(known.name, kNameLength));
            challenge.board.sub = worldName;
            challenge.scoreKind = known.scoreKind;
            challenge.isInverted = known.lowerIsBetter == 1;
            challenges.push_back(std::move(challenge));
        }
    }
    const std::lock_guard lock(s_mutex);
    s_challenges = std::move(challenges);
}

std::vector<rexglue_guide::Leaderboard> Leaderboards()
{
    std::vector<rexglue_guide::Leaderboard> boards;
    const std::lock_guard lock(s_mutex);
    for (const Challenge& challenge : s_challenges)
        boards.push_back(challenge.board);
    return boards;
}

rexglue_guide::LeaderboardRead Leaderboard(uint32_t id)
{
    const std::lock_guard lock(s_mutex);
    const auto found = std::find_if(s_challenges.begin(), s_challenges.end(),
                                    [&](const Challenge& challenge) { return challenge.board.id == id; });
    if (found == s_challenges.end())
        return {};
    Kept& kept = s_boards[id];
    const Clock::time_point now = Clock::now();
    if (!kept.isReading && (kept.read.loading || now - kept.asked > kAge))
    {
        kept.isReading = true;
        kept.asked = now;
        online::Reads().Do([challenge = *found] {
            rexglue_guide::LeaderboardRead read = ReadBoard(challenge);
            const std::lock_guard readLock(s_mutex);
            Kept& own = s_boards[challenge.board.id];
            own.read = std::move(read);
            own.isReading = false;
        });
    }
    return kept.read;
}

std::string LeaderboardScore(uint32_t id, int64_t rating)
{
    const std::lock_guard lock(s_mutex);
    const auto found = std::find_if(s_challenges.begin(), s_challenges.end(),
                                    [&](const Challenge& challenge) { return challenge.board.id == id; });
    return found == s_challenges.end() ? std::string() : ScoreText(*found, rating);
}
} // namespace guide
