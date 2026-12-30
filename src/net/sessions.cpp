#include "net/sessions.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "game/achievements.h"
#include "game/live_session.h"
#include "libraries/xnet.h"
#include "net/live_calls.h"
#include "net/transport.h"
#include "physics/objects.h"
#include "xam/handles.h"

namespace net
{
namespace
{
constexpr uint32_t kHost = 1; // the XSESSION_CREATE flags
constexpr uint32_t kPresence = 2;
constexpr uint32_t kStats = 4;
constexpr uint32_t kMatchmaking = 8;
constexpr uint32_t kArbitration = 0x10;
constexpr uint32_t kPeerNetwork = 0x20;
constexpr uint32_t kInvitesDisabled = 0x100;
constexpr uint32_t kViaPresenceDisabled = 0x200;
constexpr uint32_t kInProgressDisabled = 0x400;
constexpr uint32_t kFriendsOnly = 0x800;
constexpr uint32_t kNeedsLive = kPresence | kStats | kMatchmaking | kArbitration;
constexpr uint32_t kModifiable =
    kArbitration | kInvitesDisabled | kViaPresenceDisabled | kInProgressDisabled | kFriendsOnly;

constexpr int32_t kNoUser = 254; // XUSER_INDEX_NONE
constexpr uint32_t kMaxRegistrants = 64;
constexpr uint32_t kMaxRegistrantUsers = 4;
constexpr uint32_t kRegistrationSize = static_cast<uint32_t>(
    sizeof(XSessionRegistrationResults) +
    kMaxRegistrants * (sizeof(XSessionRegistrant) + kMaxRegistrantUsers * sizeof(uint64_t)));

struct Member
{
    uint64_t xuid;
    bool local;
    bool privateSlot;
};

enum class Phase
{
    Lobby,
    InGame,
    Deleted,
};

std::mutex s_mutex; // over s_sessions and what's in them; HostedSessions runs on the service thread

class LanSession;
std::vector<LanSession*>& Sessions()
{
    static auto* const s_sessions = new std::vector<LanSession*>; // the service thread may outlive static objects
    return *s_sessions;
}

class LanSession : public xam::HandleObject
{
public:
    LanSession(uint32_t createFlags, int32_t owner, uint32_t slots, uint32_t reservedSlots, const XSessionInfo& made)
        : flags(createFlags), user(owner), publicSlots(slots), privateSlots(reservedSlots), info(made)
    {
        keys.push_back(info.sessionId);
        std::lock_guard lock(s_mutex);
        Sessions().push_back(this);
    }

    ~LanSession() override
    {
        End();
        std::lock_guard lock(s_mutex);
        std::erase(Sessions(), this);
    }

    // The session is over: its keys go, and with them the connections made for it.
    void End()
    {
        std::vector<XnKid> ended;
        {
            std::lock_guard lock(s_mutex);
            phase = Phase::Deleted;
            ended.swap(keys);
        }
        for (const XnKid& key : ended)
            UnregisterKey(key);
    }

    uint32_t Filled(bool privateSlot) const
    {
        return static_cast<uint32_t>(std::count_if(members.begin(), members.end(), [=](const Member& member) {
            return member.privateSlot == privateSlot;
        }));
    }

    uint32_t Open(bool privateSlot) const
    {
        const uint32_t slots = privateSlot ? privateSlots : publicSlots;
        const uint32_t filled = Filled(privateSlot);
        return filled < slots ? slots - filled : 0;
    }

