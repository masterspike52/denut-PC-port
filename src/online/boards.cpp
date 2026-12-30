#include "online/boards.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <utility>

#include "assets/content.h"
#include "assets/mods.h"
#include "online/service.h"
#include "scripting/scripts.h"
#include "xam/xam.h"

namespace online
{
namespace
{
using rexglue_guide::LiveSnapshot;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kRatingColumn = 0xFFFE;
constexpr uint32_t kReplayColumn = 0xFFFA; // the server fills it in from the replay's file
constexpr uint32_t kInt64 = 2;
constexpr uint32_t kMostRows = 100;
constexpr size_t kMostBoards = 64;
constexpr uint64_t kMostReplay = 16 * 1024 * 1024; // the server takes no larger files
constexpr auto kTellEvery = std::chrono::seconds(30);

std::string TitleOf()
{
    char text[16];
    std::snprintf(text, sizeof(text), "%08X", xam::kTitleId);
    return text;
}

const Json* Column(const Json& row, uint32_t id)
{
    const Json* const columns = Member(row, "columns", Json::Kind::Object);
    return columns ? Member(*columns, std::to_string(id), Json::Kind::Object) : nullptr;
}

// The server keeps numbers as doubles, which a rating is too long for. The digits beside it have all of it.
std::optional<int64_t> ExactRating(const Json& row)
{
    const Json* const column = Column(row, kRatingColumn);
    const std::string digits = column ? Text(*column, "data") : std::string();
    if (digits.size() != 2 * sizeof(int64_t))
        return std::nullopt;
    return static_cast<int64_t>(NumberOf(digits));
}

int64_t RoundedRating(const Json& row)
{
    const Json* const rating = Member(row, "rating", Json::Kind::Number);
    if (!rating)
        return 0;
    int64_t whole = 0;
    if (rating->GetSigned(&whole))
        return whole;
    constexpr double kMost = 9.2e18;
    return static_cast<int64_t>(std::clamp(std::strtod(rating->Text().c_str(), nullptr), -kMost, kMost));
}

BoardRow RowOf(const Json& row)
{
    BoardRow out;
    out.player = NumberOf(Text(row, "xuid"));
    out.name = Text(row, "gamertag");
    out.rank = static_cast<uint32_t>(Number(row, "rank"));
    out.rating = ExactRating(row).value_or(RoundedRating(row));
    const Json* const replay = Column(row, kReplayColumn);
    const uint64_t size = replay ? Number(*replay, "value") : 0;
    if (size <= kMostReplay)
        out.replaySize = static_cast<int32_t>(size);
    return out;
}

Json QueryOf(const BoardQuery& query)
{
    Json boards = Json::Array();
    for (const uint32_t board : query.boards)
        boards.Add(Json::Unsigned(board));
    Json players = Json::Array();
    for (const uint64_t player : query.players)
        players.Add(Json::String(HexOf(player)));

    Json body = Json::Object();
    body.Set("title_id", Json::String(TitleOf()));
    body.Set("views", std::move(boards));
    body.Set("count", Json::Unsigned(std::min(query.count, kMostRows)));
    switch (query.kind)
    {
    case BoardQuery::Kind::FromRank:
        body.Set("by", Json::String("rank"));
        body.Set("start", Json::Unsigned(query.firstRank));
        break;
    case BoardQuery::Kind::AroundPlayer:
        body.Set("by", Json::String("xuid"));
        body.Set("pivot", Json::String(query.players.empty() ? HexOf(uint64_t(0)) : HexOf(query.players.front())));
        break;
    case BoardQuery::Kind::OfPlayers:
        body.Set("by", Json::String("players"));
        body.Set("xuids", std::move(players));
        break;
    }
    return body;
}

std::string NameOf(const LiveSnapshot& account, uint64_t player)
{
    if (player == account.me.xuid)
        return account.me.gamertag;
    for (const rexglue_guide::Friend& one : account.friends)
    {
        if (one.profile.xuid == player)
            return one.profile.gamertag;
    }
    return {};
}

std::string Post(const std::vector<Score>& scores)
{
    const LiveSnapshot account = rexglue_guide::live::Snapshot();
    if (!account.signed_in)
        return "You aren't signed in.";

    // The player's rows as they are: with all of a rating known, it's this PC that tells which of two is better.
    BoardQuery own;
    own.kind = BoardQuery::Kind::OfPlayers;
    own.players = {account.me.xuid};
    for (const Score& score : scores)
        own.boards.push_back(score.board);
    const Reply known = Ask(account, "POST", "/api/leaderboards/read", QueryOf(own).Dump());
    if (!known.problem.empty())
        return known.problem;
    const Json* const views = Member(known.body, "views", Json::Kind::Array);

    Json boards = Json::Array();
    for (size_t i = 0; i < scores.size(); ++i)
    {
        std::optional<int64_t> best;
        if (views && i < views->Count())
            ForEach(views->At(i), "rows", [&](const Json& row) { best = ExactRating(row); });
        if (best && *best >= scores[i].rating)
            continue;
        const auto bits = static_cast<uint64_t>(scores[i].rating);
        Json column = Json::Object();
        column.Set("attr", Json::Unsigned(kRatingColumn));
        column.Set("op", Json::String(best ? "last" : "max"));
        column.Set("type", Json::Unsigned(kInt64));
        column.Set("value", Json::Signed(scores[i].rating));
        column.Set("data", Json::String(HexOf(bits)));
        Json columns = Json::Array();
        columns.Add(std::move(column));
        Json board = Json::Object();
        board.Set("id", Json::Unsigned(scores[i].board));
        board.Set("columns", std::move(columns));
        boards.Add(std::move(board));
    }
    if (!boards.Count())
        return {};
    Json body = Json::Object();
    body.Set("title_id", Json::String(TitleOf()));
    body.Set("build", Json::String(kBuild));
    body.Set("views", std::move(boards));
    const Reply reply = Ask(account, "POST", "/api/leaderboards/write", body.Dump());
    if (reply.status && !reply.problem.empty())
        Tell(reply.problem);
    return reply.problem;
}

const char* ModsInTheWay()
{
    if (scripting::HaveRun())
        return "scripts ran since the game started";
    for (const assets::Mod& mod : assets::Content_Mods())
    {
        if (mod.isOn && mod.changesFiles)
            return "the game started with mods on";
    }
    return nullptr;
}
} // namespace

std::optional<std::vector<Board>> ReadBoards(const BoardQuery& query)
{
    const LiveSnapshot account = rexglue_guide::live::Snapshot();
    if (!account.signed_in || query.boards.size() > kMostBoards)
        return std::nullopt;
    const Reply reply = Ask(account, "POST", "/api/leaderboards/read", QueryOf(query).Dump());
    if (!reply.problem.empty())
        return std::nullopt;

    std::vector<Board> boards(query.boards.size());
    const Json* const views = Member(reply.body, "views", Json::Kind::Array);
    for (size_t i = 0; i < boards.size(); ++i)
    {
        Board& board = boards[i];
        board.id = query.boards[i];
        if (views && i < views->Count())
        {
            board.total = static_cast<uint32_t>(Number(views->At(i), "total"));
            ForEach(views->At(i), "rows", [&](const Json& row) { board.rows.push_back(RowOf(row)); });
        }
        if (query.kind != BoardQuery::Kind::OfPlayers)
        {
            board.rows.resize(std::min<size_t>(board.rows.size(), query.count));
            continue;
        }
        const std::vector<BoardRow> found = std::exchange(board.rows, {});
        for (const uint64_t player : query.players)
        {
            const auto row =
                std::find_if(found.begin(), found.end(), [&](const BoardRow& one) { return one.player == player; });
            board.rows.push_back(row != found.end() ? *row : BoardRow{player, NameOf(account, player)});
        }
    }
    return boards;
}

void PostScores(std::vector<Score> scores, std::function<void(const std::string& problem)> done)
{
    Transfers().Do([scores = std::move(scores), done = std::move(done)] { done(Post(scores)); });
}

std::string WhyNotPosted()
{
    const char* const mods = ModsInTheWay();
    if (!mods)
        return {};
    const std::string why = std::string("Your score wasn't posted, as ") + mods + '.';
    static std::mutex s_mutex;
    static std::optional<Clock::time_point> s_told; // a score and its replay come one after the other
    const std::lock_guard lock(s_mutex);
    const Clock::time_point now = Clock::now();
    if (!s_told || now - *s_told > kTellEvery)
    {
        s_told = now;
        Tell(why);
    }
    return why;
}
} // namespace online
