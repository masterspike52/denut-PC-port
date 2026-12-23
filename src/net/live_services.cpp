#include <cstddef>
#include <cstdint>

#include "game/live_search.h"
#include "game/photos.h"
#include "game/stats_read.h"
#include "net/live_calls.h"

// Live's own services: leaderboards, title storage, invites, friends and text checks. Their servers are gone, so all
// but the last answer as an Xbox does whose player isn't signed in to Live.
using net::Finish;
using net::kErrorNotLoggedOn;

namespace
{
uint32_t FailEnumerator(uint32_t* bufferSize)
{
    if (bufferSize)
        *bufferSize = 0;
    return Finish(nullptr, kErrorNotLoggedOn);
}
} // namespace

// 0x826EFE88. XUserReadStats: the size it takes, then the read itself.
uint32_t StatsReadByXuids_shared(uint32_t, uint32_t xuidCount, const uint64_t* xuids, uint32_t specCount,
                              const XUserStatsSpec* specs, uint32_t* resultsSize, XUserStatsReadResults* results,
                              XOverlapped* overlapped)
{
    if (!xuidCount || !xuids || !specCount || !specs || !resultsSize)
        return xam::kErrorInvalidParameter;
    size_t needed = sizeof(XUserStatsReadResults) +
                    specCount * (sizeof(XUserStatsView) + xuidCount * sizeof(XUserStatsRow));
    for (uint32_t i = 0; i < specCount; ++i)
        needed += static_cast<size_t>(specs[i].columnCount) * xuidCount * sizeof(XUserStatsColumn);
    if (!results || *resultsSize < needed)
    {
        *resultsSize = static_cast<uint32_t>(needed);
        return xam::kErrorInsufficientBuffer;
    }
    return Finish(overlapped, kErrorNotLoggedOn);
}

// 0x826EFF60. XUserCreateStatsEnumeratorByRank
uint32_t StatsReadFromRank_vf2_helper(uint32_t, uint64_t, uint32_t, uint32_t, const XUserStatsSpec*, uint32_t* bufferSize,
                                  void**)
{
    return FailEnumerator(bufferSize);
}

// 0x826EFFC0. XUserCreateStatsEnumeratorByXuid
uint32_t StatsReadAroundXuid_vf2_helper(uint32_t, uint64_t, uint32_t, uint32_t, const XUserStatsSpec*, uint32_t* bufferSize,
                                  void**)
{
    return FailEnumerator(bufferSize);
}

// 0x82A03EF8. XFriendsCreateEnumerator. The game's handle stays -1, which it closes all the same.
uint32_t Class82125114_util_82A03EF8(uint32_t, uint32_t, uint32_t, uint32_t* size, void**)
{
    return FailEnumerator(size);
}

// 0x82A04058. XInviteGetAcceptedInfo. No invite ever arrives, so none was accepted.
uint32_t SharedVf0_util_helper_82A04058(uint32_t, XInviteInfo* info)
{
    if (!info)
        return xam::kErrorInvalidParameter;
    *info = {};
    return Finish(nullptr, xam::kErrorNotFound);
}

// 0x82A04188. XInviteSend
uint32_t UsesStr_invitesend_helper_82A04188(int32_t, uint32_t count, const uint64_t* xuids, const char16_t*,
                                            XOverlapped* overlapped)
{
    if (!count || !xuids)
        return xam::kErrorInvalidParameter;
    return Finish(overlapped, kErrorNotLoggedOn);
}

// 0x82A04490. XStorageDownloadToMemory
uint32_t ReplaySaving_util_82A04490(uint32_t, const char16_t*, uint32_t, void*, uint32_t, void*,
                                    XOverlapped* overlapped)
{
    return Finish(overlapped, kErrorNotLoggedOn);
}

// 0x82A04770. XStorageEnumerate
uint32_t UsesStr_V_3i_OSInfo_helper_82A04770(uint32_t, const char16_t*, uint32_t, uint32_t, uint32_t, void*,
                                             XOverlapped* overlapped)
{
    return Finish(overlapped, kErrorNotLoggedOn);
}

// 0x82A049F8. XStorageUploadFromMemory
uint32_t UsesStr_leaderboard_upload_replay_helper_82A049F8(uint32_t, const char16_t*, uint32_t, const void*,
                                                           XOverlapped* overlapped)
{
    return Finish(overlapped, kErrorNotLoggedOn);
}

// 0x82A057D0. XStorageBuildServerPath
uint32_t Group82A057D0(uint32_t, uint32_t, const void*, uint32_t, const char16_t*, char16_t*, uint32_t*)
{
    return Finish(nullptr, kErrorNotLoggedOn);
}

// 0x82A05868. XStorageBuildServerPathByXuid
uint32_t ReplaySaving_util_helper_82A05868(uint64_t, uint32_t, const void*, uint32_t, const char16_t*, char16_t*,
                                           uint32_t*)
{
    return Finish(nullptr, kErrorNotLoggedOn);
}

// 0x82A057C8. A storage call's progress; none ever runs.
uint32_t Group826C60D8_82A057C8(XOverlapped*, uint32_t* percent, void*, void*)
{
    if (percent)
        *percent = 0;
    return xam::kErrorNotFound;
}

// 0x82A04C88. XStringVerify. Nothing leaves this PC, so every text is fine; a string's result is its HRESULT.
uint32_t Group82A04C88(uint32_t, const char*, uint32_t count, const void* strings, uint32_t resultsSize, void* results,
                       XOverlapped* overlapped)
{
    if (!count || !strings || !results || resultsSize < sizeof(PhotosVerifyResponse))
        return xam::kErrorInvalidParameter;
    auto* const response = static_cast<PhotosVerifyResponse*>(results);
    // firstResult is the first of the results, and the rest follow it.
    if (count > (resultsSize - offsetof(PhotosVerifyResponse, firstResult)) / sizeof(int32_t))
        return xam::kErrorInsufficientBuffer;
    response->stringCount = static_cast<uint16_t>(count);
    response->results = &response->firstResult;
    for (uint32_t i = 0; i < count; ++i)
        response->results[i] = 0;
    return Finish(overlapped, xam::kSuccess);
}
