#include "game/live_session.h"

#include <cstring>

#include "core/io/io_command.h"
#include "core/memory.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"

namespace
{
void* const kClosedSession = reinterpret_cast<void*>(static_cast<intptr_t>(-1));

// The XSessionCreate flags a row of eight flag bytes asks for, without the host flag 1.
uint32_t FlagsOf(const uint8_t* flags)
{
    return (flags[0] ? 0x2u : 0) | (flags[1] ? 0x4u : 0) | (flags[2] ? 0x8u : 0) | (flags[3] ? 0x20u : 0) |
           (flags[4] ? 0x10u : 0) | (flags[5] ? 0x100u : 0) | (flags[6] ? 0x200u : 0) | (flags[7] ? 0x400u : 0);
}

// Inlined on the Xbox: a failed call's result and extended error.
void RecordFailure(LiveSession* session, uint32_t result)
{
    session->lastResult = result;
    session->lastExtendedError = XGetLastError();
}

// Inlined on the Xbox: the flags as made are the wanted ones, but for flag 0x20 which the caller set.
void TakeWantedSlotsOnly(LiveSession* session)
{
    session->flags[7] = 0;
    session->flags[6] = 0;
    session->flags[5] = 0;
    session->privateSlots = session->wantedPrivateSlots;
    session->publicSlots = session->wantedPublicSlots;
    session->flags[4] = 0;
    session->flags[2] = 0;
    session->flags[1] = 0;
    session->flags[0] = 0;
}

// Inlined on the Xbox: the flags and slots as made are the wanted ones.
void TakeWanted(LiveSession* session)
{
    std::memcpy(session->flags, session->wantedFlags, sizeof(session->flags));
    session->publicSlots = session->wantedPublicSlots;
    session->privateSlots = session->wantedPrivateSlots;
}

// Inlined on the Xbox: the session to join goes in the info XSessionCreate is given.
void CopyJoinTarget(LiveSession* session)
{
    session->sessionInfo.sessionId = session->joinSessionId;
    session->sessionInfo.sessionKey = session->joinSessionKey;
    session->sessionInfo.hostAddress = session->joinHostAddress;
}
} // namespace

void* LiveSession::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void LiveSession::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x826C6170
LiveSession::LiveSession(const std::string& name) : name(name)
{
}

// 0x826C6368. The trees and the name go; nothing closes the session.
// 0x826C6310, the deleting destructor
LiveSession::~LiveSession() = default;

