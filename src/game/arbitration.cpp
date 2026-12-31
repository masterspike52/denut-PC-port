#include <cstdint>
#include <vector>

#include "core/system_clock.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/net_message.h"

namespace
{
// The arbitration's states, its 0x0C.
constexpr int32_t kArbitrationRegistering = 1;  // a machine registers with the host's nonce
constexpr int32_t kArbitrationAnswered = 2;     // it told the host, and waits for the host's word
constexpr int32_t kArbitrationWaitMachines = 3; // the host waits for every machine
constexpr int32_t kArbitrationAsking = 4;       // the host asks them to register
constexpr int32_t kArbitrationWaitAnswers = 5;
constexpr int32_t kArbitrationHostRegistering = 6;
constexpr int32_t kArbitrationDropped = 7; // the host dropped machines Live didn't register
constexpr int32_t kArbitrationRegistered = 8;
constexpr int32_t kArbitrationDone = 9;
constexpr int32_t kArbitrationFailed = 10;

constexpr int32_t kPartyConnected = 5;      // the party's state
constexpr int32_t kSessionRegistering = 1;  // the session's registrationState
constexpr int32_t kSessionRegistered = 2;
constexpr uint32_t kAnswerWaitMs = 7500;
constexpr uint32_t kWaitMs = 10000;
constexpr uint32_t kAskDelayMs = 1500;
constexpr int32_t kArbitrationFailedReason = 15; // the leave reason once it failed
constexpr int32_t kArbitrationLeaveContext = 15; // what the host tells the others of a machine it drops
constexpr int32_t kTellOfLeave = 3;              // LeaveGameMsg_c's MSGTYPE_OWNER_TELL_OF_LEAVE
constexpr int32_t kLinkConnected = 1;
constexpr int32_t kLinkLeft = 2;

bool IsLocalHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// SystemClock milliseconds since the state was set, in 32 bits as the Xbox compares them.
uint32_t Elapsed(const SessionArbitration* arbitration)
{
    return static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds() - arbitration->stateTime);
}

// Inlined on the Xbox: queues the message for the machine's peer.
void SendTo(MultiplayerSession* party, PartyMessage* message, NetMachine* machine)
{
    NetMessage_SetResendInterval(message, -1);
    MultiplayerSession_SendMessage(party, message, NetMachine_GetPeer(machine));
}

// Inlined on the Xbox: tells every link the link left, then marks it left.
void DropAndTell(MultiplayerSession* party, NetMachine* link)
{
    for (const auto& [key, other] : party->links)
        SendTo(party, new LeaveGameMsg_c(kArbitrationLeaveContext, kTellOfLeave, link->key), other);
    if (link->linkState == kLinkConnected)
        link->Deactivate();
    else
        MultiplayerSession_NotifyMachineDropped(link->party, link);
    link->linkState = kLinkLeft;
    link->linkStateTime = SystemClock_GetInstance()->GetSeconds();
}

// Inlined on the Xbox: has the session register for arbitration with the nonce.
void Register(LiveSession* session, uint64_t nonce)
{
    session->registrationNonce = nonce;
    session->wantsRegistration = 1;
    session->Update();
}
} // namespace

// 0x8268CEA0
int32_t MultiplayerSession_CountPresentMachines(MultiplayerSession* party)
{
    int32_t count = 0;
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->IsLocalMachine() || machine->GetLink()->linkState != kLinkLeft)
            ++count;
    }
    return count;
}

// 0x826B6710
void SessionArbitration_NoteAnswer(SessionArbitration* arbitration, const NetMachine* machine, bool registered)
{
    if (arbitration->state != kArbitrationWaitAnswers)
        return;
    for (ArbitrationMachine& entry : arbitration->machines)
    {
        if (entry.machineKey == machine->key)
        {
            entry.isRegistered = registered;
            entry.isSettled = 1;
            return;
        }
    }
}

// 0x826BD7C0
void SessionArbitration_ReportRegistration(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected || Elapsed(arbitration) > kAnswerWaitMs || IsLocalHost(party))
    {
        SessionArbitration_SetState(arbitration, kArbitrationFailed);
        return;
    }
    const int32_t registration = party->session->registrationState;
    if (registration == kSessionRegistering)
        return;
    // The Xbox reads the host without checking there is one.
    SendTo(party, new Arbitration_Msg_c(registration == kSessionRegistered), MultiplayerSession_FindHost(party));
    SessionArbitration_SetState(arbitration, kArbitrationAnswered);
}

// 0x826BD420
void SessionArbitration_WaitForMachines(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected || Elapsed(arbitration) > kWaitMs)
    {
        SessionArbitration_SetState(arbitration, kArbitrationFailed);
        return;
    }
    const int32_t inGame = MultiplayerSession_CountMachinesInGame(party);
    if (MultiplayerSession_CountPresentMachines(party) != inGame)
        return;
    arbitration->machines.clear();
    SessionArbitration_SetState(arbitration, kArbitrationAsking);
}