    uint32_t flags;
    int32_t user; // the one who made it
    uint32_t publicSlots;
    uint32_t privateSlots;
    XSessionInfo info;
    std::vector<XnKid> keys; // every id it's had: connections made before a migration go on
    std::vector<Member> members;
    Phase phase = Phase::Lobby;
    bool registered = false; // for arbitration
};

XSessionInfo NewSessionInfo(bool systemLink)
{
    XSessionInfo info;
    FillRandom(info.sessionId.bytes, sizeof(info.sessionId.bytes));
    // The top bits of an id tell a system link session's from a Live one's.
    info.sessionId.bytes[0] = static_cast<uint8_t>((info.sessionId.bytes[0] & 0x1F) | (systemLink ? 0 : 0x80));
    info.sessionId.bytes[7] |= 1;
    info.hostAddress = LocalXnAddr();
    FillRandom(info.sessionKey.bytes, sizeof(info.sessionKey.bytes));
    return info;
}

// Live would hand every machine the same nonce; the key is as secret, so it's made from that.
uint64_t NonceOf(const XSessionInfo& info)
{
    uint64_t parts[2];
    uint64_t id;
    std::memcpy(parts, info.sessionKey.bytes, sizeof(parts));
    std::memcpy(&id, info.sessionId.bytes, sizeof(id));
    const uint64_t nonce = (parts[0] ^ id) * 0x9E3779B97F4A7C15 ^ parts[1];
    return nonce ? nonce : 1;
}

// Runs a call on the session under the lock, unless it's deleted.
template <typename Call>
uint32_t OnSession(void* handle, XOverlapped* overlapped, Call&& call)
{
    auto* const session = xam::FromHandle<LanSession>(handle);
    if (!session)
        return xam::kErrorInvalidHandle;
    uint32_t error = xam::kErrorFunctionFailed;
    {
        std::lock_guard lock(s_mutex);
        if (session->phase != Phase::Deleted)
            error = call(*session);
    }
    return Finish(overlapped, error);
}

bool SameMember(const Member& a, const Member& b)
{
    return a.xuid == b.xuid && a.local == b.local;
}

// All of them join or none does. One already in stays as it was; private slots that are gone give way to public ones.
uint32_t Join(LanSession& session, const std::vector<Member>& joining)
{
    if (session.phase == Phase::InGame && (session.flags & (kInProgressDisabled | kArbitration)))
        return xam::kErrorFunctionFailed;
    const std::vector<Member> before = session.members;
    for (Member member : joining)
    {
        if (std::any_of(session.members.begin(), session.members.end(),
                        [&](const Member& in) { return SameMember(in, member); }))
            continue;
        member.privateSlot = member.privateSlot && session.Open(true);
        if (!session.Open(member.privateSlot))
        {
            session.members = before;
            return xam::kErrorFunctionFailed;
        }
        session.members.push_back(member);
    }
    return xam::kSuccess;
}

void Leave(LanSession& session, const Member& leaving)
{
    std::erase_if(session.members, [&](const Member& in) { return SameMember(in, leaving); });
}

std::vector<Advert::Property> AdvertProperties(uint32_t user)
{
    std::vector<Advert::Property> properties;
    for (const xam::UserProperty& property : xam::UserProperties(user))
    {
        const uint32_t type = property.id >> 28;
        const size_t size = type == 1 ? 4 : 8;
        if (type < 1 || type > 3 || property.value.size() != size)
            continue;
        uint64_t value = 0;
        std::memcpy(&value, property.value.data(), size);
        properties.push_back({property.id, value});
    }
    return properties;
}

// The hosted sessions that the check picks.
template <typename Check>
std::vector<Advert> Adverts(Check&& isWanted)
{
    std::vector<Advert> adverts;
    std::vector<uint32_t> users;
    {
        std::lock_guard lock(s_mutex);
        for (const LanSession* const session : Sessions())
        {
            if (session->phase == Phase::Deleted || !(session->flags & kHost))
                continue;
            const bool isClosed =
                session->phase == Phase::InGame && (session->flags & (kInProgressDisabled | kArbitration));
            Advert advert;
            advert.isOffered = (session->flags & kMatchmaking) && !isClosed;
            advert.isJoinable = (session->flags & kPresence) && !isClosed && !(session->flags & kViaPresenceDisabled);
            if (!isWanted(*session, advert))
                continue;
            for (const Member& member : session->members)
                advert.players.push_back(member.xuid);
            advert.info = session->info;
            advert.openPublic = session->Open(false);
            advert.openPrivate = session->Open(true);
            advert.filledPublic = session->Filled(false);
            advert.filledPrivate = session->Filled(true);
            adverts.push_back(std::move(advert));
            users.push_back(static_cast<uint32_t>(session->user));
        }
    }
    for (size_t i = 0; i < adverts.size(); ++i)
    {
        adverts[i].contexts = xam::UserContexts(users[i]);
        adverts[i].properties = AdvertProperties(users[i]);
    }
    return adverts;
}
} // namespace

std::vector<Advert> HostedSessions(const XnKid* id)
{
    return Adverts([id](const LanSession& session, const Advert& advert) {
        return id ? SameBytes(*id, session.info.sessionId) : advert.isOffered;
    });
}

std::vector<Advert> OnlineSessions()
{
    return Adverts([](const LanSession& session, const Advert&) {
        return (session.flags & (kPresence | kMatchmaking)) != 0;
    });
}

bool IsInSession()
{
    std::lock_guard lock(s_mutex);
    return std::any_of(Sessions().begin(), Sessions().end(),
                       [](const LanSession* session) { return session->phase != Phase::Deleted; });
}

bool FindInviteSession(XnKid* id)
{
    std::lock_guard lock(s_mutex);
    const auto found = std::find_if(Sessions().rbegin(), Sessions().rend(), [](const LanSession* session) {
        return session->phase != Phase::Deleted && (session->flags & kPresence) && !(session->flags & kInvitesDisabled);
    });
    if (found == Sessions().rend())
        return false;
    *id = (*found)->info.sessionId;
    return true;
}
} // namespace net