// 0x821B8E88. While there's no session, makes the create or join asked for: local, Live or system link.
void LiveSession_StartCreateOrJoin(LiveSession* session)
{
    if (session->state != 0)
        return;
    if (session->wantsCreate)
    {
        const uint32_t mode = static_cast<uint32_t>(session->wantedMode);
        if (mode == 0)
        {
            session->sessionInfo = XSessionInfo{};
            session->overlapped = XOverlapped{};
            session->lastResult = 0;
            session->lastExtendedError = 0;
            session->nonce = 0;
            session->sessionInfo = XSessionInfo{};
            session->overlapped = XOverlapped{};
            session->mode = 0;
            session->handle = kClosedSession;
            session->state = 2;
            session->flags[3] = 0;
            session->createdUserIndex = session->userIndex;
            TakeWantedSlotsOnly(session);
        }
        else if (mode == 1)
        {
            const uint32_t flags = FlagsOf(session->wantedFlags) | 1;
            session->sessionInfo = XSessionInfo{};
            session->overlapped = XOverlapped{};
            session->lastResult = 0;
            session->lastExtendedError = 0;
            const uint32_t result =
                XSessionCreate(flags, session->userIndex, session->wantedPublicSlots, session->wantedPrivateSlots, &session->nonce,
                                            &session->sessionInfo, &session->overlapped, &session->handle);
            if (result == kIoPending)
            {
                session->state = 1;
            }
            else if (result == 0)
            {
                session->state = 2;
            }
            else
            {
                RecordFailure(session, result);
                session->wantsCreate = 0;
                return;
            }
            session->createdUserIndex = session->userIndex;
            session->mode = 1;
            TakeWanted(session);
        }
        else if (mode == 2)
        {
            session->sessionInfo = XSessionInfo{};
            session->overlapped = XOverlapped{};
            session->lastResult = 0;
            session->lastExtendedError = 0;
            const uint32_t result =
                XSessionCreate(0x21, session->userIndex, session->wantedPublicSlots, session->wantedPrivateSlots, &session->nonce,
                                            &session->sessionInfo, &session->overlapped, &session->handle);
            if (result != kIoPending)
            {
                RecordFailure(session, result);
                session->wantsCreate = 0;
                return;
            }
            session->state = 1;
            session->mode = 2;
            session->flags[3] = 1;
            session->createdUserIndex = session->userIndex;
            TakeWantedSlotsOnly(session);
        }
        session->wantsCreate = 0;
        return;
    }
    if (!session->wantsJoin)
        return;
    if (session->wantedMode == 1)
    {
        const uint32_t flags = FlagsOf(session->wantedFlags);
        CopyJoinTarget(session);
        session->lastResult = 0;
        session->lastExtendedError = 0;
        session->overlapped = XOverlapped{};
        const uint32_t result =
            XSessionCreate(flags, session->userIndex, session->wantedPublicSlots, session->wantedPrivateSlots, &session->nonce,
                                        &session->sessionInfo, &session->overlapped, &session->handle);
        if (result == kIoPending)
        {
            session->state = 3;
            session->createdUserIndex = -1;
            session->mode = 1;
            TakeWanted(session);
            session->wantsJoin = 0;
            return;
        }
        RecordFailure(session, result);
    }
    else if (session->wantedMode == 2)
    {
        CopyJoinTarget(session);
        session->overlapped = XOverlapped{};
        session->lastResult = 0;
        session->lastExtendedError = 0;
        const uint32_t result =
            XSessionCreate(0x20, session->userIndex, session->wantedPublicSlots, session->wantedPrivateSlots, &session->nonce,
                                        &session->sessionInfo, &session->overlapped, &session->handle);
        if (result == kIoPending)
        {
            session->wantsJoin = 0;
            session->state = 3;
            session->createdUserIndex = -1;
            session->mode = 2;
            std::memset(session->flags, 0, sizeof(session->flags));
            session->flags[3] = 1;
            session->publicSlots = session->wantedPublicSlots;
            session->privateSlots = session->wantedPrivateSlots;
        }
        else
        {
            RecordFailure(session, result);
        }
    }
    session->wantsJoin = 0;
}

// 0x8226ECE8. Carries out an asked-for delete once the session is up: a started one is first let end, then the
// calls running are cancelled and XSessionDelete is started, or the session is just dropped.
void LiveSession_AbortPendingIo(LiveSession* session)
{
    if (!session->wantsDelete)
        return;
    if (session->state != 2 && session->state != 4)
    {
        if (session->state == 0)
            session->wantsDelete = 0;
        return;
    }
    if (session->startState != 0)
    {
        session->shouldBeStarted = 0;
        return;
    }
    if (session->isMigrating)
    {
        XCancelOverlapped(&session->migrateOverlapped);
        session->isMigrating = 0;
    }
    if (session->registrationState == 1)
        XCancelOverlapped(&session->registrationOverlapped);
    if (session->registrationResults)
        Mem_Free(session->registrationResults);
    session->registrationResults = nullptr;
    session->registrationState = 0;
    if (session->isModifying)
    {
        XCancelOverlapped(&session->modifyOverlapped);
        session->isModifying = 0;
    }
    if (session->mode)
    {
        session->overlapped = XOverlapped{};
        if (XSessionDelete(session->handle, &session->overlapped) == kIoPending)
        {
            session->state = 5;
            session->wantsDelete = 0;
            return;
        }
        CloseHandle(session->handle);
    }
    session->startState = 0;
    session->wantsRegistration = 0;
    session->createdUserIndex = -1;
    session->wantedMode = 3;
    session->handle = kClosedSession;
    session->shouldBeStarted = 0;
    session->state = 0;
    session->wantsDelete = 0;
}

