#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "core/bit_stream.h"
#include "core/system_clock.h"
#include "game/huffman.h"
#include "game/live_session.h"
#include "game/multiplayer.h"
#include "game/net_message.h"
#include "game/network.h"

namespace
{
constexpr int32_t kJoinReplyMsgType = 5;
constexpr uint32_t kMaxMachineKey = 0xFFFF;
constexpr int32_t kMaxHeldId = 15;
constexpr int32_t kJoinResendMilliseconds = 1000;
constexpr int32_t kNameBufferSize = 256;
constexpr int32_t kLinkActive = 1;
constexpr int32_t kLinkLeft = 2;

// The party's connection states.
constexpr int32_t kStateToOwner = 2;   // CONNECTION_STATE_FULL_CONNECTING_TO_OWNER
constexpr int32_t kStateToOthers = 3;  // CONNECTION_STATE_FULL_CONNECTING_TO_OTHERS
constexpr int32_t kStateConnected = 5; // CONNECTION_STATE_FULL_CONNECTED
constexpr int32_t kLeaveRefused = 16;  // the leave reason of a refused join

// JoinReplyMsg_c's responses.
constexpr int32_t kResponseSuccessful = 0;
constexpr int32_t kResponseFull = 2;
constexpr int32_t kResponseFlagsMismatch = 8;
constexpr int32_t kResponseAfterArbitration = 11;
// off_82D89524. A response past 11 reads on into the connection state names after it, as on the Xbox.
const char* const kJoinResponses[16] = {
    "JOIN_RESPONSE_TYPE_SUCCESSFUL",
    "JOIN_RESPONSE_TYPE_GENERIC_NO",
    "JOIN_RESPONSE_TYPE_FULL",
    "JOIN_RESPONSE_TYPE_DONT_LIKE_YOU",
    "JOIN_RESPONSE_TYPE_CHEATER_BANNED",
    "JOIN_RESPONSE_TYPE_TOO_GOOD",
    "JOIN_RESPONSE_TYPE_TOO_POOR",
    "JOIN_RESPONSE_TYPE_GAME_REJECTION",
    "JOIN_RESPONSE_TYPE_GAMEFLAGS_MISMATCH",
    "JOIN_RESPONSE_TYPE_BAD_VERSION",
    "JOIN_RESPONSE_TYPE_DIFFERENT_USER_CREATED_CONTENT",
    "JOIN_RESPONSE_TYPE_CANT_JOIN_AFTER_ARBITRATION",
    "CONNECTION_STATE_FULL_NONE",
    "CONNECTION_STATE_FULL_CREATING_SESSION_OBJECT",
    "CONNECTION_STATE_FULL_CONNECTING_TO_OWNER",
    "CONNECTION_STATE_FULL_CONNECTING_TO_OTHERS",
};

// MachineKeysMsg's types.
constexpr int32_t kRequestAll = 0;
constexpr int32_t kReplyAll = 1;
constexpr int32_t kRequestSingle = 2;
const char* const kMachineQueryTypes[3] = {"Request all", "Reply all", "Request single"};

constexpr int32_t kReplyDoesntExist = 1; // SyncMachinesMsg_c's SMM_REPLY_SINGLE_REMOTE_DOESNT_EXIST

float Now()
{
    return SystemClock_GetInstance()->GetSeconds();
}

bool IsLocalHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

void Send(MultiplayerSession* party, PartyMessage* message, int32_t peer)
{
    Common_util_823DF0A0(message, -1);
    Common_util_8269B890(party, message, peer);
}
} // namespace

// 0x82690360
RemoteNetMachine::RemoteNetMachine(MultiplayerSession* party, int32_t peer, uint32_t slot, int32_t key, const uint8_t* address,
                             int32_t players, const std::string& name)
    : NetMachine(party, peer, slot, key, players, name)
{
    std::memcpy(this->address, address, sizeof(this->address));
    linkState = 0;
    isConnectionOk = 0;
    wasQueried = 0;
    fieldsSentTime = 0.0f;
    isReachable = 0;
    hasMachineStatuses = 0;
    load = 0;
    lastReconnectTime = 0.0f;
    pickCount = 0;
    lastQueryReplyTime = 0.0f;
    isTimeoutHandled = 0;
    awaitsActivation = 0;
    isLossReported = 0;
    isReconnecting = 0;
    reconnectTries = 0;
    lastPingTime = 0;
    party->links.insert({static_cast<uint32_t>(this->key), this});
    linkStateTime = Now();
    JoinMsg_util_82690978(this, false);
}

