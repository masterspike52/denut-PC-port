#include "game/live_search.h"

#include <algorithm>
#include <cstring>
#include <iomanip>
#include <sstream>

#include "core/io/io_command.h"
#include "core/memory.h"
#include "core/system_clock.h"
#include "game/live_session.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"

uint32_t g_lastSessionNumber;                                     // 0x82E1AAC8
std::map<std::array<uint8_t, 8>, SessionLookup> g_sessionLookups; // 0x82E2939C

namespace
{
constexpr int32_t kMaxCriteria = 32; // properties, and contexts, a query takes

std::array<uint8_t, 8> SessionKey(const XnKid& id)
{
    std::array<uint8_t, 8> key;
    std::memcpy(key.data(), id.bytes, key.size());
    return key;
}

const XSessionSearchResult& Result(const LiveSearchCall* results, int32_t index)
{
    return results->results->results[index];
}
} // namespace

void* FoundMatch::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void FoundMatch::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826AAE70
FoundMatch::FoundMatch(MultiplayerSession* party, uint64_t now, const XnKid* id, const XnKey* key,
                             const XnAddr* host, const std::string& name, int32_t live, const MatchSlots* slots,
                             int32_t probes)
{
    std::memcpy(sessionId.data(), id->bytes, sessionId.size());
    sessionKey = *key;
    this->host = *host;
    isLive = live;
    foundTime = now;
    matchNumber = party->nextMatchNumber++;
    this->name = name;
    this->party = party;
    this->slots.hasSlots = slots->hasSlots;
    this->slots.publicSlotsTaken = slots->publicSlotsTaken;
    this->slots.privateSlotsTaken = slots->privateSlotsTaken;
    this->slots.publicSlots = slots->publicSlots;
    this->slots.privateSlots = slots->privateSlots;
    if (probes)
        probe = QosProbeManager_FindOrCreatePeerProbe(QosProbeManager_GetInstance(), probes == 2, &this->host, id, &sessionKey);
}

// 0x826AB0A0
// 0x826AB048 is its deleting form.
FoundMatch::~FoundMatch() = default;

// 0x826AA790
void FoundMatch_AddContext(FoundMatch* match, uint32_t context, uint32_t value)
{
    match->contexts.emplace_back(context, value);
}

void* MatchSearch::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void MatchSearch::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826A6E30
MatchSearch::MatchSearch(MultiplayerSession* party, int32_t maxMatches, int32_t kind, int32_t probeMode)
    : party(party), kind(kind), probeKind(probeMode), maxMatches(static_cast<uint32_t>(maxMatches))
{
    searchNumber = ++g_lastSessionNumber;
    references.reserve(10);
    party->allSearches.insert(this);
}

// 0x826A80C8
// 0x826A6FB0 is its deleting form.
MatchSearch::~MatchSearch()
{
    matches.clear();
    for (MatchSearchRef* ref : references)
        ref->search = nullptr;
    references.clear();
    party->allSearches.erase(this);
}

// 0x826C6C60
// 0x826C6C08 is its deleting form.
LiveSearchCall::~LiveSearchCall()
{
    if (state == 1)
    {
        LiveSearchCall::DropResults();
        if (state == 1)
        {
            if (overlapped.state == kIoPending)
                XCancelOverlapped(&overlapped);
            if (results)
            {
                Mem_Free(results);
                results = nullptr;
            }
            state = 0;
            dropsResults = 0;
        }
    }
    if (results)
    {
        Mem_Free(results);
        results = nullptr;
    }
}

void* LiveSearchCall::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void LiveSearchCall::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826C6D00. A look-up's answer goes into g_sessionLookups, unless one is already there.
void LiveSearchCall::Update()
{
    if (state != 1 || overlapped.state == kIoPending)
        return;
    if (XGetOverlappedResult(&overlapped, nullptr, false) != 0)
    {
        XGetOverlappedExtendedError(&overlapped);
        FreeResults();
        state = 0;
        dropsResults = 0;
        return;
    }
    state = 2;
    if (lookupUncached)
    {
        const std::array<uint8_t, 8> key = SessionKey(sessionId);
        if (g_sessionLookups.find(key) == g_sessionLookups.end())
        {
            SessionLookup found;
            if (GetResultCount())
            {
                found.wasFound = 1;
                found.sessionKey = *GetSessionKey(0);
                found.hostAddress = *GetHostAddress(0);
            }
            g_sessionLookups[key] = found;
        }
        sessionId = XnKid{};
        lookupUncached = 0;
    }
    if (dropsResults)
    {
        FreeResults();
        state = 0;
        dropsResults = 0;
    }
    OnResultsReady();
}

