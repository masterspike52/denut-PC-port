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
    Common_util_823DF0A0(message, -1);
    Common_util_8269B890(party, message, Common_util_8268C608(machine));
}

// Inlined on the Xbox: tells every link the link left, then marks it left.
void DropAndTell(MultiplayerSession* party, NetMachine* link)
{
    for (const auto& [key, other] : party->links)
        SendTo(party, new LeaveGameMsg_c(kArbitrationLeaveContext, kTellOfLeave, link->key), other);
    if (link->linkState == kLinkConnected)
        link->vf8();
    else
        Common_util_82677560(link->party, link);
    link->linkState = kLinkLeft;
    link->linkStateTime = SystemClock_GetInstance()->GetSeconds();
}

// Inlined on the Xbox: has the session register for arbitration with the nonce.
void Register(LiveSession* session, uint64_t nonce)
{
    session->registrationNonce = nonce;
    session->wantsRegistration = 1;
    session->vf1();
}
} // namespace

// 0x8268CEA0
int32_t Class821554F8_util_8268CEA0(MultiplayerSession* party)
{
    int32_t count = 0;
    for (const auto& [key, machine] : party->machines)
    {
        if (machine->vf4() || machine->vf3()->linkState != kLinkLeft)
            ++count;
    }
    return count;
}

// 0x826B6710
void Arbitration_Msg_c_vf27_helper(SessionArbitration* arbitration, const NetMachine* machine, bool registered)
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
void SharedVf0_util_helper_826BD7C0(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected || Elapsed(arbitration) > kAnswerWaitMs || IsLocalHost(party))
    {
        Arbitration_util(arbitration, kArbitrationFailed);
        return;
    }
    const int32_t registration = party->session->registrationState;
    if (registration == kSessionRegistering)
        return;
    // The Xbox reads the host without checking there is one.
    SendTo(party, new Arbitration_Msg_c(registration == kSessionRegistered), Common_util_8268C6B8(party));
    Arbitration_util(arbitration, kArbitrationAnswered);
}

// 0x826BD420
void SharedVf0_util_helper_826BD420(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected || Elapsed(arbitration) > kWaitMs)
    {
        Arbitration_util(arbitration, kArbitrationFailed);
        return;
    }
    const int32_t inGame = SharedVf0_shared_821CF210(party);
    if (Class821554F8_util_8268CEA0(party) != inGame)
        return;
    arbitration->machines.clear();
    Arbitration_util(arbitration, kArbitrationAsking);
}

// 0x826BD560
void SharedVf0_util_helper_826BD560(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected)
    {
        Arbitration_util(arbitration, kArbitrationFailed);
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
    Arbitration_util(arbitration, kArbitrationWaitAnswers);
}

// 0x826BD960. A machine that's gone, or still quiet after 10 seconds, counts as answered no.
void SharedVf0_util_helper_826BD960(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected)
    {
        Arbitration_util(arbitration, kArbitrationFailed);
        return;
    }
    const bool expired = Elapsed(arbitration) > kWaitMs;
    bool all = true;
    for (ArbitrationMachine& entry : arbitration->machines)
    {
        if (!entry.isSettled && (!Common_util_8268C3F0(party, static_cast<uint32_t>(entry.machineKey)) || expired))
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
    Arbitration_util(arbitration, kArbitrationHostRegistering);
}

// 0x826BDB08
void SharedVf0_util_helper_826BDB08(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    if (party->state != kPartyConnected || Elapsed(arbitration) > kWaitMs)
    {
        Arbitration_util(arbitration, kArbitrationFailed);
        return;
    }
    LiveSession* const session = party->session;
    if (session->registrationState == kSessionRegistering)
        return;
    if (session->registrationState != kSessionRegistered)
    {
        Arbitration_util(arbitration, kArbitrationFailed);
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
            uint64_t xuid = 0;
            PlayerFields(player)->xuid()->vf15(&xuid);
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
        NetMachine* const link = machine->vf3();
        if (!link)
        {
            Arbitration_util(arbitration, kArbitrationFailed);
            return;
        }
        if (link->linkState != kLinkLeft)
            DropAndTell(party, link);
    }
    Arbitration_util(arbitration, dropped ? kArbitrationDropped : kArbitrationRegistered);
}

// 0x826BDF70. Arbitration_util is inlined here.
void SharedVf0_util_helper_826BDF70(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    for (const auto& [key, machine] : party->activeLinks)
        SendTo(party, new Arbitration_Msg_c, machine);
    Arbitration_util(arbitration, kArbitrationDone);
}

// 0x826BD328
void SharedVf0_util_helper_826BD328(SessionArbitration* arbitration)
{
    MultiplayerSession* const party = arbitration->party;
    switch (arbitration->state)
    {
    case kArbitrationRegistering:
        SharedVf0_util_helper_826BD7C0(arbitration);
        break;
    case kArbitrationAnswered:
        if (party->state != kPartyConnected || IsLocalHost(party))
            Arbitration_util(arbitration, kArbitrationFailed);
        break;
    case kArbitrationWaitMachines:
        SharedVf0_util_helper_826BD420(arbitration);
        break;
    case kArbitrationAsking:
        SharedVf0_util_helper_826BD560(arbitration);
        break;
    case kArbitrationWaitAnswers:
        SharedVf0_util_helper_826BD960(arbitration);
        break;
    case kArbitrationHostRegistering:
        SharedVf0_util_helper_826BDB08(arbitration);
        break;
    case kArbitrationDropped:
        // Waits until no LeaveGameMsg_c is held.
        if (party->state != kPartyConnected)
            Arbitration_util(arbitration, kArbitrationFailed);
        else if (!party->heldLeaveCount)
            Arbitration_util(arbitration, kArbitrationRegistered);
        break;
    case kArbitrationRegistered:
        SharedVf0_util_helper_826BDF70(arbitration);
        break;
    case kArbitrationFailed:
        if (party->state == kPartyConnected)
            Class82150178_util_82691D98(party, kArbitrationFailedReason);
        break;
    default:
        break;
    }
}
