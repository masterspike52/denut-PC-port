#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "game/replay_download.h"
#include "game/stats_read.h"
#include "libraries/xnet.h"
#include "net/live_calls.h"
#include "online/boards.h"
#include "online/client.h"
#include "online/service.h"
#include "xam/xam.h"

// The game's leaderboards, which are the online service's (src/online/boards.h). A view is a challenge's board.
using net::kErrorNotLoggedOn;

namespace
{
constexpr uint32_t kFirstSkillView = 0xFFFF0000; // Live's own, which the service hasn't got
constexpr uint32_t kRatingProperty = 0x20000004;
constexpr uint8_t kInt32 = 1;
constexpr uint8_t kInt64 = 2;
constexpr uint32_t kMostScores = 64;

using Specs = std::vector<XUserStatsSpec>;

size_t SizeOf(const Specs& specs, uint32_t rows)
{
    size_t size = sizeof(XUserStatsReadResults);
    for (const XUserStatsSpec& spec : specs)
        size += sizeof(XUserStatsView) + rows * (sizeof(XUserStatsRow) + spec.columnCount * sizeof(XUserStatsColumn));
    return size;
}

bool AreReadable(const XUserStatsSpec* specs, uint32_t count)
{
    return std::all_of(specs, specs + count, [](const XUserStatsSpec& spec) {
        return spec.viewId < kFirstSkillView && spec.columnCount <= std::size(spec.columnIds);
    });
}

// Of the columns the game only asks for the replay's size.
XUserStatsColumn ColumnOf(uint16_t id, const online::BoardRow& row)
{
    XUserStatsColumn column{};
    column.columnId = id;
    column.columnValue.type = kInt32;
    if (id == kAttachmentSizeColumn)
        column.columnValue.payload.asInt32 = row.replaySize;
    return column;
}

// Lays the boards out in the game's buffer, which has room for mostRows of each. Gives the rows in all.
uint32_t Fill(XUserStatsReadResults* results, const Specs& specs, uint32_t mostRows,
              const std::vector<online::Board>& boards)
{
    auto* const views = reinterpret_cast<XUserStatsView*>(results + 1);
    auto* next = reinterpret_cast<uint8_t*>(views + specs.size());
    results->viewCount = static_cast<uint32_t>(specs.size());
    results->views = views;
    uint32_t total = 0;
    for (size_t i = 0; i < specs.size(); ++i)
    {
        const online::Board& board = boards[i];
        const auto count = static_cast<uint32_t>(std::min<size_t>(board.rows.size(), mostRows));
        auto* const rows = reinterpret_cast<XUserStatsRow*>(next);
        auto* column = reinterpret_cast<XUserStatsColumn*>(rows + count);
        views[i] = {specs[i].viewId, board.total, count, rows};
        for (uint32_t r = 0; r < count; ++r)
        {
            const online::BoardRow& from = board.rows[r];
            XUserStatsRow row{};
            row.xuid = from.player;
            row.rank = from.rank;
            row.rating = from.rating;
            std::snprintf(row.gamertag, sizeof(row.gamertag), "%s", from.name.c_str());
            row.columnCount = specs[i].columnCount;
            row.columns = column;
            for (uint32_t c = 0; c < specs[i].columnCount; ++c)
                *column++ = ColumnOf(specs[i].columnIds[c], from);
            rows[r] = row;
        }
        next = reinterpret_cast<uint8_t*>(column);
        total += count;
    }
    return total;
}

uint32_t StartRead(online::BoardQuery query, Specs specs, uint32_t mostRows, XUserStatsReadResults* results,
                   XOverlapped* overlapped)
{
    for (const XUserStatsSpec& spec : specs)
        query.boards.push_back(spec.viewId);
    online::Reads().Do([call = xam::BeginCall(overlapped), query = std::move(query), specs = std::move(specs), mostRows,
                        results] {
        const std::optional<std::vector<online::Board>> boards = online::ReadBoards(query);
        xam::EndCall(call, [&](uint32_t* rows) {
            if (!boards)
                return xam::kErrorFunctionFailed;
            *rows = Fill(results, specs, mostRows, *boards);
            return xam::kSuccess;
        });
    });
    return xam::kErrorIoPending;
}

// Gives everything at once.
class StatsEnumerator : public xam::Enumerator
{
public:
    StatsEnumerator(online::BoardQuery query, Specs specs) : m_query(std::move(query)), m_specs(std::move(specs)) {}

    uint32_t Next(void*, uint32_t, uint32_t*) override
    {
        return xam::kErrorNoMoreFiles;
    }