// 0x826C72F0
void LiveSearchCall::DropResults()
{
    if (state == 2)
    {
        FreeResults();
        state = 0;
        dropsResults = 0;
    }
    else if (state == 1)
    {
        dropsResults = 1;
    }
}

// 0x826C7350
int32_t LiveSearchCall::GetResultCount() const
{
    return state == 2 ? static_cast<int32_t>(results->resultCount) : 0;
}

// 0x826C7370
const XUserProperty* LiveSearchCall::FindProperty(int32_t index, uint32_t id) const
{
    const XSessionSearchResult& result = Result(this, index);
    for (uint32_t i = 0; i < result.propertyCount; ++i)
    {
        if (result.properties[i].propertyId == id)
            return &result.properties[i];
    }
    return nullptr;
}

// 0x826C73D0
int32_t LiveSearchCall::GetInt32Property(int32_t index, uint32_t id, bool* found) const
{
    const XUserProperty* const property = FindProperty(index, id);
    const bool ok = property && property->propertyValue.type == 1;
    if (found)
        *found = ok;
    return ok ? property->propertyValue.payload.asInt32 : 0;
}

// 0x826C7450
int64_t LiveSearchCall::GetInt64Property(int32_t index, uint32_t id, bool* found) const
{
    const XUserProperty* const property = FindProperty(index, id);
    const bool ok = property && property->propertyValue.type == 2;
    if (found)
        *found = ok;
    return ok ? property->propertyValue.payload.asInt64 : 0;
}

// 0x826C74D0
const char16_t* LiveSearchCall::GetStringProperty(int32_t index, uint32_t id, bool* found) const
{
    const XUserProperty* const property = FindProperty(index, id);
    const bool ok = property && property->propertyValue.type == 4;
    if (found)
        *found = ok;
    return ok ? property->propertyValue.payload.asString.text : nullptr;
}

// 0x826C7550
uint32_t LiveSearchCall::GetContextValue(int32_t index, uint32_t id, bool* found) const
{
    const XSessionSearchResult& result = Result(this, index);
    for (uint32_t i = 0; i < result.contextCount; ++i)
    {
        if (result.contexts[i].contextId == id)
        {
            if (found)
                *found = true;
            return result.contexts[i].contextValue;
        }
    }
    if (found)
        *found = false;
    return 0;
}

// 0x826C75D0
const XSessionSearchResult* LiveSearchCall::GetResult(int32_t index) const
{
    return &Result(this, index);
}

// 0x826C75E8
const XnKey* LiveSearchCall::GetSessionKey(int32_t index) const
{
    return &Result(this, index).sessionInfo.sessionKey;
}

// 0x826C7600
const XnAddr* LiveSearchCall::GetHostAddress(int32_t index) const
{
    return &Result(this, index).sessionInfo.hostAddress;
}

// 0x826C7618
uint32_t LiveSearchCall::GetFilledPrivateSlots(int32_t index) const
{
    return Result(this, index).filledPrivateSlots;
}

// 0x826C7630
uint32_t LiveSearchCall::GetOpenPrivateSlots(int32_t index) const
{
    return Result(this, index).openPrivateSlots;
}

// 0x826C7648
uint32_t LiveSearchCall::GetPrivateSlots(int32_t index) const
{
    return GetOpenPrivateSlots(index) + GetFilledPrivateSlots(index);
}

// 0x826C7698
uint32_t LiveSearchCall::GetFilledPublicSlots(int32_t index) const
{
    return Result(this, index).filledPublicSlots;
}

// 0x826C76B0
uint32_t LiveSearchCall::GetOpenPublicSlots(int32_t index) const
{
    return Result(this, index).openPublicSlots;
}

// 0x826C76C8
uint32_t LiveSearchCall::GetPublicSlots(int32_t index) const
{
    return GetOpenPublicSlots(index) + GetFilledPublicSlots(index);
}

// 0x826C7718
uint32_t LiveSearchCall::GetFilledSlots(int32_t index) const
{
    return GetFilledPublicSlots(index) + GetFilledPrivateSlots(index);
}

// 0x826C7768
uint32_t LiveSearchCall::GetOpenSlots(int32_t index) const
{
    return GetOpenPublicSlots(index) + GetOpenPrivateSlots(index);
}

// 0x826C77B8
uint32_t LiveSearchCall::GetTotalSlots(int32_t index) const
{
    return GetOpenSlots(index) + GetFilledSlots(index);
}

// 0x826C7808
void LiveSearchCall::AllocateResults(uint32_t size)
{
    results = static_cast<XSessionSearchResultHeader*>(Mem_Alloc(size));
}

// 0x826C7840
void LiveSearchCall::FreeResults()
{
    if (results)
    {
        Mem_Free(results);
        results = nullptr;
    }
}