// 0x82277600. Makes the delete, create or join asked for, then collects whichever calls finished and starts the
// modify, arbitration registration, start or end the session needs next.
void LiveSession::Update()
{
    LiveSession_AbortPendingIo(this);
    LiveSession_StartCreateOrJoin(this);
    if (isMigrating && migrateOverlapped.state != kIoPending)
    {
        if (!XGetOverlappedResult(&migrateOverlapped, nullptr, false))
        {
            oldSessionInfo = sessionInfo;
            sessionInfo = newSessionInfo;
            hasMigrated = 1;
        }
        else
        {
            hasMigrated = 0;
        }
        isMigrating = 0;
    }
    if (isModifying && modifyOverlapped.state != kIoPending)
    {
        if (!XGetOverlappedResult(&modifyOverlapped, nullptr, false))
        {
            std::memcpy(&flags[4], modifyFlags, sizeof(modifyFlags));
            publicSlots = modifyPublicSlots;
            privateSlots = modifyPrivateSlots;
        }
        isModifying = 0;
        OnAfterModify();
        LiveSession_ModifyIfNeeded(this);
    }
    if (state == 1 || state == 3)
    {
        if (overlapped.state != kIoPending)
        {
            const uint32_t result = XGetOverlappedResult(&overlapped, nullptr, false);
            if (!result)
            {
                state = state == 1 ? 2 : 4;
            }
            else
            {
                const uint32_t extended = XGetOverlappedExtendedError(&overlapped);
                lastResult = result;
                lastExtendedError = extended;
                state = 0;
                createdUserIndex = -1;
                mode = 3;
            }
        }
    }
    else if (state == 5 && !isModifying && (startState == 0 || startState == 2) && overlapped.state != kIoPending)
    {
        uint32_t ignored;
        if (XGetOverlappedResult(&overlapped, &ignored, false))
            XGetOverlappedExtendedError(&overlapped);
        lastResult = 0;
        lastExtendedError = 0;
        CloseHandle(handle);
        wantsRegistration = 0;
        handle = kClosedSession;
        shouldBeStarted = 0;
        startState = 0;
        state = 0;
        createdUserIndex = -1;
        mode = 3;
    }
    if (state == 2 || state == 4)
        LiveSession_ModifyIfNeeded(this);

    if (registrationState == 1)
    {
        if (registrationOverlapped.state != kIoPending)
        {
            registrationError = static_cast<int32_t>(XGetOverlappedExtendedError(&registrationOverlapped));
            if (registrationError >= 0)
            {
                registrationState = 2;
            }
            else
            {
                if (registrationResults)
                    Mem_Free(registrationResults);
                registrationResults = nullptr;
                registrationState = 3;
            }
        }
    }
    else if (registrationState == 0)
    {
        if (wantsRegistration && !LiveSession_IsBusy(this))
        {
            uint32_t size = 0;
            XSessionArbitrationRegister(handle, 0, registrationNonce, &size, nullptr, nullptr);
            registrationSize = size;
            registrationResults = Mem_Alloc(size);
            registrationOverlapped = XOverlapped{};
            registrationState = XSessionArbitrationRegister(handle, 0, registrationNonce, &size, registrationResults, &registrationOverlapped) == kIoPending ? 1 : 3;
        }
        wantsRegistration = 0;
    }

    switch (startState)
    {
    case 0:
        if (shouldBeStarted && !LiveSession_IsBusy(this))
        {
            startOverlapped = XOverlapped{};
            if (XSessionStart(handle, 0, &startOverlapped) == kIoPending)
                startState = 1;
        }
        break;
    case 1:
        if (startOverlapped.state != kIoPending)
        {
            if (!XGetOverlappedResult(&startOverlapped, nullptr, false))
            {
                startState = 2;
            }
            else
            {
                startState = 0;
                XGetOverlappedExtendedError(&startOverlapped);
            }
        }
        break;
    case 2:
        if (!shouldBeStarted && !LiveSession_IsBusy(this))
        {
            startOverlapped = XOverlapped{};
            if (XSessionEnd(handle, &startOverlapped) == kIoPending)
                startState = 3;
        }
        break;
    case 3:
        if (startOverlapped.state != kIoPending)
        {
            const bool failed = XGetOverlappedResult(&startOverlapped, nullptr, false) != 0;
            startState = 0;
            if (failed)
                XGetOverlappedExtendedError(&startOverlapped);
        }
        break;
    default:
        break;
    }
}

