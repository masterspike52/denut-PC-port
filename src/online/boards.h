#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The leaderboards RexLiveless keeps, one for each challenge, which denut's players share with reNut's.
namespace online
{
struct BoardRow
{
    uint64_t player = 0; // the XUID
    std::string name;
    uint32_t rank = 0;   // 0 without a score
    int64_t rating = 0;  // game/replay_download.cpp's: the medal, the score and the time in one, the highest first
    int32_t replaySize = 0; // 0 without a replay
};

struct Board
{
    uint32_t id = 0;
    uint32_t total = 0;
    std::vector<BoardRow> rows;
};

struct BoardQuery
{
    enum class Kind
    {
        FromRank,
        AroundPlayer,
        OfPlayers, // each gets a row, in the order asked for
    };
    Kind kind = Kind::FromRank;
    std::vector<uint32_t> boards;
    uint32_t firstRank = 1;
    std::vector<uint64_t> players;
    uint32_t count = 0; // the most rows of a board
};

// The boards in the order asked for, or nothing when they couldn't be read.
std::optional<std::vector<Board>> ReadBoards(const BoardQuery& query); // waits for the answer

struct Score
{
    uint32_t board = 0;
    int64_t rating = 0;
};
// Called on another thread, with why it failed, or nothing when it worked. The player is told of a refusal.
void PostScores(std::vector<Score> scores, std::function<void(const std::string& problem)> done);

// Why the player's scores and their replays aren't posted now, which they're then told of; empty when they are.
std::string WhyNotPosted();
} // namespace online