using namespace net;

// 0x82C51750. XSessionCreate. The host gets a new session's id, address and key; who joins one passes those in.
uint32_t LiveSession_util_82C51750(uint32_t flags, int32_t user, uint32_t publicSlots, uint32_t privateSlots,
                                     uint64_t* nonce, XSessionInfo* info, XOverlapped* overlapped, void** session)
{
    if (user < 0 || user >= 4 || !nonce || !info || !session)
        return xam::kErrorInvalidParameter;
    *session = reinterpret_cast<void*>(static_cast<intptr_t>(-1));
    const uint32_t limits = flags & 0xF00;
    if ((flags & 0xFFFFE0C0) || ((flags & kMatchmaking) && !(flags & kPeerNetwork)) ||
        ((flags & kArbitration) && !(flags & kStats)) || ((flags & kArbitration) && !(flags & kPeerNetwork)) ||
        ((flags & kHost) && !(flags & (kStats | kMatchmaking | kPeerNetwork))))
        return xam::kErrorInvalidParameter;
    if (limits)
    {
        const bool noPresence = !(flags & kPresence);
        if (!(flags & (kPresence | kMatchmaking)) || (noPresence && limits != (flags & kInProgressDisabled)) ||
            ((flags & kViaPresenceDisabled) && (flags & kFriendsOnly)))
            return xam::kErrorInvalidParameter;
    }

    uint32_t error = xam::kSuccess;
    platform::SigninInfo signin;
    if (platform::GetSigninInfo(static_cast<uint32_t>(user), 0, &signin))
        error = xam::kErrorNoSuchUser;
    else if ((flags & kNeedsLive) && !IsOnLive(user))
        error = kErrorNotLoggedOn;
    if (!error)
    {
        const XSessionInfo made = flags & kHost ? NewSessionInfo(!(flags & kNeedsLive)) : *info;
        if (RegisterKey(made.sessionId, made.sessionKey))
        {
            *info = made;
            *nonce = NonceOf(made);
            *session = xam::MakeHandle(std::make_unique<LanSession>(flags, user, publicSlots, privateSlots, made));
        }
        else
        {
            error = xam::kErrorFunctionFailed;
        }
    }
    if (error && !overlapped)
        *session = nullptr;
    return Finish(overlapped, error);
}