// 0x826C6EC0. The Xbox's cached answer is 100 bytes: the header, then the one result with no slots, properties or
// contexts; a miss is the bare header.
void LiveSearchCall_StartLookup(LiveSearchCall* results, int32_t user, const XnKid* id)
{
    if (results->state != 0)
        return;
    const auto cached = g_sessionLookups.find(SessionKey(*id));
    if (cached == g_sessionLookups.end())
    {
        uint32_t size = 0;
        XSessionSearchByID(*id, user, &size, nullptr, nullptr);
        results->AllocateResults(size);
        if (!results->results)
            return;
        results->overlapped = XOverlapped{};
        if (XSessionSearchByID(*id, user, &size, results->results, &results->overlapped) != kIoPending)
        {
            results->FreeResults();
            return;
        }
        results->lookupUncached = 1;
        results->sessionId = *id;
        results->state = 1;
        results->isQuery = 0;
        return;
    }
    if (cached->second.wasFound)
    {
        results->AllocateResults(sizeof(XSessionSearchResultHeader) + sizeof(XSessionSearchResult));
        XSessionSearchResultHeader* const header = results->results;
        header->resultCount = 1;
        header->results = reinterpret_cast<XSessionSearchResult*>(header + 1);
        XSessionSearchResult& result = *header->results;
        result.sessionInfo.sessionId = *id;
        result.sessionInfo.hostAddress = cached->second.hostAddress;
        result.sessionInfo.sessionKey = cached->second.sessionKey;
        result.openPublicSlots = 0;
        result.openPrivateSlots = 0;
        result.filledPublicSlots = 0;
        result.filledPrivateSlots = 0;
        result.propertyCount = 0;
        result.contextCount = 0;
        result.properties = nullptr;
        result.contexts = nullptr;
    }
    else
    {
        results->AllocateResults(sizeof(XSessionSearchResultHeader));
        results->results->resultCount = 0;
        results->results->results = nullptr;
    }
    results->state = 2;
    results->OnResultsReady();
}

// 0x826C7158
void LiveSearchCall_StartQuery(LiveSearchCall* results, uint32_t procedure, int32_t user, uint32_t maxResults,
                                      uint32_t users)
{
    users = std::min(users, 4u);
    if (results->state != 0)
        return;
    uint32_t size = 0;
    if (users)
        XSessionSearchEx(procedure, user, maxResults, users, 0, 0, nullptr, nullptr, &size, nullptr,
                                          nullptr);
    else
        XSessionSearch(procedure, user, maxResults, 0, 0, nullptr, nullptr, &size, nullptr,
                                          nullptr);
    results->AllocateResults(size);
    if (!results->results)
        return;
    results->overlapped = XOverlapped{};
    const auto properties = static_cast<uint16_t>(results->propertyCount);
    const auto contexts = static_cast<uint16_t>(results->contextCount);
    const uint32_t started =
        users ? XSessionSearchEx(procedure, user, maxResults, users, properties, contexts,
                                                  results->properties, results->contexts, &size, results->results,
                                                  &results->overlapped)
              : XSessionSearch(procedure, user, maxResults, properties, contexts, results->properties,
                                                  results->contexts, &size, results->results, &results->overlapped);
    if (started != kIoPending)
    {
        results->FreeResults();
        return;
    }
    results->lookupUncached = 0;
    results->state = 1;
    results->isQuery = 1;
}

// 0x826A6D58
LiveSearch::LiveSearch(MultiplayerSession* party, int32_t user, const XnKid* id)
    : MatchSearch(party, 1, 2, 0), sessionId(*id), userIndex(user), procedureIndex(0), partySize(0), search(new LiveSearchCall)
{
}

LiveSearch::LiveSearch(MultiplayerSession* party, int32_t user, uint32_t procedure, uint32_t users)
    : MatchSearch(party, 8, 1, 2), userIndex(user), procedureIndex(procedure), partySize(users), search(new LiveSearchCall)
{
}

// 0x826A8048
// 0x826A6D00 is its deleting form.
LiveSearch::~LiveSearch()
{
    if (search)
    {
        search->DropResults();
        delete search;
        search = nullptr;
    }
}

// 0x826A7C20
bool LiveSearch::AddContextCriterion(const std::string& context, const std::string& value)
{
    if (kind != 1 || searchState != 0)
        return false;
    LiveContext* const found = SlaveNetParty_FindLiveContextByName(party, context);
    const uint32_t id = LiveSearch_FindValueByName(found, value)->id;
    LiveSearchCall* const results = search;
    if (results->contextCount >= kMaxCriteria)
        return false;
    results->contexts[results->contextCount] = {found->id, id};
    ++results->contextCount;
    return true;
}

