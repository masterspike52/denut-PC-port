#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "game/achievements.h"
#include "game/multiplayer.h"
#include "game/network.h"
#include "game/replay_download.h"

// Takes a system link host's answer into the search: updates the host's match, or adds one with the contexts.
void SysLinkFindResponseMsg_c_vf27_helper_826A7008(MatchSearch* search, const XnKid* id, const XnKey* key,
                                                   const XnAddr* host, const char* name,
                                                   const std::map<uint32_t, uint32_t>* contexts,
                                                   const MatchSlots* slots); // 0x826A7008

// XUSER_CONTEXT, 8 bytes: a context id and its value.
struct XUserContext
{
    uint32_t contextId;    // 0x00, the context id
    uint32_t contextValue; // 0x04, the value
};

// XSESSION_SEARCHRESULT, 92 bytes on the Xbox.
struct XSessionSearchResult
{
    XSessionInfo sessionInfo;    // 0x00, the session
    uint32_t openPublicSlots;    // 0x3C, the public slots open
    uint32_t openPrivateSlots;   // 0x40, the private slots open
    uint32_t filledPublicSlots;  // 0x44, the public slots taken
    uint32_t filledPrivateSlots; // 0x48, the private slots taken
    uint32_t propertyCount;      // 0x4C, the property count
    uint32_t contextCount;       // 0x50, the context count
    XUserProperty* properties;   // 0x54
    XUserContext* contexts;      // 0x58
};

// XSESSION_SEARCHRESULT_HEADER, 8 bytes on the Xbox; the results follow it in the same buffer.
struct XSessionSearchResultHeader
{
    uint32_t resultCount;          // 0x00, the result count
    XSessionSearchResult* results; // 0x04
};

// A Live search's call, vtable 0x82166DA0, 1096 bytes on the Xbox: the query's properties and contexts, then the
// XSessionSearch results buffer.
class LiveSearchCall
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    LiveSearchCall() = default;
    virtual ~LiveSearchCall(); // 0x826C6C08, the deleting destructor; the body is 0x826C6C60
    virtual void vf1();        // 0x826C6D00, polls the running call
    virtual void vf2();        // 0x826C72F0, drops the results, or has them dropped once the call ends
    virtual int32_t vf3() const; // 0x826C7350, the results; 0 until they're in
    virtual const XUserProperty* vf4(int32_t index, uint32_t id) const; // 0x826C7370, null for none
    virtual int32_t vf5(int32_t index, uint32_t id, bool* found) const; // 0x826C73D0, an int32 property
    virtual int64_t vf6(int32_t index, uint32_t id, bool* found) const; // 0x826C7450, an int64 property
    virtual const char16_t* vf7(int32_t index, uint32_t id, bool* found) const; // 0x826C74D0, a string property
    virtual uint32_t vf8(int32_t index, uint32_t id, bool* found) const; // 0x826C7550, a context's value
    virtual const XSessionSearchResult* vf9(int32_t index) const; // 0x826C75D0
    virtual const XnKey* vf10(int32_t index) const;  // 0x826C75E8
    virtual const XnAddr* vf11(int32_t index) const; // 0x826C7600
    virtual uint32_t vf12(int32_t index) const; // 0x826C7618, the private slots taken
    virtual uint32_t vf13(int32_t index) const; // 0x826C7630, the private slots open
    virtual uint32_t vf14(int32_t index) const; // 0x826C7648, the private slots
    virtual uint32_t vf15(int32_t index) const; // 0x826C7698, the public slots taken
    virtual uint32_t vf16(int32_t index) const; // 0x826C76B0, the public slots open
    virtual uint32_t vf17(int32_t index) const; // 0x826C76C8, the public slots
    virtual uint32_t vf18(int32_t index) const; // 0x826C7718, the slots taken
    virtual uint32_t vf19(int32_t index) const; // 0x826C7768, the slots open
    virtual uint32_t vf20(int32_t index) const; // 0x826C77B8, all the slots
    virtual void vf21(uint32_t size); // 0x826C7808, allocates the results
    virtual void vf22();              // 0x826C7840, frees them
    virtual void vf23() {}            // 0x824E3AD0, told once the results are in

    uint8_t unk04[4];
    int32_t state = 0;   // 0x08, 0 idle, 1 running, 2 done
    uint8_t isQuery = 0; // 0x0C, set for a query, clear for a look-up
    XSessionSearchResultHeader* results = nullptr; // 0x10, the results
    XOverlapped overlapped{};    // 0x14
    XUserProperty properties[32]{}; // 0x30, the query's properties
    int32_t propertyCount = 0;     // 0x330, how many
    XUserContext contexts[32]{}; // 0x334, its contexts
    int32_t contextCount = 0;   // 0x434, how many
    uint8_t lookupUncached = 0; // 0x438, set while a look-up runs whose result g_sessionLookups doesn't have yet
    XnKid sessionId{};          // 0x439, the session it looks up
    uint8_t dropsResults = 0;   // 0x441, set to drop the results once the call ends
};