// 0x82C51900. XSessionModify. Slots that are taken stay, so fewer than those leaves none open.
uint32_t LiveSession_shared_helper(void* session, uint32_t flags, uint32_t publicSlots, uint32_t privateSlots,
                                     XOverlapped* overlapped)
{
    if ((flags & kViaPresenceDisabled) && (flags & kFriendsOnly))
        return xam::kErrorInvalidParameter;
    return OnSession(session, overlapped, [&](LanSession& it) {
        if (it.registered && ((flags ^ it.flags) & kArbitration))
            return xam::kErrorFunctionFailed;
        it.flags = (it.flags & ~kModifiable) | (flags & kModifiable);
        it.publicSlots = publicSlots;
        it.privateSlots = privateSlots;
        return xam::kSuccess;
    });
}

// 0x82C519C0. XSessionDelete
uint32_t LiveSession_shared_helper_82C519C0(void* session, XOverlapped* overlapped)
{
    auto* const it = xam::FromHandle<LanSession>(session);
    if (!it)
        return xam::kErrorInvalidHandle;
    bool deleted;
    {
        std::lock_guard lock(s_mutex);
        deleted = it->phase == Phase::Deleted;
    }
    if (deleted)
        return Finish(overlapped, xam::kErrorFunctionFailed);
    it->End();
    return Finish(overlapped, xam::kSuccess);
}

// 0x82C51A70. XSessionJoinLocal
uint32_t SharedVf0_util_helper_82C51A70(void* session, uint32_t count, const uint32_t* users,
                                        const uint32_t* privateSlots, XOverlapped* overlapped)
{
    if (!count || !users)
        return xam::kErrorInvalidParameter;
    std::vector<Member> joining;
    bool allOnLive = true;
    for (uint32_t i = 0; i < count; ++i)
    {
        platform::SigninInfo info;
        if (users[i] >= 4 || platform::GetSigninInfo(users[i], 0, &info))
            return Finish(overlapped, xam::kErrorNoSuchUser);
        allOnLive = allOnLive && info.state == 2;
        joining.push_back({info.xuid, true, privateSlots && privateSlots[i]});
    }
    return OnSession(session, overlapped, [&](LanSession& it) {
        return (it.flags & kNeedsLive) && !allOnLive ? kErrorNotLoggedOn : Join(it, joining);
    });
}

// 0x82C51B20. XSessionJoinRemote
uint32_t SharedVf0_util_helper_82C51B20(void* session, uint32_t count, const uint64_t* xuids,
                                        const uint32_t* privateSlots, XOverlapped* overlapped)
{
    if (!count || !xuids)
        return xam::kErrorInvalidParameter;
    std::vector<Member> joining;
    for (uint32_t i = 0; i < count; ++i)
        joining.push_back({xuids[i], false, privateSlots && privateSlots[i]});
    return OnSession(session, overlapped, [&](LanSession& it) { return Join(it, joining); });
}

// 0x82C51BD0. XSessionLeaveLocal. A user who signed out left with an XUID that can't be asked for any more.
uint32_t SharedVf0_util_helper_82C51BD0(void* session, uint32_t count, const uint32_t* users, XOverlapped* overlapped)
{
    if (!count || !users)
        return xam::kErrorInvalidParameter;
    return OnSession(session, overlapped, [&](LanSession& it) {
        for (uint32_t i = 0; i < count; ++i)
        {
            platform::SigninInfo info;
            if (users[i] < 4 && !platform::GetSigninInfo(users[i], 0, &info))
                Leave(it, {info.xuid, true, false});
        }
        return xam::kSuccess;
    });
}

// 0x82C51C78. XSessionLeaveRemote
uint32_t SharedVf0_util_helper_82C51C78(void* session, uint32_t count, const uint64_t* xuids, XOverlapped* overlapped)
{
    if (!count || !xuids)
        return xam::kErrorInvalidParameter;
    return OnSession(session, overlapped, [&](LanSession& it) {
        for (uint32_t i = 0; i < count; ++i)
            Leave(it, {xuids[i], false, false});
        return xam::kSuccess;
    });
}