// 0x826A7A28
bool LiveSearch::AddInt32Property(uint32_t id, int32_t value)
{
    if (kind != 1 || searchState != 0)
        return false;
    LiveSearchCall* const results = search;
    if (results->propertyCount >= kMaxCriteria)
        return false;
    XUserProperty& property = results->properties[results->propertyCount++];
    property.propertyId = id;
    property.propertyValue.type = 1;
    property.propertyValue.payload.asInt32 = value;
    return true;
}

// 0x826A7AD0
bool LiveSearch::AddInt64Property(uint32_t id, int64_t value)
{
    if (kind != 1 || searchState != 0)
        return false;
    LiveSearchCall* const results = search;
    if (results->propertyCount >= kMaxCriteria)
        return false;
    XUserProperty& property = results->properties[results->propertyCount++];
    property.propertyId = id;
    property.propertyValue.type = 2;
    property.propertyValue.payload.asInt64 = value;
    return true;
}

// 0x826A7B78
bool LiveSearch::AddDoubleProperty(uint32_t id, double value)
{
    if (kind != 1 || searchState != 0)
        return false;
    LiveSearchCall* const results = search;
    if (results->propertyCount >= kMaxCriteria)
        return false;
    XUserProperty& property = results->properties[results->propertyCount++];
    property.propertyId = id;
    property.propertyValue.type = 3;
    property.propertyValue.payload.asDouble = value;
    return true;
}

// 0x826A83B8
std::string LiveSearch::FormatHtml() const
{
    std::ostringstream out;
    out << "<table bgcolor='CCCCCC' font='sans-serif' class='textblack' border=1 nowrap=true width = 100%><tr><td>"
           "SessionId</td><td>"
        << Bytes8_ToHexString(&sessionId) << "</td></tr><tr><td>User Index</td><td>" << static_cast<uint32_t>(userIndex)
        << "</td></tr><tr><td>Procedure Index</td><td>" << procedureIndex << "</td></tr><tr><td>Num People In Party</td><td>"
        << partySize << "</td></tr><tr><td>XOSearch</td><td>" << (search ? "(exists)" : "(null)") << "</td></tr></table>";
    return out.str();
}

// 0x826A74B0. Each result becomes a Live match with the party's contexts the result has.
void LiveSearch::Update(uint64_t now)
{
    search->Update();
    if (search->state == 1)
        return;
    if (search->state != 2)
    {
        search->DropResults();
        delete search;
        search = nullptr;
        searchState = 3;
        return;
    }
    for (int32_t i = 0; i < search->GetResultCount(); ++i)
    {
        const XSessionSearchResult* const result = search->GetResult(i);
        const XnKey* const key = search->GetSessionKey(i);
        const XnAddr* const host = search->GetHostAddress(i);
        MatchSlots slots;
        if (search->isQuery)
        {
            const uint32_t openPublic = search->GetOpenPublicSlots(i);
            const uint32_t takenPublic = search->GetFilledPublicSlots(i);
            const uint32_t openPrivate = search->GetOpenPrivateSlots(i);
            const uint32_t takenPrivate = search->GetFilledPrivateSlots(i);
            slots.publicSlotsTaken = takenPublic;
            slots.privateSlotsTaken = takenPrivate;
            slots.publicSlots = takenPublic + openPublic;
            slots.privateSlots = takenPrivate + openPrivate;
            slots.hasSlots = slots.publicSlots + slots.privateSlots != 0 && slots.publicSlots >= takenPublic && slots.privateSlots >= takenPrivate;
        }
        std::shared_ptr<FoundMatch> match(
            new FoundMatch(party, now, &result->sessionInfo.sessionId, key, host, std::string(), 1, &slots, probeKind));
        for (LiveContext& context : party->liveContexts)
        {
            bool found = false;
            const uint32_t value = search->GetContextValue(i, context.id, &found);
            if (found)
                FoundMatch_AddContext(match.get(), context.id,
                                                     LiveSearch_FindValueById(&context, value)->id);
        }
        matches.push_back(match);
    }
    search->DropResults();
    delete search;
    search = nullptr;
    searchState = 2;
}

// 0x826A7CD0
bool LiveSearch::Start()
{
    if (search && search->state == 0 && vf1())
    {
        if (kind == 1)
        {
            LiveSearchCall_StartQuery(search, procedureIndex, userIndex, maxMatches, partySize);
            searchState = 1;
            return true;
        }
        if (kind == 2)
        {
            LiveSearchCall_StartLookup(search, userIndex, &sessionId);
            searchState = 1;
            return true;
        }
    }
    searchState = 3;
    return false;
}

// 0x826A7908. The search's match at the host's addresses, or none.
static std::shared_ptr<FoundMatch> MatchSearch_FindMatchByHost(const MatchSearch* search,
                                                                                    const XnAddr* host)
{
    for (const std::shared_ptr<FoundMatch>& match : search->matches)
        if (std::memcmp(&match->host, host, sizeof(XnAddr)) == 0)
            return match;
    return nullptr;
}