// 0x826C6430
void LiveSession::RequestHost(int32_t user, uint8_t usesPresence, uint8_t usesStats, uint8_t usesMatchmaking, uint8_t usesArbitration, uint8_t usesPeerNetwork,
                        uint8_t disablesInvites, uint8_t disablesPresenceJoin, uint8_t disablesJoinInProgress, uint32_t publicSlots, uint32_t privateSlots,
                        uint8_t newConstantFlags, uint8_t newVariableFlags)
{
    userIndex = user;
    wantedFlags[0] = usesPresence;
    wantsCreate = 1;
    wantsJoin = 0;
    wantedMode = 1;
    wantedFlags[1] = usesStats;
    wantedFlags[2] = usesMatchmaking;
    wantedFlags[4] = usesArbitration;
    wantedFlags[3] = usesPeerNetwork;
    wantedFlags[5] = disablesInvites;
    wantedFlags[6] = disablesPresenceJoin;
    wantedFlags[7] = disablesJoinInProgress;
    wantedPublicSlots = publicSlots;
    wantedPrivateSlots = privateSlots;
    constantFlags = newConstantFlags;
    variableFlags = newVariableFlags;
    LiveSession_StartCreateOrJoin(this);
}

// 0x826C6500
void LiveSession::RequestJoin(int32_t user, const XnKid* id, const XnKey* key, const XnAddr* host, uint8_t usesPresence,
                        uint8_t usesStats, uint8_t usesMatchmaking, uint8_t usesArbitration, uint8_t usesPeerNetwork, uint8_t disablesInvites,
                        uint8_t disablesPresenceJoin, uint8_t disablesJoinInProgress, uint32_t publicSlots, uint32_t privateSlots,
                        uint8_t newConstantFlags, uint8_t newVariableFlags)
{
    userIndex = user;
    wantedFlags[0] = usesPresence;
    wantedFlags[1] = usesStats;
    wantsCreate = 0;
    wantsJoin = 1;
    wantedMode = 1;
    wantedFlags[2] = usesMatchmaking;
    wantedFlags[4] = usesArbitration;
    wantedFlags[3] = usesPeerNetwork;
    wantedFlags[5] = disablesInvites;
    wantedFlags[6] = disablesPresenceJoin;
    wantedFlags[7] = disablesJoinInProgress;
    wantedPublicSlots = publicSlots;
    wantedPrivateSlots = privateSlots;
    joinSessionId = *id;
    joinSessionKey = *key;
    joinHostAddress = *host;
    constantFlags = newConstantFlags;
    variableFlags = newVariableFlags;
    LiveSession_StartCreateOrJoin(this);
}

// 0x826C65D0. XSessionCreate without an overlapped, so the session is joined or not on return.
void LiveSession::JoinNow(int32_t user, const XnKid* id, const XnKey* key, const XnAddr* host, uint8_t usesPresence,
                        uint8_t usesStats, uint8_t usesMatchmaking, uint8_t usesArbitration, uint8_t usesPeerNetwork, uint8_t disablesInvites,
                        uint8_t disablesPresenceJoin, uint8_t disablesJoinInProgress, uint32_t publicSlots, uint32_t privateSlots,
                        uint8_t newConstantFlags, uint8_t newVariableFlags)
{
    if (state != 0)
        return;
    wantsCreate = 0;
    wantsJoin = 0;
    wantsDelete = 0;
    sessionInfo.sessionId = *id;
    sessionInfo.sessionKey = *key;
    sessionInfo.hostAddress = *host;
    lastResult = 0;
    lastExtendedError = 0;
    overlapped = XOverlapped{};
    const uint8_t flags[8] = {usesPresence, usesStats, usesMatchmaking, usesPeerNetwork, usesArbitration, disablesInvites, disablesPresenceJoin, disablesJoinInProgress};
    const uint32_t result = XSessionCreate(FlagsOf(flags), user, publicSlots, privateSlots, &nonce,
                                                        &sessionInfo, nullptr, &handle);
    if (result != 0)
    {
        RecordFailure(this, result);
        return;
    }
    std::memcpy(wantedFlags, flags, sizeof(wantedFlags));
    state = 4;
    createdUserIndex = -1;
    mode = 1;
    wantedPublicSlots = publicSlots;
    wantedPrivateSlots = privateSlots;
    TakeWanted(this);
    constantFlags = newConstantFlags;
    variableFlags = newVariableFlags;
}

