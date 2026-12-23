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

// 0x82687CA0. The library call at 0x82C0B3C8 that takes listedFriends once the listener is made has no PC use.
void MultiplayerSession::vf0()
{
    if (isInitialised == 1)
        return;
    isInitialised = 1;
    broadcastId = SharedVf0_helper_8266B0E0();
    freePeerSlots.resize(16);
    for (uint32_t slot = 0; slot < 16; ++slot)
        freePeerSlots[slot] = slot;
    SharedVf0_helper_826B0E88(this);
    std::memset(listedFriends, 0, sizeof(listedFriends));
    friendsListener = platform::CreateNotificationListener(128);
    if (friendsListener)
        SharedVf0_util_826ADAA8(this);
    SharedVf0_util(this, 0.1f);
}

// 0x826B0E88
void SharedVf0_helper_826B0E88(MultiplayerSession* party)
{
    party->vf20();
    PartyNetObjects* const objects = party->netObjects;
    const size_t classes = objects->classes.size();
    objects->objectsByClass.resize(classes);
    objects->localObjectsByClass.resize(classes);
    party->machineCodec = new MachineFieldCodec();
    party->objectCodec = new ObjectFieldCodec();
    party->machineCodec->vf1(party);
    party->objectCodec->vf1(party);
}

// 0x826939A0
MultiplayerObject* MultiplayerSession::vf2(Profile* player, bool usesPrivateSlot)
{
    void* const block = Mem_Alloc(sizeof(PlayerNetObject));
    return block ? new (block) PlayerNetObject(this, player, usesPrivateSlot) : nullptr;
}

// 0x8269E6E8
void MultiplayerSession::vf19()
{
    void* const block = Mem_Alloc(sizeof(PartyGlobalObject));
    if (!block)
        return;
    globalObject = new (block) PartyGlobalObject(this);
}

// 0x826886F0
void MultiplayerSession::vf16()
{
    machineFieldDescs = new MachineNetFieldDescs();
}

// 0x8235D098
NetFieldBlockDesc* MultiplayerSession::vf17()
{
    return machineFieldDescs;
}

// 0x82688750
void MultiplayerSession::vf18(NetMachine* machine)
{
    machine->fields = new NetMachineFields(machine->party);
}

// 0x826881C8
void MultiplayerSession::vf21(int32_t peer, BitStream*, bool acked)
{
    NetMachine* const machine = Common_util_8268C338(this, peer);
    if (!machine)
        return;
    const float now = SystemClock_GetInstance()->GetSeconds();
    machine->lastReportTime = now;
    if (acked)
        machine->lastAckTime = now;
}

// 0x82688230
void MultiplayerSession::vf22(int32_t from, int32_t origin, BitStream*)
{
    if (NetMachine* const machine = Common_util_8268C338(this, from))
        machine->lastHeardTime = SystemClock_GetInstance()->GetSeconds();
    if (origin == from || origin == -1)
        return;
    if (NetMachine* const machine = Common_util_8268C338(this, origin))
        machine->lastHeardTime = SystemClock_GetInstance()->GetSeconds();
}
