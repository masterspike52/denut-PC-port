#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>

#include "game/achievements.h"
#include "game/network.h"

// XSESSION_REGISTRANT, 24 bytes on the Xbox: a machine registered for arbitration.
struct XSessionRegistrant
{
    uint64_t machineId;       // 0x00, the machine id
    uint32_t trustworthiness; // 0x08, bTrustworthiness
    uint32_t userCount;       // 0x0C, its users
    uint64_t* xuids;          // 0x10, their XUIDs
};

// XSESSION_REGISTRATION_RESULTS, what XSessionArbitrationRegister fills in.
struct XSessionRegistrationResults
{
    uint32_t registrantCount;        // 0x00, the registrants
    XSessionRegistrant* registrants; // 0x04
};

// The XSession wrapper a party keeps as its session, 688 bytes on the Xbox (vtable 0x82003608). flags and wantedFlags
// hold one byte per XSessionCreate flag: 2, 4, 8, 0x20, 0x10, 0x100, 0x200 and 0x400 in order.
class LiveSession
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    explicit LiveSession(const std::string& name); // 0x826C6170
    virtual ~LiveSession(); // 0x826C6368
    virtual void Update();     // 0x82277600, the update
    // At 0x826C6430: asks for a session to host with these flags and slots.
    virtual void RequestHost(int32_t user, uint8_t flag2, uint8_t flag4, uint8_t flag8, uint8_t flag10, uint8_t flag20,
                     uint8_t flag100, uint8_t flag200, uint8_t flag400, uint32_t publicSlots, uint32_t privateSlots,
                     uint8_t newConstantFlags, uint8_t newVariableFlags);
    // At 0x826C6500: asks to join the session with this id, key and host.
    virtual void RequestJoin(int32_t user, const XnKid* id, const XnKey* key, const XnAddr* host, uint8_t flag2, uint8_t flag4,
                     uint8_t flag8, uint8_t flag10, uint8_t flag20, uint8_t flag100, uint8_t flag200, uint8_t flag400,
                     uint32_t publicSlots, uint32_t privateSlots, uint8_t newConstantFlags, uint8_t newVariableFlags);
    // At 0x826C65D0: joins the session at once, while there's none.
    virtual void JoinNow(int32_t user, const XnKid* id, const XnKey* key, const XnAddr* host, uint8_t flag2, uint8_t flag4,
                     uint8_t flag8, uint8_t flag10, uint8_t flag20, uint8_t flag100, uint8_t flag200, uint8_t flag400,
                     uint32_t publicSlots, uint32_t privateSlots, uint8_t newConstantFlags, uint8_t newVariableFlags);
    // At 0x826C6800: the flags and slots XSessionModify may change.
    virtual void Modify(uint8_t flag10, uint8_t flag100, uint8_t flag200, uint8_t flag400, uint32_t publicSlots,
                     uint32_t privateSlots);
    // 0x826C64A8, asks for a local session with no XSession
    virtual void RequestLocal(uint8_t newConstantFlags, uint8_t newVariableFlags);
    virtual void SetOpen(bool open);                           // 0x826C6820, flag 0x200 while not open
    virtual void RequestDelete();                                    // 0x826C6A78, asks for the session to go
    virtual void RequestEnd();                                    // 0x826C6BF0, stops wanting a Live session started
    // The Xbox's shared empty function at 0x824E3AD0: told before XSessionModify, slots as they are and wanted.
    virtual void OnBeforeModify(uint32_t publicSlots, uint32_t wantedPublic, uint32_t privateSlots, uint32_t wantedPrivate) {}
    virtual void OnAfterModify() {} // 0x824E3AD0 too: told once XSessionModify is done or didn't start

    uint8_t unk04[4];
    int32_t state = 0;             // 0x08, 0 none, 1 creating, 2 hosting, 3 joining, 4 joined, 5 deleting
    int32_t createdUserIndex = -1; // 0x0C, the user index a hosted session was made for
    int32_t mode = 3;              // 0x10, 0 local, 1 Live, 2 system link, 3 none
    XSessionInfo sessionInfo{};    // 0x14
    uint64_t nonce = 0;            // 0x50, the nonce XSessionCreate gave
    void* handle = nullptr;        // 0x58, the session handle; -1 once closed
    XOverlapped overlapped{};      // 0x5C, for XSessionCreate and XSessionDelete
    std::string name;              // 0x78, the party's name for it
    XSessionInfo newSessionInfo;   // 0x94, the info the call on migrateOverlapped changes to
    XSessionInfo oldSessionInfo;   // 0xD0, the info from before it
    XOverlapped migrateOverlapped; // 0x10C
    uint8_t isMigrating = 0;       // 0x128, set while the migrateOverlapped call runs
    uint8_t hasMigrated = 0;       // 0x129, set once it succeeded
    uint8_t unk12A[2];
    uint32_t lastResult = 0;             // 0x12C, the last failed call's result
    uint32_t lastExtendedError = 0;      // 0x130, and its extended error
    uint8_t isRankedMatch = 0;           // 0x134
    uint8_t isSocialMatch = 0;           // 0x135
    uint8_t flags[8] = {};               // 0x136, the session's flags as made
    uint32_t publicSlots = 0;            // 0x140, its public slots
    uint32_t privateSlots = 0;           // 0x144, its private slots
    uint8_t wantedFlags[8] = {};         // 0x148, the flags wanted
    uint32_t wantedPublicSlots = 0;      // 0x150, the public slots wanted
    uint32_t wantedPrivateSlots = 0;     // 0x154, the private slots wanted
    uint8_t modifyFlags[4] = {};         // 0x158, wantedFlags[4] on as XSessionModify was given them
    uint32_t modifyPublicSlots = 0;      // 0x15C, and wantedPublicSlots
    uint32_t modifyPrivateSlots = 0;     // 0x160, and wantedPrivateSlots
    uint8_t isModifying = 0;             // 0x164, set while XSessionModify runs
    XOverlapped modifyOverlapped;        // 0x168
    uint8_t shouldBeStarted = 0;         // 0x184, set to have the session started, cleared to end it
    int32_t startState = 0;              // 0x188, 0 idle, 1 starting, 2 started, 3 ending
    XOverlapped startOverlapped;         // 0x18C
    uint8_t wantsRegistration = 0;       // 0x1A8, set to register for arbitration
    int32_t registrationState = 0;       // 0x1AC, 0 idle, 1 registering, 2 registered, 3 failed
    uint32_t registrationSize;           // 0x1B0, the registration results' size
    void* registrationResults = nullptr; // 0x1B4, the results
    uint64_t registrationNonce;          // 0x1B8, the nonce to register with
    XOverlapped registrationOverlapped;  // 0x1C0
    int32_t registrationError = 0;       // 0x1DC, the registration's extended result
    uint8_t wantsDelete = 0;             // 0x1E0, set to delete the session
    uint8_t wantsCreate = 0;             // 0x1E1, set to create one
    uint8_t wantsJoin = 0;               // 0x1E2, set to join one
    int32_t userIndex = -1;              // 0x1E4, the user index to make it for
    XnKid joinSessionId{};               // 0x1E8, the session to join
    XnKey joinSessionKey{};              // 0x1F0, its key
    XnAddr joinHostAddress{};            // 0x200, its host
    int32_t wantedMode = 3;              // 0x224, how to make it, as mode
    uint8_t constantFlags;               // 0x228
    uint8_t variableFlags;               // 0x229
    std::map<uint32_t, uint32_t> contexts; // 0x22C, its Live contexts: the context id, then the value id
    std::set<uint64_t> unk24C[3];          // 0x24C, trees of 8-byte values; nothing seen so far reads them
};

void LiveSession_StartCreateOrJoin(LiveSession* session);                // 0x821B8E88, makes the create or join asked for
void LiveSession_AbortPendingIo(LiveSession* session);      // 0x8226ECE8, the delete asked for
void LiveSession_ModifyIfNeeded(LiveSession* session);     // 0x826C6838, the modify the wanted flags need
bool LiveSession_IsBusy(const LiveSession* session); // 0x826C6A98, true while a call runs
// Join a player to the session: 0 for a local session, else the XSession call's result.
uint32_t LiveSession_JoinLocalPlayer(LiveSession* session, int32_t user, bool privateSlot);   // 0x826C6B10
uint32_t LiveSession_JoinRemotePlayer(LiveSession* session, uint64_t xuid, bool privateSlot); // 0x826C6B80