// 0x826BD560
void SessionArbitration_AskMachines(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected)
    {
        SessionArbitration_SetState(arbitration, kArbitrationFailed);
        return;
    }
    if (Elapsed(arbitration) <= kAskDelayMs)
        return;
    const uint64_t nonce = party->session->nonce;
    for (const auto& [key, machine] : party->activeLinks)
    {
        SendTo(party, new Arbitration_Msg_c(nonce), machine);
        arbitration->machines.push_back({machine->key, 0, 0, {}});
    }
    SessionArbitration_SetState(arbitration, kArbitrationWaitAnswers);
}

// 0x826BD960. A machine that's gone, or still quiet after 10 seconds, counts as answered no.
void SessionArbitration_WaitForAnswers(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected)
    {
        SessionArbitration_SetState(arbitration, kArbitrationFailed);
        return;
    }
    const bool expired = Elapsed(arbitration) > kWaitMs;
    bool all = true;
    for (ArbitrationMachine& entry : arbitration->machines)
    {
        if (!entry.isSettled && (!MultiplayerSession_FindMachineByKey(party, static_cast<uint32_t>(entry.machineKey)) || expired))
        {
            entry.isRegistered = 0;
            entry.isSettled = 1;
        }
        if (!entry.isSettled)
            all = false;
    }
    if (!all)
        return;
    LiveSession* const session = party->session;
    Register(session, session->nonce);
    SessionArbitration_SetState(arbitration, kArbitrationHostRegistering);
}

// 0x826BDB08
void SessionArbitration_DropUnregistered(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected || Elapsed(arbitration) > kWaitMs)
    {
        SessionArbitration_SetState(arbitration, kArbitrationFailed);
        return;
    }
    LiveSession* const session = party->session;
    if (session->registrationState == kSessionRegistering)
        return;
    if (session->registrationState != kSessionRegistered)
    {
        SessionArbitration_SetState(arbitration, kArbitrationFailed);
        return;
    }
    const auto* const results = static_cast<const XSessionRegistrationResults*>(session->registrationResults);
    bool dropped = false;
    for (auto it = party->activeMachines.begin(); it != party->activeMachines.end();)
    {
        NetMachine* const machine = it->second;
        ++it;
        bool all = true;
        for (MultiplayerObject* const player : machine->players)
        {
            const uint64_t xuid = NetPlayer_GetXuid(player);
            bool found = false;
            for (uint32_t r = 0; r < results->registrantCount; ++r)
            {
                const XSessionRegistrant& registrant = results->registrants[r];
                for (uint32_t u = 0; u < registrant.userCount; ++u)
                {
                    if (registrant.xuids[u] == xuid)
                        found = true;
                }
            }
            if (!found)
                all = false;
        }
        if (all)
            continue;
        dropped = true;
        NetMachine* const link = machine->GetLink();
        if (!link)
        {
            SessionArbitration_SetState(arbitration, kArbitrationFailed);
            return;
        }
        if (link->linkState != kLinkLeft)
            DropAndTell(party, link);
    }
    SessionArbitration_SetState(arbitration, dropped ? kArbitrationDropped : kArbitrationRegistered);
}

// 0x826BDF70. SessionArbitration_SetState is inlined here.
void SessionArbitration_Finish(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    for (const auto& [key, machine] : party->activeLinks)
        SendTo(party, new Arbitration_Msg_c, machine);
    SessionArbitration_SetState(arbitration, kArbitrationDone);
}

// 0x826BD328
void SessionArbitration_Step(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    switch (arbitration->state)
    {
    case kArbitrationRegistering:
        SessionArbitration_ReportRegistration(arbitration);
        break;
    case kArbitrationAnswered:
        if (party->state != kPartyConnected || IsLocalHost(party))
            SessionArbitration_SetState(arbitration, kArbitrationFailed);
        break;
    case kArbitrationWaitMachines:
        SessionArbitration_WaitForMachines(arbitration);
        break;
    case kArbitrationAsking:
        SessionArbitration_AskMachines(arbitration);
        break;
    case kArbitrationWaitAnswers:
        SessionArbitration_WaitForAnswers(arbitration);
        break;
    case kArbitrationHostRegistering:
        SessionArbitration_DropUnregistered(arbitration);
        break;
    case kArbitrationDropped:
        // Waits until no LeaveGameMsg_c is held.
        if (party->state != kPartyConnected)
            SessionArbitration_SetState(arbitration, kArbitrationFailed);
        else if (!party->heldLeaveCount)
            SessionArbitration_SetState(arbitration, kArbitrationRegistered);
        break;
    case kArbitrationRegistered:
        SessionArbitration_Finish(arbitration);
        break;
    case kArbitrationFailed:
        if (party->state == kPartyConnected)
            MultiplayerSession_RequestLeave(party, kArbitrationFailedReason);
        break;
    default:
        break;
    }
}