// 0x826C6800
void LiveSession::Modify(uint8_t usesArbitration, uint8_t disablesInvites, uint8_t disablesPresenceJoin, uint8_t disablesJoinInProgress, uint32_t publicSlots,
                        uint32_t privateSlots)
{
    wantedFlags[4] = usesArbitration;
    wantedFlags[5] = disablesInvites;
    wantedFlags[6] = disablesPresenceJoin;
    wantedFlags[7] = disablesJoinInProgress;
    wantedPublicSlots = publicSlots;
    wantedPrivateSlots = privateSlots;
    LiveSession_ModifyIfNeeded(this);
}

// 0x826C64A8. Mode 0: 16 public slots and no flags.
void LiveSession::RequestLocal(uint8_t newConstantFlags, uint8_t newVariableFlags)
{
    constantFlags = newConstantFlags;
    variableFlags = newVariableFlags;
    wantsJoin = 0;
    wantsCreate = 1;
    userIndex = -1;
    wantedMode = 0;
    std::memset(wantedFlags, 0, sizeof(wantedFlags));
    wantedPublicSlots = 16;
    wantedPrivateSlots = 0;
    LiveSession_StartCreateOrJoin(this);
}

// 0x826C6820
void LiveSession::SetOpen(bool open)
{
    wantedFlags[6] = !open;
    LiveSession_ModifyIfNeeded(this);
}

// 0x826C6A78
void LiveSession::RequestDelete()
{
    wantsCreate = 0;
    wantsDelete = 1;
    wantsJoin = 0;
    constantFlags = 0;
    variableFlags = 0;
    LiveSession_AbortPendingIo(this);
}

// 0x826C6BF0
void LiveSession::RequestEnd()
{
    if (mode == 1)
        shouldBeStarted = 0;
}

// 0x826C6838. On a Live session that's up and idle, starts XSessionModify when the wanted flags 0x10 to 0x400 or
// the slots differ from the session's; the host keeps flag 1.
void LiveSession_ModifyIfNeeded(LiveSession* session)
{
    if (session->state != 2 && session->state != 4)
        return;
    if (LiveSession_IsBusy(session) || session->mode != 1 || session->isModifying || session->wantsDelete)
        return;
    if (std::memcmp(&session->wantedFlags[4], &session->flags[4], 4) == 0 && session->wantedPublicSlots == session->publicSlots &&
        session->wantedPrivateSlots == session->privateSlots)
        return;
    session->modifyOverlapped = XOverlapped{};
    session->OnBeforeModify(session->publicSlots, session->wantedPublicSlots, session->privateSlots, session->wantedPrivateSlots);
    const uint32_t flags = (session->flags[3] ? 0x20u : 0) | (session->flags[2] ? 0x8u : 0) |
                           (session->flags[1] ? 0x4u : 0) | (session->flags[0] ? 0x2u : 0) |
                           (session->wantedFlags[6] ? 0x200u : 0) | (session->wantedFlags[5] ? 0x100u : 0) |
                           (session->wantedFlags[4] ? 0x10u : 0) | (session->wantedFlags[7] ? 0x400u : 0) |
                           (session->state == 2 ? 1u : 0);
    if (XSessionModify(session->handle, flags, session->wantedPublicSlots, session->wantedPrivateSlots, &session->modifyOverlapped) !=
        kIoPending)
    {
        session->OnAfterModify();
        return;
    }
    session->isModifying = 1;
    std::memcpy(session->modifyFlags, &session->wantedFlags[4], sizeof(session->modifyFlags));
    session->modifyPublicSlots = session->wantedPublicSlots;
    session->modifyPrivateSlots = session->wantedPrivateSlots;
}

// 0x826C6A98
bool LiveSession_IsBusy(const LiveSession* session)
{
    switch (session->state)
    {
    case 0:
        return false;
    case 1:
    case 3:
    case 5:
        return true;
    default:
        break;
    }
    return session->registrationState == 1 || session->isMigrating || session->startState == 1 || session->startState == 3 ||
           session->isModifying;
}