// 0x826A7008
void MatchSearch_TakeSyslinkAnswer(MatchSearch* search, const XnKid* id, const XnKey* key,
                                                   const XnAddr* host, const char* name,
                                                   const std::map<uint32_t, uint32_t>* contexts,
                                                   const MatchSlots* slots)
{
    std::shared_ptr<FoundMatch> match = MatchSearch_FindMatchByHost(search, host);
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (!match)
    {
        match.reset(new FoundMatch(search->party, now, id, key, host, name, 0, slots, search->probeKind));
        for (const auto& [context, value] : *contexts)
            FoundMatch_AddContext(match.get(), context, value);
        search->matches.push_back(match);
        return;
    }

    std::memcpy(match->sessionId.data(), id->bytes, match->sessionId.size());
    match->sessionKey = *key;
    match->host = *host;
    if (*name)
        match->name = name;
    match->foundTime = now;
    match->isLive = 0;
    if (slots->hasSlots)
    {
        match->slots.hasSlots = slots->hasSlots;
        match->slots.publicSlotsTaken = slots->publicSlotsTaken;
        match->slots.privateSlotsTaken = slots->privateSlotsTaken;
        match->slots.publicSlots = slots->publicSlots;
        match->slots.privateSlots = slots->privateSlots;
    }
}

// 0x826A6808. A Live party gets a query that may return 8 matches, each probed 8 times.
MatchSearchRef* MatchSearchRef_InitLiveSearch(MatchSearchRef* out, MultiplayerSession* party, int32_t user, uint32_t procedure,
                                        uint32_t users)
{
    out->search = nullptr;
    MatchSearch* const search = party->mode == 2 ? new LiveSearch(party, user, procedure, users) : nullptr;
    MatchSearchRef_Set(out, search);
    return out;
}

// 0x826A7F70. The session's next match, or none.
std::shared_ptr<FoundMatch> MatchSearch_GetFirstMatch(const MatchSearch* session)
{
    if (session->matches.empty())
        return nullptr;
    return session->matches[0];
}

// 0x826C4838
std::string Bytes8_ToHexString(const void* bytes)
{
    const auto* const data = static_cast<const uint8_t*>(bytes);
    std::ostringstream out;
    out << "0x";
    for (uint32_t i = 0; i < 8; ++i)
        out << std::setw(2) << std::setfill('0') << std::hex << static_cast<long>(data[i]);
    return out.str();
}

// 0x826C4920
std::string Bytes16_ToHexString(const void* bytes)
{
    const auto* const data = static_cast<const uint8_t*>(bytes);
    std::ostringstream out;
    out << "0x";
    for (uint32_t i = 0; i < 16; ++i)
        out << std::setw(2) << std::setfill('0') << std::hex << static_cast<long>(data[i]);
    return out.str();
}

void* LiveQosProbe::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void LiveQosProbe::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826AC408
LiveQosProbe::LiveQosProbe(int32_t probes, const XnAddr* host, const XnKid* id, const XnKey* key)
    : hostAddress(*host), sessionId(*id), sessionKey(*key), probeCount(probes)
{
    createdTime = SystemClock_GetInstance()->GetMilliseconds();
    lookupAddress = &hostAddress;
    lookupSessionId = &sessionId;
    lookupSessionKey = &sessionKey;
}

// 0x826AC2E8
LiveQosProbe::LiveQosProbe() : isService(1), serviceCount(1), probeCount(0), qosInfo{}
{
    createdTime = SystemClock_GetInstance()->GetMilliseconds();
}

// 0x826AC528
// 0x826AC3B0 is its deleting form.
LiveQosProbe::~LiveQosProbe()
{
    if (qosResults)
    {
        XNetQosRelease(qosResults);
        qosResults = nullptr;
    }
}

// 0x826AC580
void LiveQosProbe_StartQosLookup(LiveQosProbe* probe)
{
    const int32_t failed = probe->isService
                               ? XNetQosServiceLookup(0, nullptr, &probe->qosResults)
                               : XNetQosLookup(1, &probe->lookupAddress, &probe->lookupSessionId, &probe->lookupSessionKey, 0, nullptr, nullptr,
                                               static_cast<uint32_t>(probe->probeCount), 0, 0, nullptr, &probe->qosResults);
    if (!failed)
    {
        probe->state = 2;
        return;
    }
    if (probe->qosResults)
    {
        XNetQosRelease(probe->qosResults);
        probe->qosResults = nullptr;
    }
    probe->state = 5;
}