    uint32_t Enumerate(void* buffer, uint32_t size, uint32_t* items, XOverlapped* overlapped) override
    {
        if (!overlapped || m_isRead)
            return xam::Enumerator::Enumerate(buffer, size, items, overlapped);
        if (!buffer || size < SizeOf(m_specs, m_query.count))
            return xam::kErrorInsufficientBuffer;
        m_isRead = true;
        return StartRead(m_query, m_specs, m_query.count, static_cast<XUserStatsReadResults*>(buffer), overlapped);
    }

private:
    const online::BoardQuery m_query;
    const Specs m_specs;
    bool m_isRead = false;
};

uint32_t MakeEnumerator(online::BoardQuery query, uint32_t specCount, const XUserStatsSpec* specs, uint32_t* bufferSize,
                        void** handle)
{
    if (!query.count || !specCount || !specs || !bufferSize || !handle)
        return xam::kErrorInvalidParameter;
    *bufferSize = 0;
    if (!online::IsOnline() || !AreReadable(specs, specCount))
        return net::Finish(nullptr, kErrorNotLoggedOn);
    Specs wanted(specs, specs + specCount);
    *bufferSize = static_cast<uint32_t>(SizeOf(wanted, query.count));
    *handle = xam::MakeHandle(std::make_unique<StatsEnumerator>(std::move(query), std::move(wanted)));
    return xam::kSuccess;
}
} // namespace

// 0x826EFE88. XUserReadStats: the size it takes, then the read itself.
uint32_t StatsReadByXuids_shared(uint32_t, uint32_t xuidCount, const uint64_t* xuids, uint32_t specCount,
                                 const XUserStatsSpec* specs, uint32_t* resultsSize, XUserStatsReadResults* results,
                                 XOverlapped* overlapped)
{
    if (!xuidCount || !xuids || !specCount || !specs || !resultsSize)
        return xam::kErrorInvalidParameter;
    if (!online::IsOnline() || !AreReadable(specs, specCount))
        return net::Finish(overlapped, kErrorNotLoggedOn);
    Specs wanted(specs, specs + specCount);
    const size_t needed = SizeOf(wanted, xuidCount);
    if (!results || *resultsSize < needed)
    {
        *resultsSize = static_cast<uint32_t>(needed);
        return xam::kErrorInsufficientBuffer;
    }
    if (!overlapped)
        return xam::kErrorInvalidParameter;
    online::BoardQuery query;
    query.kind = online::BoardQuery::Kind::OfPlayers;
    query.players.assign(xuids, xuids + xuidCount);
    query.count = xuidCount;
    return StartRead(std::move(query), std::move(wanted), xuidCount, results, overlapped);
}

// 0x826EFF60. XUserCreateStatsEnumeratorByRank
uint32_t StatsReadFromRank_vf2_helper(uint32_t, uint64_t rank, uint32_t rows, uint32_t specCount,
                                      const XUserStatsSpec* specs, uint32_t* bufferSize, void** handle)
{
    online::BoardQuery query;
    query.kind = online::BoardQuery::Kind::FromRank;
    query.firstRank = static_cast<uint32_t>(std::max<uint64_t>(rank, 1));
    query.count = rows;
    return MakeEnumerator(std::move(query), specCount, specs, bufferSize, handle);
}

// 0x826EFFC0. XUserCreateStatsEnumeratorByXuid
uint32_t StatsReadAroundXuid_vf2_helper(uint32_t, uint64_t xuid, uint32_t rows, uint32_t specCount,
                                        const XUserStatsSpec* specs, uint32_t* bufferSize, void** handle)
{
    online::BoardQuery query;
    query.kind = online::BoardQuery::Kind::AroundPlayer;
    query.players = {xuid};
    query.count = rows;
    return MakeEnumerator(std::move(query), specCount, specs, bufferSize, handle);
}

// 0x82C52200. XSessionWriteStats. Only this player's own scores are theirs to post; the Xbox leaves a guest's out too.
uint32_t ReplaySaving_util_helper_82C52200(void* session, uint64_t xuid, uint32_t viewCount,
                                           const StatsWriteEntry* views, XOverlapped* overlapped)
{
    if ((xuid >> 48 & 0xF) == 9 && (xuid & 0x00C0000000000000))
        return xam::kSuccess;
    if (!xam::ObjectOfHandle(session))
        return xam::kErrorInvalidHandle;
    if (!online::IsOnline())
        return net::Finish(overlapped, kErrorNotLoggedOn);
    std::vector<online::Score> scores;
    for (uint32_t i = 0; views && i < std::min(viewCount, kMostScores); ++i)
    {
        for (uint32_t p = 0; views[i].properties && p < views[i].propertyCount; ++p)
        {
            const XUserProperty& property = views[i].properties[p];
            if (property.propertyId == kRatingProperty && property.propertyValue.type == kInt64)
                scores.push_back({views[i].viewId, property.propertyValue.payload.asInt64});
        }
    }
    if (scores.empty() || xuid != xam::UserXuid(0) || !overlapped)
        return net::Finish(overlapped, xam::kSuccess);
    if (!online::WhyNotPosted().empty())
        return net::Finish(overlapped, xam::kErrorFunctionFailed);
    online::PostScores(std::move(scores), [call = xam::BeginCall(overlapped)](const std::string& problem) {
        xam::EndCall(call, problem.empty() ? xam::kSuccess : xam::kErrorFunctionFailed);
    });
    return xam::kErrorIoPending;
}