// 0x826B6610
bool JoinMsg_c_vf27_helper_826B6610(const SessionArbitration* object)
{
    return object->state == 9;
}

// 0x82694E80. The Xbox copies the address from null when the peer is gone.
void JoinMsg_c_vf27_helper(MultiplayerSession* party, int32_t peer, int32_t localPlayers, int32_t totalPlayers,
                           int32_t slotId, uint64_t joinNumber, uint8_t constantFlags, uint8_t variableFlags,
                           const std::string* name, uint8_t isForced)
{
    if (!IsLocalHost(party) || party->state != kStateConnected)
        return;
    if (Common_util_8268C338(party, peer) || party->isMatchOver)
        return;
    JoinMsg_util_82695660(party);

    // The slots held under the joiner's id go, one per player it brings.
    if (slotId)
    {
        int32_t remaining = localPlayers;
        for (auto it = party->heldSlots.begin(); remaining && it != party->heldSlots.end();)
        {
            if (it->id == slotId)
            {
                --remaining;
                it = party->heldSlots.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    const auto held = static_cast<int32_t>(party->heldSlots.size());
    const uint32_t slots = party->slots.publicSlots + party->slots.privateSlots;
    int32_t response;
    if (slots < static_cast<uint32_t>(Common_util_8268CDE8(party) + totalPlayers))
        response = kResponseFull;
    else if (constantFlags != party->session->constantFlags)
        response = kResponseFlagsMismatch;
    else if (JoinMsg_util_826B65B0(party->arbitration) || JoinMsg_c_vf27_helper_826B6610(party->arbitration))
        response = kResponseAfterArbitration;
    else
        response = party->vf9(Common_util_8268CDE8(party), localPlayers, totalPlayers, held, isForced, constantFlags,
                              variableFlags);

    const auto key = static_cast<uint32_t>(party->nextMachineKey);
    if (static_cast<uint32_t>(++party->nextMachineKey) > kMaxMachineKey)
        party->nextMachineKey = 1;
    if (Common_util_8268C3F0(party, key))
    {
        party->peersToRemove.push_back(static_cast<uint32_t>(peer));
        return;
    }
    const uint32_t slot = JoinMsg_util_826883D0(party);
    if (Common_util_8268C498(party, slot))
    {
        party->peersToRemove.push_back(static_cast<uint32_t>(peer));
        return;
    }
    NetPeer* const netPeer = Network_FindPeer(static_cast<uint32_t>(peer));
    const auto* const address = netPeer ? reinterpret_cast<const uint8_t*>(&netPeer->xnAddress) : nullptr;
    NetMachine* const link =
        new RemoteNetMachine(party, peer, slot, static_cast<int32_t>(key), address, localPlayers, *name);

    JoinReplyMsg_c* reply;
    if (response != kResponseSuccessful)
    {
        reply = new JoinReplyMsg_c(joinNumber, response, 0, 0xFFFFFFFF, -1, -1, 0xFFFFFFFF, -1,
                                   JoinReplyMsg_util_8268D558(), party);
        if (link->linkState == kLinkActive)
            link->vf8();
        else
            Common_util_82677560(link->party, link);
        link->linkState = kLinkLeft;
        link->linkStateTime = Now();
    }
    else
    {
        // The joiner's players on other machines get slots held under a new id.
        int32_t heldId = 0;
        if (totalPlayers != localPlayers)
        {
            if (++party->lastHeldSlotId > kMaxHeldId)
                party->lastHeldSlotId = 1;
            heldId = party->lastHeldSlotId;
            const float now = Now();
            for (auto count = static_cast<uint32_t>(totalPlayers - localPlayers); count; --count)
                party->heldSlots.push_back({heldId, now});
        }
        const NetMachine* const local = party->localMachine;
        reply = new JoinReplyMsg_c(joinNumber, kResponseSuccessful, heldId, local->peerSlot, local->key, local->playerCount,
                                   link->peerSlot, link->key, JoinReplyMsg_util_8268D558(), party);
    }
    Common_util_823DF0A0(reply, kJoinResendMilliseconds);
    Common_util_8269B890(party, reply, peer);
}

// 0x8268F2B0
JoinerObjectList::JoinerObjectList(uint16_t slot, MultiplayerSession* party) : peerSlot(slot)
{
    for (const auto& [key, object] : party->netObjects->objects)
    {
        if (object->key.machineSlot == slot)
            entries.push_back({object->key.classId, object->key.index});
    }
}

// 0x8268F1A8
void JoinReplyMsg_c_vf20_helper(const JoinerObjectList* objects, MultiplayerSession* party, BitStream* stream)
{
    BitStream_WriteBits(stream, objects->peerSlot, 4);
    uint32_t last = 0xFFFFFFFF;
    for (size_t i = 0; i < objects->entries.size(); ++i)
    {
        BitStream_WriteBits(stream, 1, 1);
        const JoinerObjectList::Entry& entry = objects->entries.at(i);
        bool changed = true;
        if (i)
        {
            changed = entry.classId != last;
            BitStream_WriteBits(stream, changed, 1);
        }
        if (changed)
            JoinReplyMsg_util_8268EF30(entry.classId, stream);
        last = entry.classId;
        BitStream_WriteBits(stream, entry.objectId, party->netObjects->classes.at(last).idBits);
    }
    BitStream_WriteBits(stream, 0, 1);
}

// 0x8268F010
void JoinReplyMsg_c_vf21_helper(JoinerObjectList* objects, MultiplayerSession* party, BitStream* stream)
{
    objects->peerSlot = static_cast<uint16_t>(BitStream_ReadBitsOrZero(stream, 4));
    uint16_t classId = 0xFFFF;
    while (BitStream_ReadBitsOrZero(stream, 1))
    {
        if (objects->entries.empty() || BitStream_ReadBitsOrZero(stream, 1))
        {
            HuffmanTree* const tree = &g_currentNetworkSettings->classCode;
            const auto* const leaf = static_cast<HuffmanLeaf*>(HuffmanTree_DecodeSymbol(tree, tree->root, stream));
            static_cast<void>(tree->leaves.at(leaf->symbol));
            classId = static_cast<uint16_t>(leaf->symbol);
        }
        const int32_t bits = party->netObjects->classes.at(classId).idBits;
        objects->entries.push_back({classId, static_cast<uint16_t>(BitStream_ReadBitsOrZero(stream, bits))});
    }
}

// 0x826BC5F0
JoinReplyMsg_c::JoinReplyMsg_c(uint64_t joinNumber, int32_t response, int32_t slotId, uint32_t hostSlot,
                               int32_t hostKey, int32_t hostPlayers, uint32_t joinerSlot, int32_t joinerKey,
                               const std::string& name, MultiplayerSession* party)
    : hostSlot(hostSlot), hostKey(hostKey), hostPlayers(hostPlayers), joinerSlot(joinerSlot), joinerKey(joinerKey), response(response),
      joinNumber(joinNumber), heldSlotId(slotId), hostName(name), joinerObjects(static_cast<uint16_t>(joinerSlot), party)
{
}

// 0x826BBF08
// 0x826BBFB0 is its deleting form.
JoinReplyMsg_c::~JoinReplyMsg_c() = default;

// 0x826BC6E0
int32_t JoinReplyMsg_c::vf1()
{
    return kJoinReplyMsgType;
}

// 0x826BC2C8
void JoinReplyMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(response), 4);
    BitStream_WriteBytes(stream, &joinNumber, sizeof(joinNumber));
    if (response == kResponseSuccessful)
    {
        const bool held = heldSlotId != 0;
        BitStream_WriteBits(stream, held, 1);
        if (held)
            BitStream_WriteBits(stream, static_cast<uint32_t>(heldSlotId), 4);
        BitStream_WriteBits(stream, hostSlot, 4);
        BitStream_WriteBits(stream, static_cast<uint32_t>(hostKey), 16);
        const bool more = static_cast<uint32_t>(hostPlayers) > 1;
        BitStream_WriteBits(stream, more, 1);
        if (more)
            BitStream_WriteBits(stream, static_cast<uint32_t>(hostPlayers - 1), 2);
        BitStream_WriteBits(stream, joinerSlot, 4);
        BitStream_WriteBits(stream, static_cast<uint32_t>(joinerKey), 16);
        JoinReplyMsg_c_vf20_helper(&joinerObjects, party, stream);
    }
    const bool named = !hostName.empty();
    BitStream_WriteBits(stream, named, 1);
    if (named)
        BitStream_WriteCString(stream, hostName.c_str());
}

// 0x826BC008
void JoinReplyMsg_c::vf21(BitStream* stream)
{
    response = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4));
    BitStream_ReadBytes(stream, &joinNumber, sizeof(joinNumber));
    if (response == kResponseSuccessful)
    {
        heldSlotId = BitStream_ReadBool(stream) ? static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 4)) : 0;
        hostSlot = BitStream_ReadBitsOrZero(stream, 4);
        hostKey = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
        hostPlayers = BitStream_ReadBool(stream) ? static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2)) + 1 : 1;
        joinerSlot = BitStream_ReadBitsOrZero(stream, 4);
        joinerKey = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16));
        JoinReplyMsg_c_vf21_helper(&joinerObjects, party, stream);
    }
    if (BitStream_ReadBitsOrZero(stream, 1))
    {
        char name[kNameBufferSize];
        BitStream_ReadCString(stream, name);
        hostName.assign(name);
    }
}