// 0x826AC658. The host's 8 bytes of data hold its slots; a result of 9 or 10 probes sent, 8 answered and a median
// under 20 ms counts as 8 sent.
void LiveQosProbe_UpdateQosResult(LiveQosProbe* probe)
{
    if (probe->state < 2 || probe->state > 3)
        return;
    const XnQosInfo& info = probe->qosResults->infos[0];
    const bool contacted = (info.flags & 2) != 0;
    if (contacted && probe->state == 2)
        probe->state = 3;
    if (!(info.flags & 1))
        return;
    probe->state = 4;
    if (!contacted)
        probe->result = 2;
    else if (info.flags & 4)
        probe->result = 3;
    else
    {
        bool read = false;
        if ((info.flags & 8) && info.dataSize == 8)
        {
            const uint8_t* const data = info.hostData;
            probe->constantFlags = data[0];
            probe->variableFlags = data[1];
            probe->slots.publicSlotsTaken = data[4];
            probe->slots.privateSlotsTaken = data[5];
            probe->slots.publicSlots = data[6];
            probe->slots.privateSlots = data[7];
            MatchSlots& slots = probe->slots;
            slots.hasSlots = slots.publicSlots + slots.privateSlots != 0 && slots.publicSlots >= slots.publicSlotsTaken && slots.privateSlots >= slots.privateSlotsTaken;
            probe->protocolVersion = static_cast<int16_t>(data[2] << 8 | data[3]);
            probe->hasHostData = 1;
            read = true;
        }
        if (read || probe->isService)
        {
            probe->result = 1;
            probe->qosInfo = info;
            probe->qosInfo.hostData = nullptr;
            probe->qosInfo.dataSize = 0;
            if (probe->qosInfo.medianRoundTripMs < 20 && (probe->qosInfo.probesSent == 9 || probe->qosInfo.probesSent == 10) &&
                probe->qosInfo.probesAnswered == 8)
                probe->qosInfo.probesSent = 8;
        }
        else
            probe->result = 2;
    }
    if (probe->qosResults)
    {
        XNetQosRelease(probe->qosResults);
        probe->qosResults = nullptr;
    }
}

// 0x821BEC30
void QosProbeManager_UpdateProbes(QosProbeManager* probes)
{
    auto& list = probes->probes;
    for (auto it = list.begin(); it != list.end();)
    {
        LiveQosProbe* const probe = it->get();
        bool drop = it->use_count() == 1;
        if (drop && probe->isService)
            drop = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() - probe->createdTime) >= 600000;
        if (drop)
        {
            it = list.erase(it);
            continue;
        }
        if (probe->state <= 1)
            LiveQosProbe_StartQosLookup(probe);
        LiveQosProbe_UpdateQosResult(probe);
        ++it;
    }
}

// 0x826A4438
std::string MatchSlots_ToString(const MatchSlots* slots)
{
    std::ostringstream text;
    if (slots->hasSlots)
        text << "[PS: valid, Pub: " << static_cast<unsigned long>(slots->publicSlotsTaken) << "/"
             << static_cast<unsigned long>(slots->publicSlots) << ", Priv: " << static_cast<unsigned long>(slots->privateSlotsTaken)
             << "/" << static_cast<unsigned long>(slots->privateSlots) << "]";
    else
        text << "[PS: invalid]";
    return text.str();
}

// 0x826A45E0
bool MatchSlots_Differ(const MatchSlots* a, const MatchSlots* b)
{
    return a->hasSlots != b->hasSlots || a->publicSlotsTaken != b->publicSlotsTaken || a->privateSlotsTaken != b->privateSlotsTaken || a->publicSlots != b->publicSlots ||
           a->privateSlots != b->privateSlots;
}

namespace
{
constexpr uint32_t kQosListenEnable = 1;  // XNET_QOS_LISTEN_ENABLE
constexpr uint32_t kQosListenSetData = 4; // XNET_QOS_LISTEN_SET_DATA
constexpr uint32_t kQosListenRelease = 0x10; // XNET_QOS_LISTEN_RELEASE

void ClearListen(QosListen* listen)
{
    listen->slots.hasSlots = 0;
    listen->slots.publicSlotsTaken = 0;
    listen->slots.privateSlotsTaken = 0;
    listen->slots.publicSlots = 0;
    listen->slots.privateSlots = 0;
}

void ReleaseListen(QosListen* listen)
{
    XNetQosListen(&listen->sessionId, nullptr, 0, 0, kQosListenRelease);
    listen->isListening = 0;
    ClearListen(listen);
}
} // namespace