// A look-up of a session id: on a hit, the host and key; 53 bytes on the Xbox.
struct SessionLookup // 0x82E2939C
{
    uint8_t wasFound = 0; // 0x00, set when the session was found
    XnAddr hostAddress{}; // 0x01
    XnKey sessionKey{};   // 0x25
};
// What each session id looked up gave, so it's asked only once.
extern std::map<std::array<uint8_t, 8>, SessionLookup> g_sessionLookups;

// Starts the look-up, or answers it at once from g_sessionLookups.
void LiveSearch_vf9_helper(LiveSearchCall* results, int32_t user, const XnKid* id); // 0x826C6EC0
// Starts the query, through XSessionSearchEx for up to 4 users.
void LiveSearch_vf9_helper_826C7158(LiveSearchCall* results, uint32_t procedure, int32_t user, uint32_t maxResults,
                                      uint32_t users); // 0x826C7158

// A Live search, vtable 0x821656F4: a matchmaking query (kind 1) or a look-up of one session (kind 2).
class LiveSearch : public MatchSearch
{
public:
    LiveSearch(MultiplayerSession* party, int32_t user, const XnKid* id); // 0x826A6D58, a look-up
    // A query, as UsesStr_Ranked_helper makes it.
    LiveSearch(MultiplayerSession* party, int32_t user, uint32_t procedure, uint32_t users);
    ~LiveSearch() override; // 0x826A6D00, the deleting destructor; the body is 0x826A8048
    bool vf1() override { return true; }  // 0x826B9BD0
    bool vf2() override { return false; } // 0x826B9BC8
    bool vf3(const std::string& context, const std::string& value) override; // 0x826A7C20
    bool vf4(uint32_t id, int32_t value) override; // 0x826A7A28
    bool vf5(uint32_t id, int64_t value) override; // 0x826A7AD0
    bool vf6(uint32_t id, double value) override;  // 0x826A7B78
    std::string vf7() const override;              // 0x826A83B8
    void vf8(uint64_t now) override;               // 0x826A74B0
    bool vf9() override;                           // 0x826A7CD0

    XnKid sessionId{};       // 0x4C, "SessionId", the session looked up
    int32_t userIndex;       // 0x54, "User Index"
    uint32_t procedureIndex; // 0x58, "Procedure Index"
    uint32_t partySize;      // 0x5C, "Num People In Party"
    LiveSearchCall* search; // 0x60, "XOSearch", the call; gone once the search ends
};

// Points out at a new query for the party, or at none outside Live.
MatchSearchRef* UsesStr_Ranked_helper(MatchSearchRef* out, MultiplayerSession* party, int32_t user, uint32_t procedure,
                                        uint32_t users); // 0x826A6808
std::shared_ptr<FoundMatch> UsesStr_playertwoareyousureguest_helper_826A7F70(const MatchSearch* session); // 0x826A7F70
std::string Bytes8_ToHexString(const void* bytes); // 0x826C4838, "0x" and the 8 bytes in hex
std::string Bytes16_ToHexString(const void* bytes); // 0x826C4920, likewise for 16