// 0x826BC438
std::string JoinReplyMsg_c::vf24(int32_t)
{
    std::ostringstream text;
    text << "JoinReplyMsg_c - response {" << kJoinResponses[response] << "}, join number {" << joinNumber;
    if (response == kResponseSuccessful)
    {
        text << "}, owner SID {" << static_cast<long>(hostSlot) << "}, owner UID {" << static_cast<long>(hostKey)
             << "}, owner NumPlayers {" << static_cast<unsigned long>(hostPlayers) << "}, added SID {"
             << static_cast<long>(joinerSlot) << "}, added UID {" << static_cast<long>(joinerKey);
    }
    text << "}, name {" << hostName << "}";
    return text.str();
}

// 0x826BC580
bool JoinReplyMsg_c::vf27()
{
    JoinReplyMsg_c_vf27_helper(party, joinNumber, response, heldSlotId, hostSlot, hostKey, hostPlayers, joinerSlot, joinerKey, &hostName, &joinerObjects);
    return true;
}

// 0x82695410
void JoinReplyMsg_c_vf27_helper(MultiplayerSession* party, uint64_t joinNumber, int32_t response, int32_t slotId,
                                uint32_t hostSlot, int32_t hostKey, int32_t hostPlayers, uint32_t joinerSlot,
                                int32_t joinerKey, const std::string* name, const JoinerObjectList* objects)
{
    if (party->state != kStateToOwner || party->joinNumber != joinNumber)
        return;
    if (response != kResponseSuccessful)
    {
        party->joinRefusal = response;
        party->mustLeave = 1;
        party->pendingLeaveReason = kLeaveRefused;
        party->localPlayers = 0;
        return;
    }

    party->heldSlotId = slotId;
    const int32_t peer = JoinReplyMsg_util();
    JoinReplyMsg_util_82688498(party, joinerSlot);
    new LocalNetMachine(party, peer, joinerSlot, joinerKey, party->localPlayers, JoinReplyMsg_util_8268D558());

    NetMachine* const host = Common_util_8268C6B8(party);
    JoinReplyMsg_util_82688498(party, hostSlot);
    host->peerSlot = hostSlot;
    JoinReplyMsg_c_vf27_helper_8268CBD8(host->party, host, hostKey);
    host->key = hostKey;
    host->playerCount = hostPlayers;
    host->name = *name;
    host->vf3()->isReachable = 1;

    party->awaitedKeys.clear();
    party->mustReportLinks = 0;
    Common_util_8268C098(party, kStateToOthers);
    JoinReplyMsg_util_8269ED90(&party->clock, false);
    Send(party, new MachineKeysMsg(kRequestAll), Common_util_8268C608(host));
    for (const JoinerObjectList::Entry& entry : objects->entries)
        JoinReplyMsg_c_vf27_helper_826806D8(party->netObjects, entry.classId, entry.objectId);
    party->localPlayers = 0;
}