// 0x82C51D20. XSessionArbitrationRegister. Live gathers each machine's registration; without it everyone who joined
// counts as registered, each remote user as a machine of their own.
uint32_t LiveSession_vf1_helper(void* session, uint32_t, uint64_t, uint32_t* size, void* results,
                                  XOverlapped* overlapped)
{
    if (!size)
        return xam::kErrorInvalidParameter;
    if (!results || *size < kRegistrationSize)
    {
        *size = kRegistrationSize;
        return xam::kErrorInsufficientBuffer;
    }
    return OnSession(session, overlapped, [&](LanSession& it) {
        if (!(it.flags & kArbitration) || it.phase != Phase::Lobby)
            return xam::kErrorFunctionFailed;
        auto* const header = static_cast<XSessionRegistrationResults*>(results);
        auto* const registrants = reinterpret_cast<XSessionRegistrant*>(header + 1);
        auto* xuids = reinterpret_cast<uint64_t*>(registrants + kMaxRegistrants);
        uint32_t count = 0;
        const auto add = [&](uint64_t machine) {
            XSessionRegistrant& registrant = registrants[count++];
            registrant.machineId = machine;
            registrant.trustworthiness = 1;
            registrant.userCount = 0;
            registrant.xuids = xuids;
            xuids += kMaxRegistrantUsers;
            return &registrant;
        };
        XSessionRegistrant* const own = add(MachineId());
        for (const Member& member : it.members)
        {
            if (member.local && own->userCount < kMaxRegistrantUsers)
                own->xuids[own->userCount++] = member.xuid;
            else if (!member.local && count < kMaxRegistrants)
                add(member.xuid)->xuids[0] = member.xuid;
        }
        for (uint32_t i = 1; i < count; ++i)
            registrants[i].userCount = 1;
        header->registrantCount = count;
        header->registrants = registrants;
        it.registered = true;
        return xam::kSuccess;
    });
}

// 0x82C51E00. XSessionStart
uint32_t LiveSession_vf1_helper_82C51E00(void* session, uint32_t, XOverlapped* overlapped)
{
    return OnSession(session, overlapped, [](LanSession& it) {
        if (it.phase != Phase::Lobby || ((it.flags & kArbitration) && !it.registered))
            return xam::kErrorFunctionFailed;
        it.phase = Phase::InGame;
        return xam::kSuccess;
    });
}

// 0x82C51EA0. XSessionEnd
uint32_t LiveSession_vf1_helper_82C51EA0(void* session, XOverlapped* overlapped)
{
    return OnSession(session, overlapped, [](LanSession& it) {
        if (it.phase != Phase::InGame)
            return xam::kErrorFunctionFailed;
        it.phase = Phase::Lobby;
        it.registered = false;
        return xam::kSuccess;
    });
}

// 0x82C522C0. XSessionMigrateHost. The new host gets a new id, address and key, which the others then pass in.
uint32_t SharedVf0_shared_82C522C0(void* session, int32_t user, XSessionInfo* info, XOverlapped* overlapped)
{
    if (!info)
        return xam::kErrorInvalidParameter;
    const bool hosts = user != kNoUser;
    if (hosts && (user < 0 || user >= 4))
        return xam::kErrorInvalidParameter;
    auto* const it = xam::FromHandle<LanSession>(session);
    if (!it)
        return xam::kErrorInvalidHandle;
    uint32_t flags;
    {
        std::lock_guard lock(s_mutex);
        if (it->phase == Phase::Deleted)
            return Finish(overlapped, xam::kErrorFunctionFailed);
        flags = it->flags;
    }
    if (hosts && (flags & kNeedsLive) && !IsOnLive(user))
        return Finish(overlapped, kErrorNotLoggedOn);
    const XSessionInfo moved = hosts ? NewSessionInfo(!(flags & kNeedsLive)) : *info;
    if (!RegisterKey(moved.sessionId, moved.sessionKey))
        return Finish(overlapped, xam::kErrorFunctionFailed);
    {
        std::lock_guard lock(s_mutex);
        it->keys.push_back(moved.sessionId);
        it->info = moved;
        it->flags = hosts ? it->flags | kHost : it->flags & ~kHost;
        if (hosts)
            it->user = user;
    }
    *info = moved;
    return Finish(overlapped, xam::kSuccess);
}
