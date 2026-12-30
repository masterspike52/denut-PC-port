#include "net/session_search.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "game/live_search.h"
#include "libraries/xam.h"
#include "net/live_calls.h"
#include "net/sessions.h"
#include "online/client.h"
#include "physics/objects.h"
#include "platform/platform.h"

// XSessionSearch without Live's servers: the LAN is asked by broadcast, where each host answers for its own sessions,
// and the online service for those of its players.
namespace net
{
namespace
{
constexpr uint64_t kQueryTime = 1000; // milliseconds to wait for hosts
constexpr uint64_t kLookupTime = 1500;
constexpr uint64_t kOnlineTime = 6000; // at most, for the online service's answer
constexpr uint64_t kAskAgain = 300; // broadcasts can get lost
constexpr uint32_t kIdleWait = 200;
constexpr uint32_t kMaxResults = 64;
constexpr uint32_t kMaxCriteria = 32; // the contexts, and the properties, one advert carries

// The game's matchmaking properties: a host's build, and the size of its party's match with the range asked for.
constexpr uint32_t kPropertyVersion = 0x10000002;
constexpr uint32_t kPropertyRangeLow = 0x10000007;
constexpr uint32_t kPropertyRangeHigh = 0x10000008;
constexpr uint32_t kPropertyValue = 0x10000009;

struct SearchBody
{
    uint32_t byId; // whether the header's session is looked for, else every one in matchmaking
};
struct ReplyBody // the contexts and then the properties follow it
{
    XSessionInfo info;
    uint32_t openPublic;
    uint32_t openPrivate;
    uint32_t filledPublic;
    uint32_t filledPrivate;
    uint32_t contexts;
    uint32_t properties;
};
static_assert(sizeof(ReplyBody) == 84);
static_assert(sizeof(xam::UserContext) == 8);
static_assert(sizeof(Advert::Property) == 16);
static_assert(sizeof(PacketHeader) + sizeof(ReplyBody) +
                  kMaxCriteria * (sizeof(xam::UserContext) + sizeof(Advert::Property)) <=
              kMaxPacket);

struct Criteria
{
    uint32_t slots = 1; // public ones that must be open
    std::vector<XUserContext> contexts;
    std::vector<XUserProperty> properties;
};

struct Search
{
    uint32_t id = 0;
    bool byId = false;
    XnKid session{};
    Criteria criteria;
    uint32_t maxResults = 0;
    void* results = nullptr;
    uint64_t call = 0;                // with an overlapped
    platform::Event* done = nullptr;  // without: the caller waits for it
    uint64_t started = 0;
    uint64_t lastAsked = 0;
    bool isAskingOnline = true;
    std::vector<Advert> found;
};

struct State
{
    std::mutex mutex;
    std::vector<std::shared_ptr<Search>> searches;
    uint32_t nextId = 0;
};

State& TheState()
{
    static State* const s_state = new State; // the service thread may outlive static objects
    return *s_state;
}

constexpr uint32_t ResultsSize(uint32_t results)
{
    return static_cast<uint32_t>(
        sizeof(XSessionSearchResultHeader) +
        results * (sizeof(XSessionSearchResult) + kMaxCriteria * (sizeof(XUserProperty) + sizeof(XUserContext))));
}

// Fills a buffer of ResultsSize(found.size()) bytes or more, laid out as the results, properties and contexts.
void WriteResults(void* buffer, const std::vector<Advert>& found)
{
    auto* const header = static_cast<XSessionSearchResultHeader*>(buffer);
    auto* const results = reinterpret_cast<XSessionSearchResult*>(header + 1);
    auto* properties = reinterpret_cast<XUserProperty*>(results + found.size());
    auto* contexts = reinterpret_cast<XUserContext*>(properties + found.size() * kMaxCriteria);
    header->resultCount = static_cast<uint32_t>(found.size());
    header->results = found.empty() ? nullptr : results;
    for (size_t i = 0; i < found.size(); ++i)
    {
        const Advert& advert = found[i];
        XSessionSearchResult& result = results[i];
        result.sessionInfo = advert.info;
        result.openPublicSlots = advert.openPublic;
        result.openPrivateSlots = advert.openPrivate;
        result.filledPublicSlots = advert.filledPublic;
        result.filledPrivateSlots = advert.filledPrivate;
        result.propertyCount = static_cast<uint32_t>(advert.properties.size());
        result.contextCount = static_cast<uint32_t>(advert.contexts.size());
        result.properties = properties;
        result.contexts = contexts;
        for (const Advert::Property& from : advert.properties)
        {
            XUserProperty& to = *properties++;
            std::memset(&to, 0, sizeof(to));
            to.propertyId = from.id;
            to.propertyValue.type = static_cast<uint8_t>(from.id >> 28);
            if (to.propertyValue.type == 1)
                std::memcpy(&to.propertyValue.payload.asInt32, &from.value, sizeof(int32_t));
            else
                std::memcpy(&to.propertyValue.payload.asInt64, &from.value, sizeof(int64_t));
        }
        for (const xam::UserContext& from : advert.contexts)
            *contexts++ = {from.id, from.value};
    }
}

bool FindInt(const std::vector<XUserProperty>& properties, uint32_t id, int32_t* value)
{
    for (const XUserProperty& property : properties)
    {
        if (property.propertyId == id && property.propertyValue.type == 1)
        {
            *value = property.propertyValue.payload.asInt32;
            return true;
        }
    }
    return false;
}

bool FindInt(const std::vector<Advert::Property>& properties, uint32_t id, int32_t* value)
{
    for (const Advert::Property& property : properties)
    {
        if (property.id == id)
        {
            std::memcpy(value, &property.value, sizeof(*value));
            return true;
        }
    }
    return false;
}

// The query itself ran on Live's servers. This asks for the same build, a match size in the range and equal contexts,
// where one a host never set is 0.
bool Matches(const Criteria& criteria, const Advert& advert)
{
    if (advert.openPublic < criteria.slots)
        return false;
    for (const XUserContext& wanted : criteria.contexts)
    {
        uint32_t value = 0;
        for (const xam::UserContext& context : advert.contexts)
        {
            if (context.id == wanted.contextId)
                value = context.value;
        }
        if (value != wanted.contextValue)
            return false;
    }
    int32_t wanted;
    int32_t value;
    if (FindInt(criteria.properties, kPropertyVersion, &wanted) &&
        (!FindInt(advert.properties, kPropertyVersion, &value) || value != wanted))
        return false;
    if (FindInt(advert.properties, kPropertyValue, &value))
    {
        if (FindInt(criteria.properties, kPropertyRangeLow, &wanted) && value < wanted)
            return false;
        if (FindInt(criteria.properties, kPropertyRangeHigh, &wanted) && value > wanted)
            return false;
    }
    return true;
}

// Called with the search taken off the list, so that nothing else adds to it.
void End(Search& search)
{
    if (search.done)
    {
        platform::SetEvent(search.done);
        return;
    }
    xam::EndCall(search.call, [&search](uint32_t*) {
        WriteResults(search.results, search.found);
        return xam::kSuccess;
    });
}

void Answer(const Path& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    SearchBody body;
    if (size < sizeof(body))
        return;
    std::memcpy(&body, payload, sizeof(body));
    for (const Advert& advert : HostedSessions(body.byId ? &header.session : nullptr))
    {
        const size_t contexts = std::min<size_t>(advert.contexts.size(), kMaxCriteria);
        const size_t properties = std::min<size_t>(advert.properties.size(), kMaxCriteria);
        const ReplyBody reply{advert.info,
                              advert.openPublic,
                              advert.openPrivate,
                              advert.filledPublic,
                              advert.filledPrivate,
                              static_cast<uint32_t>(contexts),
                              static_cast<uint32_t>(properties)};
        const size_t contextsSize = contexts * sizeof(xam::UserContext);
        const size_t propertiesSize = properties * sizeof(Advert::Property);
        std::vector<uint8_t> out(sizeof(reply) + contextsSize + propertiesSize);
        std::memcpy(out.data(), &reply, sizeof(reply));
        if (contextsSize)
            std::memcpy(out.data() + sizeof(reply), advert.contexts.data(), contextsSize);
        if (propertiesSize)
            std::memcpy(out.data() + sizeof(reply) + contextsSize, advert.properties.data(), propertiesSize);
        SendPacket(from, PacketType::SearchReply, advert.info.sessionId, 0, header.association, out.data(),
                   static_cast<uint32_t>(out.size()));
    }
}

bool ReadAdvert(const uint8_t* payload, uint32_t size, Advert* advert)
{
    ReplyBody reply;
    if (size < sizeof(reply))
        return false;
    std::memcpy(&reply, payload, sizeof(reply));
    if (reply.contexts > kMaxCriteria || reply.properties > kMaxCriteria)
        return false;
    const size_t contextsSize = reply.contexts * sizeof(xam::UserContext);
    const size_t propertiesSize = reply.properties * sizeof(Advert::Property);
    if (size < sizeof(reply) + contextsSize + propertiesSize)
        return false;
    advert->info = reply.info;
    advert->openPublic = reply.openPublic;
    advert->openPrivate = reply.openPrivate;
    advert->filledPublic = reply.filledPublic;
    advert->filledPrivate = reply.filledPrivate;
    advert->contexts.resize(reply.contexts);
    advert->properties.resize(reply.properties);
    if (contextsSize)
        std::memcpy(advert->contexts.data(), payload + sizeof(reply), contextsSize);
    if (propertiesSize)
        std::memcpy(advert->properties.data(), payload + sizeof(reply) + contextsSize, propertiesSize);
    return true;
}

bool IsWanted(const Search& search, const Advert& advert)
{
    return search.byId ? SameBytes(search.session, advert.info.sessionId) : Matches(search.criteria, advert);
}

// Of the two that may describe a session, the one from its host itself is the newer.
void Take(Search& search, Advert advert, bool isHosts)
{
    const auto known = std::find_if(search.found.begin(), search.found.end(), [&](const Advert& other) {
        return SameBytes(other.info.sessionId, advert.info.sessionId);
    });
    if (known == search.found.end())
    {
        if (search.found.size() < search.maxResults)
            search.found.push_back(std::move(advert));
    }
    else if (isHosts)
    {
        *known = std::move(advert);
    }
}

void TakeAnswer(const Path& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    Advert advert;
    if (!ReadAdvert(payload, size, &advert) || MachineIdOf(advert.info.hostAddress) != header.sender)
        return;
    State& s = TheState();
    std::lock_guard lock(s.mutex);
    for (const auto& search : s.searches)
    {
        if (search->id != header.echo)
            continue;
        if (!IsWanted(*search, advert))
            return;
        LearnRoute(header.sender, from);
        Take(*search, std::move(advert), true);
        return;
    }
}

// What the online service lists, on its client's thread.
void TakeListed(uint32_t id, std::vector<Advert> adverts)
{
    {
        State& s = TheState();
        std::lock_guard lock(s.mutex);
        const auto found =
            std::find_if(s.searches.begin(), s.searches.end(), [id](const auto& search) { return search->id == id; });
        if (found == s.searches.end())
            return;
        Search& search = **found;
        search.isAskingOnline = false;
        for (Advert& advert : adverts)
        {
            if (IsWanted(search, advert))
                Take(search, std::move(advert), false);
        }
    }
    WakeService();
}

void AskOnline(const Search& search)
{
    const auto done = [id = search.id](std::vector<Advert> adverts) { TakeListed(id, std::move(adverts)); };
    if (search.byId)
        online::FindSession(search.session, done);
    else
        online::FindSessions(done);
}

// Starts the search, or sees to the call of one that can't.
uint32_t Begin(const std::shared_ptr<Search>& search, XOverlapped* overlapped)
{
    if (!Open())
        return Finish(overlapped, xam::kErrorFunctionFailed);
    if (overlapped)
        search->call = xam::BeginCall(overlapped);
    else
        search->done = platform::CreateManualResetEvent();
    search->started = NowMilliseconds();
    {
        State& s = TheState();
        std::lock_guard lock(s.mutex);
        search->id = ++s.nextId;
        s.searches.push_back(search);
    }
    AskOnline(*search);
    WakeService();
    if (overlapped)
        return xam::kErrorIoPending;
    platform::WaitEvent(search->done);
    platform::DestroyEvent(search->done);
    WriteResults(search->results, search->found);
    return xam::kSuccess;
}

// XSessionSearch and XSessionSearchEx.
uint32_t Query(int32_t user, uint32_t maxResults, uint32_t users, uint16_t propertyCount, uint16_t contextCount,
               const XUserProperty* properties, const XUserContext* contexts, uint32_t* size, void* results,
               XOverlapped* overlapped)
{
    if (user < 0 || user >= 4 || !size || !maxResults || maxResults > kMaxResults)
        return xam::kErrorInvalidParameter;
    const uint32_t needed = ResultsSize(maxResults);
    if (!results || *size < needed)
    {
        *size = needed;
        return xam::kErrorInsufficientBuffer;
    }
    if ((propertyCount && !properties) || (contextCount && !contexts))
        return xam::kErrorInvalidParameter;
    WriteResults(results, {});
    if (!IsOnLive(user))
        return Finish(overlapped, kErrorNotLoggedOn);
    const auto search = std::make_shared<Search>();
    search->maxResults = maxResults;
    search->results = results;
    search->criteria.slots = std::max(users, 1u);
    search->criteria.properties.assign(properties, properties + propertyCount);
    search->criteria.contexts.assign(contexts, contexts + contextCount);
    return Begin(search, overlapped);
}
} // namespace

void HandleSearchPacket(const Path& from, const PacketHeader& header, const uint8_t* payload, uint32_t size)
{
    if (header.type == PacketType::Search)
        Answer(from, header, payload, size);
    else
        TakeAnswer(from, header, payload, size);
}

uint32_t StepSearches()
{
    State& s = TheState();
    std::vector<std::shared_ptr<Search>> ended;
    uint32_t wait = kIdleWait;
    {
        std::lock_guard lock(s.mutex);
        const uint64_t now = NowMilliseconds();
        for (size_t i = 0; i < s.searches.size();)
        {
            Search& search = *s.searches[i];
            const uint64_t time = search.isAskingOnline ? kOnlineTime : search.byId ? kLookupTime : kQueryTime;
            const bool over = now - search.started >= time || (search.byId && !search.found.empty()) ||
                              (search.call && !xam::IsCallPending(search.call));
            if (over)
            {
                ended.push_back(s.searches[i]);
                s.searches.erase(s.searches.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }
            wait = 20;
            if (now - search.lastAsked >= kAskAgain)
            {
                search.lastAsked = now;
                const SearchBody body{search.byId ? 1u : 0u};
                BroadcastPacket(PacketType::Search, search.session, search.id, &body, sizeof(body));
            }
            ++i;
        }
    }
    for (const auto& search : ended)
        End(*search);
    return wait;
}

void AbortSearches()
{
    State& s = TheState();
    std::vector<std::shared_ptr<Search>> ended;
    {
        std::lock_guard lock(s.mutex);
        ended.swap(s.searches);
    }
    for (const auto& search : ended)
        End(*search);
}
} // namespace net

// 0x82C51F50. XSessionSearch
uint32_t LiveSearch_vf9_helper_82C51F50(uint32_t, int32_t user, uint32_t maxResults, uint16_t propertyCount,
                                           uint16_t contextCount, const XUserProperty* properties,
                                           const XUserContext* contexts, uint32_t* size, void* results,
                                           XOverlapped* overlapped)
{
    return net::Query(user, maxResults, 1, propertyCount, contextCount, properties, contexts, size, results,
                      overlapped);
}

// 0x82C52038. XSessionSearchEx
uint32_t LiveSearch_vf9_helper_82C52038(uint32_t, int32_t user, uint32_t maxResults, uint32_t users,
                                           uint16_t propertyCount, uint16_t contextCount,
                                           const XUserProperty* properties, const XUserContext* contexts,
                                           uint32_t* size, void* results, XOverlapped* overlapped)
{
    return net::Query(user, maxResults, users, propertyCount, contextCount, properties, contexts, size, results,
                      overlapped);
}

// 0x82C52120. XSessionSearchByID
uint32_t LiveSearch_vf9_helper_82C52120(XnKid id, int32_t user, uint32_t* size, void* results,
                                           XOverlapped* overlapped)
{
    if (user < 0 || user >= 4 || !size)
        return xam::kErrorInvalidParameter;
    constexpr uint32_t kNeeded = net::ResultsSize(1);
    if (!results || *size < kNeeded)
    {
        *size = kNeeded;
        return xam::kErrorInsufficientBuffer;
    }
    net::WriteResults(results, {});
    if (!net::IsOnLive(user))
        return net::Finish(overlapped, net::kErrorNotLoggedOn);
    const auto search = std::make_shared<net::Search>();
    search->byId = true;
    search->session = id;
    search->maxResults = 1;
    search->results = results;
    return net::Begin(search, overlapped);
}