// 0x8268CBD8
void JoinReplyMsg_c_vf27_helper_8268CBD8(MultiplayerSession* party, NetMachine* machine, int32_t key)
{
    const auto from = static_cast<uint32_t>(machine->key);
    const auto to = static_cast<uint32_t>(key);
    if (party->activeMachines.erase(from))
        party->activeMachines.insert({to, machine});
    if (party->machines.erase(from))
        party->machines.insert({to, machine});
    if (party->activeLinks.erase(from))
        party->activeLinks.insert({to, machine->vf3()});
    if (party->links.erase(from))
        party->links.insert({to, machine->vf3()});
}

// 0x826806D8
void JoinReplyMsg_c_vf27_helper_826806D8(PartyNetObjects* objects, uint16_t classId, uint16_t id)
{
    std::deque<uint16_t>& ids = objects->freeIds.at(classId);
    const auto it = std::find(ids.begin(), ids.end(), id);
    if (it != ids.end())
        ids.erase(it);
}

// 0x826BD2B8
MachineKeysMsg::~MachineKeysMsg() = default;

// 0x826BCC98, shared
int32_t MachineKeysMsg::vf1()
{
    return 9;
}

// 0x826BCCA0
void MachineKeysMsg::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(requestType), 2);
    if (requestType == kReplyAll)
    {
        for (const int32_t key : machineKeys)
        {
            BitStream_WriteBits(stream, 1, 1);
            BitStream_WriteBits(stream, static_cast<uint32_t>(key), 16);
        }
        BitStream_WriteBits(stream, 0, 1);
    }
    else if (requestType == kRequestSingle)
    {
        BitStream_WriteBits(stream, static_cast<uint32_t>(machineKeys.at(0)), 16);
    }
}