// 0x826ACEF0. The data: the session's two bytes, the protocol version high byte first, then the four slot counts.
bool QosListen_Update(QosListen* listen)
{
    MultiplayerSession* const party = listen->party;
    const MatchSlots* const slots = &party->slots;
    LiveSession* const session = party->session;
    const XnKid* const id = &session->sessionInfo.sessionId;
    const uint8_t first = session->constantFlags;
    const uint8_t second = session->variableFlags;
    if (listen->isListening && std::memcmp(listen->sessionId.bytes, id->bytes, sizeof(XnKid)) != 0)
        ReleaseListen(listen);
    if (!listen->isListening)
    {
        const int32_t result = XNetQosListen(id, nullptr, 0, 0, kQosListenEnable);
        listen->sessionId = *id;
        listen->constantFlags = 0;
        listen->variableFlags = 0;
        ClearListen(listen);
        listen->isListening = result == 0;
    }
    if (!listen->isListening)
        return false;
    if (listen->constantFlags == first && listen->variableFlags == second && !MatchSlots_Differ(&listen->slots, slots))
        return false;
    const uint16_t version = static_cast<uint16_t>(g_currentNetworkSettings->protocolVersion);
    const uint8_t data[8] = {first,
                             second,
                             static_cast<uint8_t>(version >> 8),
                             static_cast<uint8_t>(version),
                             static_cast<uint8_t>(slots->publicSlotsTaken),
                             static_cast<uint8_t>(slots->privateSlotsTaken),
                             static_cast<uint8_t>(slots->publicSlots),
                             static_cast<uint8_t>(slots->privateSlots)};
    XNetQosListen(&listen->sessionId, data, sizeof(data), 0, kQosListenSetData);
    listen->constantFlags = first;
    listen->variableFlags = second;
    listen->slots.hasSlots = slots->hasSlots;
    listen->slots.publicSlotsTaken = slots->publicSlotsTaken;
    listen->slots.privateSlotsTaken = slots->privateSlotsTaken;
    listen->slots.publicSlots = slots->publicSlots;
    listen->slots.privateSlots = slots->privateSlots;
    return false;
}

// 0x82258F80
void QosProbeManager_UpdateListen(QosProbeManager* probes, MultiplayerSession* party)
{
    constexpr int32_t kConnected = 5;
    constexpr int32_t kSystemLink = 1;
    constexpr int32_t kLive = 2;
    const bool host = party->localMachine && party->localMachine->isHost;
    const bool listen = party->state == kConnected && host && (party->mode == kLive || party->mode == kSystemLink) &&
                        party->usesPeerNetwork;
    auto& listens = probes->listens;
    auto it = listens.begin();
    while (it != listens.end() && (*it)->party->partyId != party->partyId)
        ++it;
    if (it == listens.end())
    {
        if (!listen)
            return;
        auto* const entry = new QosListen;
        entry->party = party;
        QosListen_Update(entry);
        listens.push_back(entry);
        return;
    }
    QosListen* const entry = *it;
    if (listen && !QosListen_Update(entry))
        return;
    listens.erase(it);
    if (entry->isListening)
        ReleaseListen(entry);
    delete entry;
}

// 0x826ACE80
// 0x826ACE28 is its deleting form.
QosProbeManager::~QosProbeManager() = default;

// 0x82252B38. Made on first use, as the Xbox's guard does.
QosProbeManager* QosProbeManager_GetInstance()
{
    static QosProbeManager probes;
    return &probes;
}
// 0x82D01658 destroys it at exit: the static's destructor here.

// 0x826AC8A8
std::shared_ptr<LiveQosProbe> QosProbeManager_FindOrCreatePeerProbe(QosProbeManager* probes, bool eight,
                                                                   const XnAddr* host, const XnKid* id,
                                                                   const XnKey* key)
{
    for (const std::shared_ptr<LiveQosProbe>& probe : probes->probes)
    {
        if (!probe->isService && std::memcmp(&probe->hostAddress, host, sizeof(XnAddr)) == 0 &&
            std::memcmp(&probe->sessionId, id, sizeof(XnKid)) == 0)
            return probe;
    }
    std::shared_ptr<LiveQosProbe> probe(new LiveQosProbe(eight ? 8 : 1, host, id, key));
    probes->probes.push_back(probe);
    return probe;
}

// 0x826ACB70
std::shared_ptr<LiveQosProbe> QosProbeManager_FindOrCreateServiceProbe(QosProbeManager* probes)
{
    for (const std::shared_ptr<LiveQosProbe>& probe : probes->probes)
    {
        if (probe->isService)
            return probe;
    }
    std::shared_ptr<LiveQosProbe> probe(new LiveQosProbe);
    probes->probes.push_back(probe);
    return probe;
}