// A QoS probe, vtable 0x821657F4, 168 bytes on the Xbox: of a session's host (isService clear) or of the service.
class LiveQosProbe
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    LiveQosProbe(int32_t probes, const XnAddr* host, const XnKid* id, const XnKey* key); // 0x826AC408
    LiveQosProbe(); // 0x826AC2E8, the service's
    virtual ~LiveQosProbe(); // 0x826AC3B0, the deleting destructor; the body is 0x826AC528

    uint8_t unk04[4];
    uint8_t isService = 0; // 0x08, set for the service's
    XnAddr hostAddress{};  // 0x09, the host
    XnKid sessionId{};     // 0x2D, its session
    XnKey sessionKey{};    // 0x35, and key
    XnAddr* lookupAddress = nullptr;   // 0x48, what XNetQosLookup is handed: hostAddress, sessionId and sessionKey
    XnKid* lookupSessionId = nullptr;  // 0x4C
    XnKey* lookupSessionKey = nullptr; // 0x50
    uint32_t serviceCount = 0;         // 0x54, 1 for the service's
    uint8_t hasHostData = 0;           // 0x58
    uint8_t constantFlags = 0;         // 0x59
    uint8_t variableFlags = 0;         // 0x5A
    MatchSlots slots;                  // 0x5C, the host's slots, from its data
    int16_t protocolVersion = -1;      // 0x74, from bytes 2 and 3 of its data
    int32_t state = 1;                 // 0x78, 1 to look up, 2 sent, 3 contacted, 4 complete, 5 the lookup failed
    int32_t result = 0;                // 0x7C, once complete: 1 answered, 2 not, 3 disabled
    XnQos* qosResults = nullptr;       // 0x80, the results, released with XNetQosRelease
    int32_t probeCount;                // 0x84, the probes to send
    uint64_t createdTime;              // 0x88, SystemClock milliseconds when it was made
    XnQosInfo qosInfo;                 // 0x90, a copy of the answered result, without its data
};
void LiveQosProbe_StartQosLookup(LiveQosProbe* probe);  // 0x826AC580
void LiveQosProbe_UpdateQosResult(LiveQosProbe* probe); // 0x826AC658
float LiveQosProbe_CalcPingQuality(const LiveQosProbe* probe); // 0x826AC848, from the median round trip
// Takes the match's probe result in once the probe is complete or failed.
void SharedVf0_util_helper_826AACE8(FoundMatch* match); // 0x826AACE8
// Updates the session and drops its timed-out matches; true once nothing refers to it.
bool SharedVf0_util_helper_826A72D8(MatchSearch* session, uint64_t now); // 0x826A72D8
// Updates each of the party's sessions, deleting those nothing refers to any more.
void SharedVf0_util_helper_8224C098(MultiplayerSession* party); // 0x8224C098

// A QoS listen for a hosted session, 40 bytes on the Xbox: its data is what other consoles' probes read back.
struct QosListen // 0x826ACEF0
{
    XnKid sessionId{};                   // 0x00, the session listened for
    MultiplayerSession* party = nullptr; // 0x08, the party hosting it
    uint8_t isListening = 0;             // 0x0C, set while listening
    uint8_t constantFlags = 0;           // 0x0D, the session's as the data holds it
    uint8_t variableFlags = 0;           // 0x0E, likewise
    MatchSlots slots;                    // 0x10, and the slots
};
// Listens for the party's session, setting the data again when the session's bytes or slots changed; returns false.
bool SharedVf0_util_helper_826ACEF0(QosListen* listen); // 0x826ACEF0

// The QoS probes, vtable 0x821657F8; SharedVf0_util_82252B38 makes the one there is on first use.
class QosProbeManager
{
public:
    QosProbeManager() = default; // 0x826ACD60
    virtual ~QosProbeManager();  // 0x826ACE28, the deleting destructor; the body is 0x826ACE80

    std::vector<QosListen*> listens; // 0x04, the listens; freed with no element destructors
    std::vector<std::shared_ptr<LiveQosProbe>> probes; // 0x1C, the probes
};
QosProbeManager* SharedVf0_util_82252B38(); // 0x82252B38
// Keeps a listen for the party while it's connected, hosts a system link or Live session and wants flag 0x20.
void SharedVf0_util_helper_82258F80(QosProbeManager* probes, MultiplayerSession* party); // 0x82258F80
// Drops the probes only it still holds, unless the service's under 10 minutes old, and steps the rest.
void MultiplayerPrompts_util_helper(QosProbeManager* probes); // 0x821BEC30
// The probe of the host's session, made when there's none: eight probes, or one.
std::shared_ptr<LiveQosProbe> QosProbeManager_FindOrCreatePeerProbe(QosProbeManager* probes, bool eight,
                                                                   const XnAddr* host, const XnKid* id,
                                                                   const XnKey* key); // 0x826AC8A8
// The probe of the service, made when there's none.
std::shared_ptr<LiveQosProbe> QosProbeManager_FindOrCreateServiceProbe(QosProbeManager* probes); // 0x826ACB70

// An XInviteSend call, vtable 0x821657F0, 88 bytes on the Xbox.
class InviteSendCall
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    // 0x826AB958
    InviteSendCall(MultiplayerSession* party, int32_t user, const uint64_t* xuid, const std::u16string& text);
    virtual ~InviteSendCall(); // 0x826ABA40, the deleting destructor; the body is 0x826ABA98

    uint8_t unk04[4];
    MultiplayerSession* party; // 0x08, the party sending it
    uint64_t xuid;             // 0x10, the XUID invited
    std::u16string text;       // 0x18, the invitation's text
    XOverlapped overlapped{};  // 0x34
    int32_t userIndex;         // 0x50, the user index sending it
    uint8_t isRunning = 0;     // 0x54, set while the call runs
};
// Sends the user's invite to the XUID unless it was just sent; at most five go at once.
void UsesStr_invitesend_helper(MultiplayerSession* party, int32_t user, const uint64_t* xuid,
                               const std::u16string& text); // 0x826AB720