// 0x826BCDF8
void MachineKeysMsg::vf21(BitStream* stream)
{
    requestType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2));
    if (requestType == kReplyAll)
    {
        while (BitStream_ReadBitsOrZero(stream, 1))
            machineKeys.push_back(static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16)));
    }
    else if (requestType == kRequestSingle)
    {
        machineKeys.push_back(static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 16)));
    }
}

// 0x826BCF58
std::string MachineKeysMsg::vf24(int32_t)
{
    std::ostringstream text;
    if (static_cast<uint32_t>(requestType) < std::size(kMachineQueryTypes))
        text << kMachineQueryTypes[requestType];
    if (machineKeys.empty())
    {
        text << " [empty]";
        return text.str();
    }
    text << " {";
    for (size_t i = 0; i < machineKeys.size(); ++i)
    {
        text << static_cast<long>(machineKeys[i]);
        if (i + 1 != machineKeys.size())
            text << ", ";
    }
    return text.str();
}

// 0x826BC6E8
bool MachineKeysMsg::vf27()
{
    FnTable82166658_27_helper(party, peer, requestType, &machineKeys);
    return true;
}

// 0x826BC720. For type 2 the Xbox reads the asker's machine without checking there is one.
void FnTable82166658_27_helper(MultiplayerSession* party, int32_t peer, int32_t type, const std::vector<int32_t>* keys)
{
    if (type == kRequestAll)
    {
        if (!IsLocalHost(party))
            return;
        auto* const reply = new MachineKeysMsg(kReplyAll);
        for (const auto& [key, link] : party->links)
        {
            if (link->linkState != kLinkLeft && link->peerId != peer)
                reply->machineKeys.push_back(link->key);
        }
        Send(party, reply, peer);
        Common_util_826BA380(party, peer);
    }
    else if (type == kReplyAll)
    {
        // The joiner waits on each machine the host listed, asking the host to introduce them.
        if (party->state != kStateToOthers || party->mustReportLinks)
            return;
        party->awaitedKeys = *keys;
        party->mustReportLinks = 1;
        for (const int32_t key : *keys)
        {
            auto* const request = new MachineKeysMsg(kRequestSingle);
            request->machineKeys.push_back(key);
            Send(party, request, peer);
        }
    }
    else if (type == kRequestSingle)
    {
        const int32_t key = keys->at(0);
        NetMachine* const machine = Common_util_8268C3F0(party, static_cast<uint32_t>(key));
        NetMachine* const asker = Common_util_8268C338(party, peer)->vf3();
        if (machine)
        {
            Send(party, new SyncMachinesMsg_c(machine->vf3()), Common_util_8268C608(asker));
            Send(party, new SyncMachinesMsg_c(asker), Common_util_8268C608(machine));
        }
        else
        {
            auto* const reply = new SyncMachinesMsg_c;
            reply->syncType = kReplyDoesntExist;
            reply->machineKey = static_cast<uint32_t>(key);
            Send(party, reply, peer);
        }
    }
}