void* InviteSendCall::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void InviteSendCall::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826AB720. A XUID invited in the last 5 seconds, or one the user's invite is still going to, isn't sent again.
void MultiplayerSession_SendInvite(MultiplayerSession* party, int32_t user, const uint64_t* xuid, const std::u16string& text)
{
    for (const InviteSendCall* invite : party->pendingInvites)
    {
        if (invite->xuid == *xuid && invite->userIndex == user)
            return;
    }
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (party->inviteTimes.find(*xuid) != party->inviteTimes.end())
        return;
    party->inviteTimes[*xuid] = now;
    if (party->pendingInvites.size() <= 4)
        party->pendingInvites.push_back(new InviteSendCall(party, user, xuid, text));
}

// 0x826AB958
InviteSendCall::InviteSendCall(MultiplayerSession* party, int32_t user, const uint64_t* xuid, const std::u16string& text)
    : party(party), xuid(*xuid), text(text), userIndex(user)
{
    const uint32_t result = XInviteSend(userIndex, 1, &this->xuid, text.c_str(), &overlapped);
    if (result == kIoPending)
    {
        isRunning = 1;
        return;
    }
    if (result != 0)
        XGetOverlappedExtendedError(&overlapped);
    isRunning = 0;
}

// 0x826ABA98
// 0x826ABA40 is its deleting form.
InviteSendCall::~InviteSendCall() = default;

// 0x826AC848. 1 at a median round trip of 60 ms or less, down to 0 at 800 ms.
float LiveQosProbe_CalcPingQuality(const LiveQosProbe* probe)
{
    const float quality = (static_cast<float>(probe->qosInfo.medianRoundTripMs) - 800.0f) * -0.0013513514f;
    if (quality > 1.0f)
        return 1.0f;
    return quality >= 0.0f ? quality : 0.0f;
}

// 0x826AACE8. Once the match's probe is done, takes its result in, with the host's slots and version from its data.
void FoundMatch_TakeProbeResult(FoundMatch* match)
{
    constexpr int32_t kContacted = 3;
    constexpr int32_t kAnswered = 1;
    if (match->isProbed)
        return;
    LiveQosProbe* const probe = match->probe.get();
    if (!probe)
    {
        match->isWorthTrying = 0;
        match->hasConnected = 0;
        match->isProbed = 1;
        match->pingQuality = 0.0f;
        return;
    }
    const int32_t state = probe->state;
    if (state == 4 || state == 5)
    {
        match->isProbed = 1;
        if (probe->result != kAnswered)
        {
            match->isWorthTrying = 0;
            return;
        }
        match->isWorthTrying = 1;
        match->hasConnected = 1;
        match->pingQuality = LiveQosProbe_CalcPingQuality(probe);
        // The Xbox leaves the version uninitialised without the host's data; -1 stands for none here.
        const bool hasData = probe->hasHostData == 1;
        match->constantFlags = hasData ? probe->constantFlags : 0;
        match->variableFlags = hasData ? probe->variableFlags : 0;
        match->slots.hasSlots = hasData ? probe->slots.hasSlots : 0;
        match->slots.publicSlotsTaken = hasData ? probe->slots.publicSlotsTaken : 0;
        match->slots.privateSlotsTaken = hasData ? probe->slots.privateSlotsTaken : 0;
        match->slots.publicSlots = hasData ? probe->slots.publicSlots : 0;
        match->slots.privateSlots = hasData ? probe->slots.privateSlots : 0;
        match->protocolVersion = hasData ? probe->protocolVersion : -1;
        match->isProbeAnswered = 1;
    }
    else if (state == kContacted && !match->hasConnected)
    {
        match->hasConnected = 1;
    }
}

// 0x826A72D8. Drops the matches whose probes ran past MATCH_RESULT_LIVE or MATCH_RESULT_SYSLINK; true once nothing
// refers to the session, for the caller to delete it.
bool MatchSearch_Update(MatchSearch* session, uint64_t now)
{
    constexpr int32_t kMatchResultSystemLink = 6;
    constexpr int32_t kMatchResultLive = 7;
    if (session->references.empty())
        return true;
    if (session->searchState == 1)
        session->Update(now);
    for (auto it = session->matches.begin(); it != session->matches.end();)
    {
        FoundMatch* const match = it->get();
        FoundMatch_TakeProbeResult(match);
        const int32_t kind = match->isLive == 1 ? kMatchResultLive : kMatchResultSystemLink;
        const auto timeout = static_cast<uint64_t>(PartyTimeout_GetSeconds(kind) * 1000.0f);
        if (now - match->foundTime >= timeout)
            it = session->matches.erase(it);
        else
            ++it;
    }
    return false;
}

// 0x8224C098
void MultiplayerSession_UpdateSearches(MultiplayerSession* party)
{
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    for (auto it = party->allSearches.begin(); it != party->allSearches.end();)
    {
        MatchSearch* const session = *it;
        ++it;
        if (MatchSearch_Update(session, now))
            delete session;
    }
}
