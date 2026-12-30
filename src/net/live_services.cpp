#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "game/live_search.h"
#include "game/photos.h"
#include "game/ui.h"
#include "net/live_calls.h"
#include "net/transport.h"
#include "online/client.h"
#include "xam/handles.h"
#include "xam/text.h"
#include "xam/xam.h"

// Live's friends and invites, which are the online service's (src/online).
using net::Finish;
using net::kErrorNotLoggedOn;

namespace
{
constexpr uint32_t kFriendOnline = 0x1; // XOnlineFriend's state
constexpr uint32_t kFriendPlaying = 0x2;
constexpr uint32_t kFriendJoinable = 0x10;
constexpr uint32_t kFriendInvited = 0x04000000;

// Those online first, as they are when it's made.
class FriendEnumerator : public xam::Enumerator
{
public:
    explicit FriendEnumerator(uint32_t first)
        : m_friends(online::Friends()), m_next(std::min<size_t>(first, m_friends.size()))
    {
    }

    uint32_t Next(void* buffer, uint32_t size, uint32_t* items) override
    {
        const size_t count = std::min(size / sizeof(XOnlineFriend), m_friends.size() - m_next);
        if (!count)
            return xam::kErrorNoMoreFiles;
        for (size_t i = 0; i < count; ++i)
        {
            const XOnlineFriend entry = EntryOf(m_friends[m_next++]);
            std::memcpy(static_cast<uint8_t*>(buffer) + i * sizeof(entry), &entry, sizeof(entry));
        }
        *items = static_cast<uint32_t>(count);
        return xam::kSuccess;
    }

private:
    static XOnlineFriend EntryOf(const online::Friend& from)
    {
        XOnlineFriend entry{};
        entry.xuid = from.xuid;
        std::snprintf(entry.gamertag, sizeof(entry.gamertag), "%s", from.name.c_str());
        entry.state = (from.isOnline ? kFriendOnline : 0) | (from.isHere ? kFriendPlaying : 0) |
                      (from.isJoinable ? kFriendJoinable : 0) | (from.isInvited ? kFriendInvited : 0);
        entry.session = from.session;
        entry.titleId = from.isHere ? xam::kTitleId : 0; // reNut's players can't be joined, so they're elsewhere
        const std::u16string presence = xam::ToUtf16(from.presence);
        xam::CopyWide(presence, entry.presence, std::size(entry.presence));
        entry.presenceLength = static_cast<uint32_t>(std::min(presence.size(), std::size(entry.presence) - 1));
        return entry;
    }

    const std::vector<online::Friend> m_friends;
    size_t m_next;
};

uint32_t FailEnumerator(uint32_t* bufferSize)
{
    if (bufferSize)
        *bufferSize = 0;
    return Finish(nullptr, kErrorNotLoggedOn);
}
} // namespace

// 0x82A03EF8. XFriendsCreateEnumerator. Without an account the game's handle stays -1, which it closes all the same.
uint32_t Class82125114_util_82A03EF8(uint32_t user, uint32_t first, uint32_t count, uint32_t* size, void** handle)
{
    if (!count || !size || !handle)
        return xam::kErrorInvalidParameter;
    if (!net::IsOnLive(static_cast<int32_t>(user)))
        return FailEnumerator(size);
    *size = count * static_cast<uint32_t>(sizeof(XOnlineFriend));
    *handle = xam::MakeHandle(std::make_unique<FriendEnumerator>(first));
    return xam::kSuccess;
}

// 0x82A04058. XInviteGetAcceptedInfo
uint32_t SharedVf0_util_helper_82A04058(uint32_t user, XInviteInfo* info)
{
    if (!info)
        return xam::kErrorInvalidParameter;
    *info = {};
    const std::optional<XInviteInfo> accepted = user ? std::nullopt : online::AcceptedInvite();
    if (!accepted)
        return Finish(nullptr, xam::kErrorNotFound);
    *info = *accepted;
    return xam::kSuccess;
}

// 0x82A04188. XInviteSend. The text it comes with is the game's own, which the service has no use for.
uint32_t UsesStr_invitesend_helper_82A04188(int32_t user, uint32_t count, const uint64_t* xuids, const char16_t*,
                                            XOverlapped* overlapped)
{
    if (!count || !xuids || !overlapped)
        return xam::kErrorInvalidParameter;
    if (!net::IsOnLive(user))
        return Finish(overlapped, kErrorNotLoggedOn);
    online::SendInvites({xuids, xuids + count}, [call = xam::BeginCall(overlapped)](const std::string& problem) {
        xam::EndCall(call, problem.empty() ? xam::kSuccess : xam::kErrorFunctionFailed);
    });
    return xam::kErrorIoPending;
}

// 0x82A04C88. XStringVerify. Nobody checks texts now, so every one is fine; a string's result is its HRESULT.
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
