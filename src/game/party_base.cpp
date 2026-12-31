#include <cstring>
#include <new>

#include "core/memory.h"
#include "core/system_clock.h"
#include "game/multiplayer.h"
#include "game/net_defs.h"
#include "game/network.h"
#include "platform/platform.h"

// 0x826873D0
MultiplayerSession::MultiplayerSession(int32_t id, const std::string& name)
{
    broadcastId = -1;
    pingsHandled = 0;
    pingsWritten = 0;
    partyId = id;
    isUpdating = 0;
    createTime = 0.0f;
    isInitialised = 0;
    isJoinPending = 0;
    joinUser = 4;
    forcesJoin = 0;
    inviteListener = nullptr;
    joinConstantFlags = 0;
    joinVariableFlags = 0;
    joinVersion = -1;
    isJoinLost = 0;
    arbitration = nullptr;
    heldLeaveCount = 0;
    isJoinForced = 0;
    localPlayers = 0;
    totalPlayers = 0;
    heldSlotId = 0;
    lastHeldSlotId = 0;
    session = nullptr;
    nextMatchNumber = 1;
    isLeaving = 0;
    joinRefusal = 12;
    usesPeerNetwork = 0;
    mode = 0;
    isLeaveWanted = 0;
    wantedLeaveReason = 0;
    mustLeave = 0;
    pendingLeaveReason = 0;
    leaveReason = 0;
    state = 0;
    stateTime = 0.0f;
    joinNumber = 0;
    checkValue = 0;
    isMatchOver = 0;
    mustReportLinks = 0;
    localActiveCount = 0;
    activeLinkCount = 0;
    nextMachineKey = 1;
    localMachine = nullptr;
    clock.party = this;
    clock.isSynced = 0;
    machineCodec = nullptr;
    objectCodec = nullptr;
    machineFieldDescs = nullptr;
    dirtyFields = nullptr;
    globalObject = nullptr;
    this->name = name;
    netObjects = new PartyNetObjects(this);
    for (int32_t user = 0; user < 4; ++user)
    {
        friendsEnumerators[user] = nullptr;
        friendLists[user] = nullptr;
    }
    const float now = SystemClock_GetInstance()->GetSeconds();
    createTime = now;
    stateTime = now;
    g_parties.push_back(this);
    if (!partyId)
        inviteListener = platform::CreateNotificationListener(2);
}

// 0x82687A90 is the deleting form: the destructor and Mem_Free.
// 0x82687AE8
MultiplayerSession::~MultiplayerSession()
{
    delete netObjects;
    netObjects = nullptr;
}

// 0x82687CA0. The library call at 0x82C0B3C8 that takes xboxParty once the listener is made has no PC use.
void MultiplayerSession::Initialise()
{
    if (isInitialised == 1)
        return;
    isInitialised = 1;
    broadcastId = Network_GetOrAddBroadcastPeer();
    freePeerSlots.resize(16);
    for (uint32_t slot = 0; slot < 16; ++slot)
        freePeerSlots[slot] = slot;
    MultiplayerSession_SetUpNetObjects(this);
    std::memset(xboxParty, 0, sizeof(xboxParty));
    xboxPartyListener = platform::CreateNotificationListener(128);
    if (xboxPartyListener)
        MultiplayerSession_DrainXboxPartyNotifications(this);
    MultiplayerSession_Update(this, 0.1f);
}

// 0x826B0E88
void MultiplayerSession_SetUpNetObjects(MultiplayerSession* party)
{
    party->AddNetObjectClasses();
    PartyNetObjects* const objects = party->netObjects;
    const size_t classes = objects->classes.size();
    objects->objectsByClass.resize(classes);
    objects->localObjectsByClass.resize(classes);
    party->machineCodec = new MachineFieldCodec();
    party->objectCodec = new ObjectFieldCodec();
    party->machineCodec->PrepareFieldDescs(party);
    party->objectCodec->PrepareFieldDescs(party);
}

// 0x826939A0
MultiplayerObject* MultiplayerSession::CreatePlayer(Profile* player, bool usesPrivateSlot)
{
    void* const block = Mem_Alloc(sizeof(PlayerNetObject));
    return block ? new (block) PlayerNetObject(this, player, usesPrivateSlot) : nullptr;
}

// 0x8269E6E8
void MultiplayerSession::MakeGlobalObject()
{
    void* const block = Mem_Alloc(sizeof(PartyGlobalObject));
    if (!block)
        return;
    globalObject = new (block) PartyGlobalObject(this);
}

// 0x826886F0
void MultiplayerSession::MakeMachineFieldDescs()
{
    machineFieldDescs = new MachineNetFieldDescs();
}

// 0x8235D098
NetFieldBlockDesc* MultiplayerSession::GetMachineFieldDescs()
{
    return machineFieldDescs;
}

// 0x82688750
void MultiplayerSession::MakeMachineFields(NetMachine* machine)
{
    machine->fields = new NetMachineFields(machine->party);
}

// 0x826881C8
void MultiplayerSession::OnPacketSent(int32_t peer, BitStream*, bool acked)
{
    NetMachine* const machine = MultiplayerSession_FindMachineByPeer(this, peer);
    if (!machine)
        return;
    const float now = SystemClock_GetInstance()->GetSeconds();
    machine->lastReportTime = now;
    if (acked)
        machine->lastAckTime = now;
}

// 0x82688230
void MultiplayerSession::OnPacketReceived(int32_t from, int32_t origin, BitStream*)
{
    if (NetMachine* const machine = MultiplayerSession_FindMachineByPeer(this, from))
        machine->lastHeardTime = SystemClock_GetInstance()->GetSeconds();
    if (origin == from || origin == -1)
        return;
    if (NetMachine* const machine = MultiplayerSession_FindMachineByPeer(this, origin))
        machine->lastHeardTime = SystemClock_GetInstance()->GetSeconds();
}
