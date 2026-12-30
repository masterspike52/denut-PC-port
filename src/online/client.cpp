#include "online/client.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#include "net/transport.h"
#include "online/service.h"
#include "xam/xam.h"

namespace online
{
namespace
{
using rexglue_guide::LiveSnapshot;
using Clock = std::chrono::steady_clock;

constexpr const char* kRelayVariable = "REXLIVELESS_FORCE_RELAY"; // nothing goes straight, for tests
// The lobbies are listed under a name of their own, as reNut's players, who have the title, can't join them.
constexpr const char* kLobbyTitle = "DENUT";
constexpr uint32_t kInviteAccepted = 0x02000002; // XN_LIVE_INVITE_ACCEPTED

constexpr auto kLookEvery = std::chrono::milliseconds(200); // at the account, and the sessions hosted here
constexpr auto kListEvery = std::chrono::seconds(3);
constexpr auto kResolveEvery = std::chrono::seconds(3);
constexpr auto kInvitedFor = std::chrono::seconds(60);
constexpr size_t kMaxCriteria = 32; // what net/session_search.cpp has room for

struct Listed // a session of a player elsewhere
{
    net::Advert advert;
    uint64_t host = 0;
};

struct Identity // as the game was last told of it
{
    std::string name;
    uint64_t xuid = 0;
    bool isOnline = false;

    bool operator==(const Identity&) const = default;
};

struct Client
{
    std::mutex mutex; // over these
    std::condition_variable wake;
    std::deque<std::function<void()>> jobs;
    bool isAccountNew = false;
    bool isOnline = false;
    std::vector<Friend> friends;
    std::optional<XInviteInfo> accepted;
    std::map<uint64_t, Clock::time_point> invited;

    // The rest is the client's thread's own.
    LiveSnapshot account;
    Identity told;
    std::string run; // tells the service this run's sessions from those of one that crashed
    std::map<std::string, std::string> published; // what was last sent, by session
    std::vector<Listed> listed;
    Clock::time_point nextList{};
    std::string relayTold; // what the relay was last set from
    Clock::time_point nextResolve{};
};

Client& TheClient()
{
    static auto* const client = new Client; // its thread runs until the process ends
    return *client;
}

Reply Ask(const char* method, const std::string& path, const std::string& body)
{
    return online::Ask(TheClient().account, method, path, body);
}

uint32_t AddressOf(const std::string& text) // of an IPv4 address, else 0
{
    unsigned int parts[4];
    char rest;
    if (std::sscanf(text.c_str(), "%3u.%3u.%3u.%3u%c", &parts[0], &parts[1], &parts[2], &parts[3], &rest) != 4)
        return 0;
    uint32_t address = 0;
    for (const unsigned int part : parts)
        address = address << 8 | (part & 0xFF);
    return address;
}

void TakeRelay(Client& c)
{
    const LiveSnapshot& account = c.account;
    net::Relay relay{};
    if (!account.relay_port || !ReadHex(account.relay_key, relay.key, sizeof(relay.key)))
        return;
    const std::string from = account.server_host + ' ' + std::to_string(account.relay_port) + ' ' + account.relay_key +
                             ' ' + account.public_ip;
    const Clock::time_point now = Clock::now();
    if (from == c.relayTold || now < c.nextResolve)
        return;
    c.nextResolve = now + kResolveEvery;
    relay.server = {net::udp::Resolve(account.server_host.c_str()), account.relay_port};
    if (!relay.server.address)
        return;
    relay.ownAddress = AddressOf(account.public_ip);
    const char* const isForced = std::getenv(kRelayVariable);
    relay.isOnlyWay = isForced && *isForced == '1';
    net::SetRelay(relay);
    c.relayTold = from;
}

// The game knows the player by the account's name and XUID from here on, or by the profile's again without one. It
// stays as it was while they're in a session, where others know them by it.
void TellGame(Client& c)
{
    const LiveSnapshot& account = c.account;
    Identity now;
    if (account.signed_in)
        now = {account.me.gamertag, account.me.xuid, account.connected};
    if (now == c.told || net::IsInSession())
        return;
    xam::SetOnlinePlayer(now.name, now.xuid, now.isOnline);
    net::SetOnlinePlayer(now.xuid);
    if (!now.xuid)
    {
        net::SetRelay({});
        c.relayTold.clear();
    }
    c.told = std::move(now);
}

Json JsonOf(const net::Advert& advert, const std::string& run)
{
    Json contexts = Json::Array();
    for (const xam::UserContext& context : advert.contexts)
    {
        Json entry = Json::Object();
        entry.Set("id", Json::Unsigned(context.id));
        entry.Set("value", Json::Unsigned(context.value));
        contexts.Add(std::move(entry));
    }
    Json values = Json::Array();
    for (const net::Advert::Property& property : advert.properties)
    {
        Json entry = Json::Object();
        entry.Set("id", Json::Unsigned(property.id));
        entry.Set("value", Json::String(HexOf(property.value))); // 64 bits, which a JSON number doesn't keep
        values.Add(std::move(entry));
    }
    Json players = Json::Array();
    for (const uint64_t player : advert.players)
        players.Add(Json::String(HexOf(player)));
    Json properties = Json::Object();
    properties.Set("values", std::move(values));
    properties.Set("players", std::move(players));

    Json body = Json::Object();
    body.Set("id", Json::String(TextOf(advert.info.sessionId)));
    body.Set("title_id", Json::String(kLobbyTitle));
    body.Set("info", Json::String(HexOf(&advert.info, sizeof(advert.info))));
    body.Set("flags", Json::Unsigned((advert.isOffered ? 1u : 0u) | (advert.isJoinable ? 2u : 0u)));
    body.Set("slots_public", Json::Unsigned(advert.openPublic + advert.filledPublic));
    body.Set("slots_private", Json::Unsigned(advert.openPrivate + advert.filledPrivate));
    body.Set("filled_public", Json::Unsigned(advert.filledPublic));
    body.Set("filled_private", Json::Unsigned(advert.filledPrivate));
    body.Set("properties", std::move(properties));
    body.Set("contexts", std::move(contexts));
    body.Set("run", Json::String(run));
    return body;
}

bool ReadListed(const Json& session, Listed* out)
{
    net::Advert& advert = out->advert;
    if (Text(session, "title_id") != kLobbyTitle || !ReadHex(Text(session, "info"), &advert.info, sizeof(advert.info)))
        return false;
    const auto open = [&](const char* slots, const char* filled, uint32_t* openOut, uint32_t* filledOut) {
        const uint64_t all = std::min<uint64_t>(Number(session, slots), 64);
        const uint64_t taken = std::min(Number(session, filled), all);
        *openOut = static_cast<uint32_t>(all - taken);
        *filledOut = static_cast<uint32_t>(taken);
    };
    open("slots_public", "filled_public", &advert.openPublic, &advert.filledPublic);
    open("slots_private", "filled_private", &advert.openPrivate, &advert.filledPrivate);
    const uint64_t flags = Number(session, "flags");
    advert.isOffered = (flags & 1) != 0;
    advert.isJoinable = (flags & 2) != 0;
    ForEach(session, "contexts", [&](const Json& entry) {
        if (advert.contexts.size() < kMaxCriteria)
            advert.contexts.push_back(
                {static_cast<uint32_t>(Number(entry, "id")), static_cast<uint32_t>(Number(entry, "value"))});
    });
    if (const Json* const properties = Member(session, "properties", Json::Kind::Object))
    {
        ForEach(*properties, "values", [&](const Json& entry) {
            const auto id = static_cast<uint32_t>(Number(entry, "id"));
            if (advert.properties.size() < kMaxCriteria && id >> 28 >= 1 && id >> 28 <= 3)
                advert.properties.push_back({id, NumberOf(Text(entry, "value"))});
        });
        ForEach(*properties, "players", [&](const Json& player) {
            if (player.GetKind() == Json::Kind::String)
                advert.players.push_back(NumberOf(player.Text()));
        });
    }
    if (const Json* const host = Member(session, "host", Json::Kind::Object))
        out->host = NumberOf(Text(*host, "xuid"));
    return net::MachineIdOf(advert.info.hostAddress) != net::MachineId();
}

std::vector<Listed> AskForListed(std::string* problem)
{
    std::vector<Listed> listed;
    const Reply reply = Ask("GET", std::string("/api/sessions?title_id=") + kLobbyTitle, {});
    *problem = reply.problem;
    ForEach(reply.body, "sessions", [&](const Json& session) {
        Listed entry;
        if (ReadListed(session, &entry))
            listed.push_back(std::move(entry));
    });
    return listed;
}

std::optional<net::Advert> AskForSession(const XnKid& id, std::string* problem)
{
    const Reply reply = Ask("GET", "/api/sessions/" + TextOf(id), {});
    *problem = reply.problem;
    const Json* const session = Member(reply.body, "session", Json::Kind::Object);
    Listed listed;
    if (!session || !ReadListed(*session, &listed))
        return std::nullopt;
    return std::move(listed.advert);
}

// Keeps the service's list of the sessions hosted here as they are.
void Publish(Client& c)
{
    std::map<std::string, std::string> hosted;
    for (const net::Advert& advert : net::OnlineSessions())
        hosted.emplace(TextOf(advert.info.sessionId), JsonOf(advert, c.run).Dump());
    for (const auto& [id, text] : hosted)
    {
        const auto known = c.published.find(id);
        if (known != c.published.end() && known->second == text)
            continue;
        if (!Ask("POST", "/api/sessions", text).problem.empty())
            return; // it's tried again
        c.published[id] = text;
    }
    for (auto it = c.published.begin(); it != c.published.end();)
    {
        if (hosted.contains(it->first))
        {
            ++it;
            continue;
        }
        if (!Ask("DELETE", "/api/sessions/" + it->first, {}).status)
            return;
        it = c.published.erase(it);
    }
}

// Their sessions are only asked for while one of them is on denut.
void TakeFriends(Client& c)
{
    const Clock::time_point now = Clock::now();
    std::vector<Friend> friends;
    bool isAnyHere = false;
    for (const rexglue_guide::Friend& entry : c.account.friends)
    {
        Friend one;
        one.name = entry.profile.gamertag;
        one.xuid = entry.profile.xuid;
        one.isOnline = entry.online;
        one.isHere = entry.online && entry.status == kPresence;
        one.presence = entry.status;
        one.title = static_cast<uint32_t>(NumberOf(entry.title_id));
        isAnyHere = isAnyHere || one.isHere;
        friends.push_back(std::move(one));
    }
    if (!isAnyHere || !c.account.connected)
    {
        c.listed.clear();
    }
    else if (now >= c.nextList)
    {
        std::string problem;
        std::vector<Listed> listed = AskForListed(&problem);
        if (problem.empty())
            c.listed = std::move(listed);
        c.nextList = Clock::now() + kListEvery;
    }
    for (Friend& one : friends)
    {
        const auto found = std::find_if(c.listed.begin(), c.listed.end(), [&](const Listed& entry) {
            const std::vector<uint64_t>& players = entry.advert.players;
            return entry.host == one.xuid || std::find(players.begin(), players.end(), one.xuid) != players.end();
        });
        if (!one.isHere || found == c.listed.end())
            continue;
        one.session = found->advert.info.sessionId;
        one.isJoinable = found->advert.isJoinable && (found->advert.openPublic || found->advert.openPrivate);
    }
    std::stable_sort(friends.begin(), friends.end(), [](const Friend& a, const Friend& b) {
        return a.isOnline != b.isOnline ? a.isOnline : a.name < b.name;
    });
    const std::lock_guard lock(c.mutex);
    std::erase_if(c.invited, [&](const auto& entry) { return now - entry.second > kInvitedFor; });
    for (Friend& one : friends)
        one.isInvited = c.invited.contains(one.xuid);
    c.friends = std::move(friends);
}

void TakeAccount(Client& c)
{
    LiveSnapshot now = rexglue_guide::live::Snapshot();
    if (!now.signed_in)
        now = {};
    if (now.token != c.account.token)
    {
        c.published.clear();
        c.listed.clear();
        c.nextList = {};
    }
    c.account = std::move(now);
    const std::lock_guard lock(c.mutex);
    c.isOnline = c.account.connected;
}

void Run()
{
    Client& c = TheClient();
    for (;;)
    {
        std::function<void()> job;
        {
            const auto isWanted = [&] { return c.isAccountNew || !c.jobs.empty(); };
            std::unique_lock lock(c.mutex);
            if (c.account.signed_in || c.told.xuid)
                c.wake.wait_for(lock, kLookEvery, isWanted);
            else
                c.wake.wait(lock, isWanted);
            c.isAccountNew = false;
            if (!c.jobs.empty())
            {
                job = std::move(c.jobs.front());
                c.jobs.pop_front();
            }
        }
        TakeAccount(c);
        TellGame(c);
        if (c.account.signed_in)
            TakeRelay(c);
        if (job)
            job();
        TakeFriends(c);
        if (c.account.connected)
            Publish(c);
    }
}

void Do(std::function<void()> job)
{
    Client& c = TheClient();
    const std::lock_guard lock(c.mutex);
    c.jobs.push_back(std::move(job));
    c.wake.notify_one();
}

std::string Invite(Client& c, const std::vector<uint64_t>& players)
{
    XnKid session;
    if (!c.account.connected)
        return "You aren't online.";
    if (!net::FindInviteSession(&session))
        return "You aren't in a game that others can join.";
    for (const uint64_t player : players)
    {
        for (const Friend& one : c.friends) // which only this thread changes
        {
            if (one.xuid == player && one.isOnline && one.title == xam::kTitleId && !one.isHere)
                return one.name + " isn't playing on denut.";
        }
        Json body = Json::Object();
        body.Set("to", Json::String(HexOf(player)));
        body.Set("session_id", Json::String(TextOf(session)));
        body.Set("title_id", Json::String(kLobbyTitle));
        body.Set("text", Json::String("invited you to play Nuts & Bolts on denut"));
        if (std::string problem = Ask("POST", "/api/invites", body.Dump()).problem; !problem.empty())
            return problem;
        const std::lock_guard lock(c.mutex);
        c.invited[player] = Clock::now();
    }
    return {};
}

// The Xbox's guide would start the game with this; the party picks it up from the notification.
std::string Join(Client& c, const XnKid& id, uint64_t inviter, bool isInvite)
{
    if (!c.account.connected)
        return "You aren't online.";
    std::string problem;
    const std::optional<net::Advert> session = AskForSession(id, &problem);
    if (!session)
        return problem.empty() ? "That game has ended." : problem;
    XInviteInfo info{};
    info.inviteeXuid = c.account.me.xuid;
    info.inviterXuid = inviter;
    info.titleId = xam::kTitleId;
    info.sessionInfo = session->info;
    info.fromGameInvite = isInvite ? 1 : 0;
    {
        const std::lock_guard lock(c.mutex);
        c.accepted = info;
    }
    xam::PostNotification(kInviteAccepted, 0);
    return {};
}
} // namespace

void Start()
{
    Client& c = TheClient();
    uint8_t run[8];
    net::FillRandom(run, sizeof(run));
    c.run = HexOf(run, sizeof(run));
    TakeAccount(c);
    TellGame(c);
    std::thread(Run).detach();
}

void AccountChanged()
{
    Client& c = TheClient();
    const std::lock_guard lock(c.mutex);
    c.isAccountNew = true;
    c.wake.notify_one();
}

std::vector<Friend> Friends()
{
    Client& c = TheClient();
    const std::lock_guard lock(c.mutex);
    return c.friends;
}

bool IsOnline()
{
    Client& c = TheClient();
    const std::lock_guard lock(c.mutex);
    return c.isOnline;
}

void SendInvites(const std::vector<uint64_t>& players, Done done)
{
    Do([players, done = std::move(done)] { done(Invite(TheClient(), players)); });
}

void JoinSession(const XnKid& session, uint64_t inviter, bool isInvite, Done done)
{
    Do([session, inviter, isInvite, done = std::move(done)] {
        done(Join(TheClient(), session, inviter, isInvite));
    });
}

std::optional<XInviteInfo> AcceptedInvite()
{
    Client& c = TheClient();
    const std::lock_guard lock(c.mutex);
    return c.accepted;
}

void FindSessions(Found found)
{
    if (!IsOnline())
    {
        found({});
        return;
    }
    Do([found = std::move(found)] {
        std::string problem;
        std::vector<net::Advert> adverts;
        for (Listed& entry : AskForListed(&problem))
        {
            if (entry.advert.isOffered)
                adverts.push_back(std::move(entry.advert));
        }
        found(std::move(adverts));
    });
}

void FindSession(const XnKid& id, Found found)
{
    if (!IsOnline())
    {
        found({});
        return;
    }
    Do([id, found = std::move(found)] {
        std::string problem;
        std::vector<net::Advert> adverts;
        if (std::optional<net::Advert> session = AskForSession(id, &problem))
            adverts.push_back(std::move(*session));
        found(std::move(adverts));
    });
}

std::string TextOf(const XnKid& session)
{
    return HexOf(session.bytes, sizeof(session.bytes));
}

bool ReadSession(const std::string& text, XnKid* session)
{
    return ReadHex(text, session->bytes, sizeof(session->bytes));
}
} // namespace online
