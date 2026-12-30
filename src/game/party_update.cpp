#include <algorithm>
#include <cstring>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <string>

#include "core/bit_stream.h"
#include "core/system_clock.h"
#include "game/live_search.h"
#include "game/live_session.h"
#include "game/mp_prompts.h"
#include "game/multiplayer.h"
#include "game/network.h"
#include "game/replay_saving.h"
#include "game/ui.h"
#include "libraries/xam.h"
#include "libraries/xnet.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kConnected = 5;           // CONNECTION_STATE_FULL_CONNECTED
constexpr int32_t kLinkActive = 1;
constexpr int32_t kLinkLeft = 2;
constexpr int32_t kLeaveReplyAckTimeout = 9; // LEAVE_REPLY_ACK
constexpr int32_t kMigrationFailedReason = 9;
constexpr int32_t kConnectionLost = 3;      // XNET_CONNECT_STATUS_LOST
constexpr uint32_t kResyncMilliseconds = 900000;
constexpr uint32_t kUserCount = 4;
constexpr uint32_t kInviteAccepted = 0x02000002; // XN_LIVE_INVITE_ACCEPTED
constexpr uint32_t kErrorIoIncomplete = 996;
constexpr uint32_t kRecentMilliseconds = 5000;
constexpr float kDeletedObjectSeconds = 10.0f;

// SyncMachinesMsg_c's types.
constexpr int32_t kReplySingleRemote = 0;
constexpr int32_t kReplyDoesntExist = 1;
constexpr int32_t kActivateMachine = 3;
const char* const kSyncMachinesTypes[4] = {"SMM_REPLY_SINGLE_REMOTE", "SMM_REPLY_SINGLE_REMOTE_DOESNT_EXIST",
                                           "SMM_CONNECTION_OK", "SMM_ACTIVATE_MACHINE"}; // off_82D89210
constexpr int32_t kNameBufferSize = 256;

bool IsLocalHost(const MultiplayerSession* party)
{
    return party->localMachine && party->localMachine->isHost;
}

// PartyMover's states and the steps of a move.
constexpr int32_t kFollowIdle = 0;
constexpr int32_t kFollowMoving = 1;
constexpr int32_t kFollowMoved = 2;
constexpr int32_t kFollowOff = 3;
constexpr int32_t kStepNone = 0;
constexpr int32_t kStepPost = 1;      // the host writes the move field
constexpr int32_t kStepGather = 2;    // it waits for the machines to join the match
constexpr int32_t kStepSent = 3;      // it waits for the go to reach every machine
constexpr int32_t kStepJoin = 4;      // another machine joins the match
constexpr int32_t kStepJoining = 5;
constexpr int32_t kStepJoined = 6;
constexpr int32_t kStepLeave = 7;
constexpr uint32_t kMovePending = 3; // the move field's values
constexpr uint32_t kMoveGo = 4;
constexpr int32_t kFollowAnswerYes = 0; // MultiplayerSession::vf13
constexpr int32_t kFollowAnswerNo = 1;
constexpr int32_t kModeSystemLink = 1;
constexpr int32_t kModeLive = 2;
constexpr int32_t kStateRemoving = 6; // CONNECTION_STATE_FULL_REMOVING_REMOTES
constexpr int32_t kStateDeleting = 7; // CONNECTION_STATE_FULL_DELETING_SESSION_OBJECT

bool IsMovePending(NetField* field)
{
    return field && NetField64_ReadField(field, kMovePending);
}

// The move in the field is for the session follower has.
bool IsMoveForSession(const PartyMover* block)
{
    XnAddr host{};
    XnKid id{};
    XnKey key{};
    uint32_t heldSlotId = 0;
    bool live = false;
    MatchSlots slots;
    uint8_t constantFlags = 0;
    bool force = false;
    uint32_t gameMode = 0;
    bool rankedMatch = false;
    bool socialMatch = false;
    SharedVf0_util_824CEF98(block->moveField, &host, &id, &key, &heldSlotId, &live, &slots, &constantFlags, &force, &gameMode, &rankedMatch,
                            &socialMatch);
    return std::memcmp(id.bytes, block->follower->session->sessionInfo.sessionId.bytes, sizeof(id.bytes)) == 0;
}
} // namespace

// 0x82D89310. The first four were 4.5, 6, 7 and 12, which every Xbox kept to; a slow PC can be quiet for longer while
// it loads a world.
const PartyTimeout kPartyTimeouts[11] = {
    {0, 15.0f, 0, "GENERAL_MACHINE_IF_OWNER_OR_TIMEOUT_TO_OWNER_TRY_REGEN"},
    {1, 20.0f, 0, "GENERAL_MACHINE_IF_OWNER"},
    {2, 21.0f, 0, "GENERAL_MACHINE_IF_NOT_OWNER_TRY_REROUTE_AND_REGEN"},
    {3, 30.0f, 0, "GENERAL_MACHINE_IF_NOT_OWNER"},
    {4, 5.0f, 1, "JOIN_NO_REPLY"},
    {5, 11.0f, 0, "JOIN_OTHERS"},
    {6, 0.8f, 1, "MATCH_RESULT_SYSLINK"},
    {7, 120.0f, 1, "MATCH_RESULT_LIVE"},
    {8, 5.0f, 0, "WAIT_FOR_GLOBAL_OBJ"},
    {9, 0.4f, 1, "LEAVE_REPLY_ACK"},
    {10, 2.0f, 1, "LEAVE_REQUEST"},
};

// 0x826A2C50
float SharedVf0_util_helper_826A2C50(int32_t kind)
{
    const PartyTimeout& timeout = kPartyTimeouts[kind];
    return timeout.isUnscaled ? timeout.seconds : g_timeoutScale * timeout.seconds;
}

// 0x826ADAA8. Notification 0x0E040002 hands listedFriends to the XDK library at 0x82C0B3C8, which the PC has no
// use for.
void SharedVf0_util_826ADAA8(MultiplayerSession* party)
{
    if (!party->friendsListener)
        return;
    uint32_t id = 0;
    uintptr_t param = 0;
    while (platform::NotifyGetNext(party->friendsListener, 0, &id, &param))
    {
    }
}

// 0x82257DF8
void SharedVf0_util_helper_82257DF8(MultiplayerSession* party, float now)
{
    party->deletedObjects.remove_if(
        [now](const DeletedNetObject& entry) { return !(now - entry.time <= kDeletedObjectSeconds); });
}

// 0x822527D8
void SharedVf0_util_helper_822527D8(MultiplayerSession* party)
{
    if (party->inviteListener)
    {
        uint32_t id = 0;
        uintptr_t user = static_cast<uintptr_t>(-1);
        while (platform::NotifyGetNext(party->inviteListener, kInviteAccepted, &id, &user))
        {
            if (user >= kUserCount)
                continue;
            XInviteInfo info{};
            if (SharedVf0_util_helper_82A04058(static_cast<uint32_t>(user), &info))
                continue;
            if (party->isJoinPending)
                Class8214D970_util_826ABB00(party);
            party->isJoinPending = 1;
            party->joinSession = info.sessionInfo;
            party->joinUser = static_cast<int32_t>(user);
            party->forcesJoin = info.fromGameInvite != 0;
        }
    }

    for (auto it = party->pendingInvites.begin(); it != party->pendingInvites.end();)
    {
        InviteSendCall* const invite = *it;
        if (invite->isRunning == 1 && invite->overlapped.state != kErrorIoPending)
        {
            invite->isRunning = 0;
            uint32_t result = 0;
            XGetOverlappedResult(&invite->overlapped, &result, true);
            if (result == kErrorIoIncomplete)
                invite->isRunning = 1;
        }
        if (invite->isRunning)
        {
            ++it;
            continue;
        }
        it = party->pendingInvites.erase(it);
        delete invite;
    }

    if (party->inviteTimes.empty())
        return;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    for (auto it = party->inviteTimes.begin(); it != party->inviteTimes.end();)
    {
        if (static_cast<uint32_t>(now) - static_cast<uint32_t>(it->second) < kRecentMilliseconds)
            ++it;
        else
            it = party->inviteTimes.erase(it);
    }
}

// 0x82246EE8
void SharedVf0_util(MultiplayerSession* party, float step)
{
    party->isUpdating = 1;
    const float now = SystemClock_GetInstance()->GetSeconds();
    if (party->mustLeave)
    {
        party->mustLeave = 0;
        SharedVf0_shared_82691AB0(party, party->pendingLeaveReason);
    }

    for (const uint32_t peer : party->peersToRemove)
    {
        if (g_netPeers.find(peer) != g_netPeers.end())
            Network_RemovePeer(peer);
    }
    party->peersToRemove.clear();

    SharedVf0_util_helper_821D09B0(party);
    for (NetVoiceRoute* const route : party->voiceRoutes)
        SharedVf0_util_helper(route);
    if (party->arbitration)
        SharedVf0_util_helper_826BD328(party->arbitration);
    SharedVf0_util_826ADAA8(party);

    for (uint32_t user = 0; user < kUserCount; ++user)
    {
        FriendsEnumerator* const enumerator = party->friendsEnumerators[user];
        if (!enumerator)
            continue;
        FriendsEnumerator_Poll(enumerator);
        if (!enumerator->isDone)
            continue;
        delete party->friendLists[user];
        party->friendLists[user] = new FriendList(enumerator->friends);
        delete enumerator;
        party->friendsEnumerators[user] = nullptr;
    }

    if (party->session)
        party->session->vf1();
    SharedVf0_util_helper_8224C098(party);

    // Once synced, a client asks the host for its clock again every 15 minutes.
    PartyClock& clock = party->clock;
    if (clock.isSynced && clock.party->state == kConnected && !IsLocalHost(clock.party))
    {
        const uint64_t milliseconds = SystemClock_GetInstance()->GetMilliseconds();
        if (static_cast<uint32_t>(milliseconds) - static_cast<uint32_t>(clock.lastAskTime) > kResyncMilliseconds)
            JoinReplyMsg_util_8269ED90(&clock, false);
    }

    SharedVf0_util_helper_82258F80(SharedVf0_util_82252B38(), party);
    SharedVf0_util_helper_82257DF8(party, now);
    SharedVf0_util_helper_822527D8(party);
    if (NetMachine* const local = party->localMachine; local && local->state == 1)
    {
        if (SharedVf0_util_helper_826958D8(local->hostMigration))
            SharedVf0_shared_82691AB0(party, kMigrationFailedReason);
    }

    // The host drops a machine whose link left once its peer is lost or the leave ack timed out, and activates one
    // whose connections are ok, telling every link.
    for (auto it = party->machines.begin(); it != party->machines.end();)
    {
        NetMachine* const machine = it->second;
        ++it;
        machine->vf6(step);
        if (!party->localMachine)
            continue;
        NetMachine* const link = machine->vf3();
        if (!link || !party->localMachine->isHost)
            continue;
        if (link->linkState == kLinkLeft)
        {
            const int32_t peer = Common_util_8268C608(link);
            bool drop = peer == -1;
            if (!drop)
            {
                link->vf4();
                drop = NetDll_XNetGetConnectStatus_thunk(Network_FindPeer(peer)->socketAddress.address) == kConnectionLost;
            }
            if (!drop)
            {
                const float timeout = SharedVf0_util_helper_826A2C50(kLeaveReplyAckTimeout);
                drop = link->linkStateTime + timeout < SystemClock_GetInstance()->GetSeconds();
            }
            if (drop)
                delete machine;
        }
        else if (!link->linkState && link->isConnectionOk)
        {
            link->linkState = kLinkActive;
            link->vf7();
            link->linkStateTime = SystemClock_GetInstance()->GetSeconds();
            for (const auto& [key, other] : party->links)
            {
                auto* const message = new SyncMachinesMsg_c;
                message->syncType = kActivateMachine;
                message->machineKey = link->key;
                Common_util_823DF0A0(message, -1);
                Common_util_8269B890(party, message, Common_util_8268C608(other));
            }
        }
    }

    SharedVf0_util_helper_821CFCA0(SlaveNetParty_util_821CF4F8(), party);

    for (const auto& [key, link] : party->links)
    {
        const float time = SystemClock_GetInstance()->GetSeconds();
        if (link->linkState != kLinkActive)
            continue;
        const auto& stats = WorldHook4_util()->links;
        const auto found = stats.find(static_cast<uint32_t>(Common_util_8268C608(link)));
        if (found != stats.end() && found->second.sendsAllowed)
        {
            SharedVf0_util_helper_82677430(party, link);
            SharedVf0_util_helper_8267DCB8(link);
            link->fieldsSentTime = time;
        }
    }

    SharedVf0_util_helper_821D02A8(party);
    SharedVf0_util_helper_8224C180(party);
    if (party->vf6())
        SharedVf0_util_helper_8224BC58(party);
    if (PartyMover* const block = party->vf10())
        SharedVf0_util_helper_8269A538(block);
    if (PartyMatchProbes* const block = party->vf12())
        SharedVf0_util_helper_8269BDF8(block);
    party->isUpdating = 0;
}

// 0x8224C180. An object marked for class 0 can't be destroyed, so the party is dropped with reason 14 instead.
void SharedVf0_util_helper_8224C180(MultiplayerSession* party)
{
    constexpr int32_t kGlobalObjectReason = 14;
    PartyNetObjects* const objects = party->netObjects;
    objects->objectList.remove_if([](MultiplayerObject* object) { return object->vf3(); });
    objects->settlingObjects.remove_if(SharedVf0_util_helper_8267FC88);
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    for (auto it = objects->objectsToDestroy.begin(); it != objects->objectsToDestroy.end();)
    {
        MultiplayerObject* const object = it->first;
        const uint64_t marked = it->second;
        ++it;
        const float seconds = static_cast<float>(static_cast<uint32_t>(now - marked)) * 0.001f;
        if (seconds < object->vf6())
            continue;
        if (!object->key.classId)
        {
            party->mustLeave = 1;
            party->pendingLeaveReason = kGlobalObjectReason;
            continue;
        }
        object->keepsId = 1;
        if (object->objectClass->destroy)
            object->objectClass->destroy(object);
        else
            object->vf0(1);
    }
}

// 0x821CF210
int32_t SharedVf0_shared_821CF210(MultiplayerSession* party)
{
    int32_t count = 0;
    for (const auto& [key, machine] : party->machines)
    {
        const NetMachine* const remote = machine->vf2();
        if (remote ? remote->linkState == kLinkActive : party->state == kConnected)
            ++count;
    }
    return count;
}

// 0x82C4F408
int32_t SharedVf0_util_helper_82C4F408(float value)
{
    return static_cast<int32_t>(value >= 0.0f ? value + 0.5f : value - 0.5f);
}

// 0x82690CB0. load less 4 * (2 * (pickCount + load) + reached), where a reached machine's load is its count and any
// other's is 1.
uint32_t RemoteNetMachine_util_82690CB0(const NetMachine* link)
{
    if (!link->hasMachineStatuses)
        return 0;
    uint32_t reached = 0;
    uint32_t load = 0;
    for (const MachineLinkStatus& entry : link->machineStatuses)
    {
        if (entry.isReached)
        {
            ++reached;
            load += static_cast<uint32_t>(entry.count);
        }
        else
        {
            ++load;
        }
    }
    const uint32_t room = link->load << 12;
    const uint32_t used = (2 * (static_cast<uint32_t>(link->pickCount) + load) + reached) << 14;
    if (used >= room)
        return 0;
    const uint32_t left = (room - used) >> 12;
    return left ? left : 1;
}

// 0x8224BC58
void SharedVf0_util_helper_8224BC58(MultiplayerSession* party)
{
    constexpr uint32_t kSettleMilliseconds = 5000;
    constexpr float kLinkSettleSeconds = 10.0f;
    constexpr float kEmptyMachineWeight = 1.5f;
    PartyNetObjects* const objects = party->netObjects;
    const uint32_t classes = static_cast<uint32_t>(objects->classes.size());
    const int32_t machines = SharedVf0_shared_821CF210(party);
    const uint32_t now = static_cast<uint32_t>(SystemClock_GetInstance()->GetMilliseconds());
    if (!machines)
        return;
    for (uint32_t i = 0; i < classes; ++i)
    {
        if (!objects->classes.at(i).handsOverObjects)
            continue;
        const uint32_t total = static_cast<uint32_t>(Common_util_82266F78(objects->objectsByClass, i).size());
        const uint32_t local = static_cast<uint32_t>(Common_util_82266F78(objects->localObjectsByClass, i).size());
        const int32_t share = SharedVf0_util_helper_82C4F408(static_cast<float>(total) / static_cast<float>(machines));
        if (local < static_cast<uint32_t>(share + 2))
            continue;

        MultiplayerObject* best = nullptr;
        float bestValue = 0.0f;
        for (const auto& [key, object] : objects->localObjectsByClass.at(i))
        {
            if (!object->vf8().isAllowed)
                continue;
            const float value = object->vf11().handoverPriority;
            if (value > bestValue && value > 0.0f &&
                now - static_cast<uint32_t>(object->createTime) > kSettleMilliseconds)
            {
                bestValue = value;
                best = object;
            }
        }
        if (!best)
            continue;

        const MultiplayerObjectMap& all = objects->objectsByClass.at(i);
        NetMachine* target = nullptr;
        float targetScore = 0.0f;
        for (const auto& [key, machine] : party->activeLinks)
        {
            const uint32_t room = machine->hasMachineStatuses ? RemoteNetMachine_util_82690CB0(machine) : 0;
            const float age = SystemClock_GetInstance()->GetSeconds() - machine->linkStateTime;
            if (!room || age <= kLinkSettleSeconds)
                continue;
            uint32_t owned = 0;
            for (const auto& [objectKey, object] : all)
            {
                if (object->fields->owner->key == machine->key)
                    ++owned;
            }
            const float score = owned ? static_cast<float>(room) / static_cast<float>(owned)
                                      : static_cast<float>(room) * kEmptyMachineWeight;
            if (score > targetScore)
            {
                targetScore = score;
                target = machine;
            }
        }
        if (target && Common_util_8267BBF0(best))
            Common_util_8267F340(best, target, false);
    }
}

// 0x826BFC08. The host clears a move left over; another machine asks the party's vf13 about a move posted and not
// yet said to go, and on a yes leaves the "Slave" party's match to join it.
void SharedVf0_util_helper_826BFC08(PartyMover* block)
{
    constexpr int32_t kFollowReason = 20;
    if (IsLocalHost(block->leader) && IsMovePending(block->moveField))
        NetField64_ClearAll(block->moveField);
    const bool posted = !IsLocalHost(block->leader) && IsMovePending(block->moveField) &&
                        !NetField64_ReadField(block->moveField, kMoveGo) && block->isMoveWanted;
    if (!posted)
    {
        block->mayMove = 0;
        block->hasAnswer = 0;
        return;
    }
    if (!block->hasAnswer)
    {
        const int32_t answer = block->leader->vf13();
        if (answer == kFollowAnswerYes)
        {
            block->mayMove = 1;
            block->hasAnswer = 1;
        }
        else if (answer == kFollowAnswerNo)
        {
            block->hasAnswer = 1;
            block->mayMove = 0;
        }
    }
    if (!block->mayMove)
        return;
    if (block->follower->state)
        Class82150178_util_82691D98(block->follower, kFollowReason);
    if (block->state != kFollowMoving)
    {
        SharedVf0_util_826C0AB0(block, kStepNone);
        block->state = kFollowMoving;
    }
    block->joinTime = 0;
    SharedVf0_util_826C0AB0(block, kStepJoin);
}

// 0x826BFFC0. The host waits for every machine of the party to be in the "Slave" party's match, or for its vf2 to
// let it go without them, then says go.
void SharedVf0_util_helper_826BFFC0(PartyMover* block)
{
    constexpr float kGatherSeconds = 20.0f;
    if (block->follower->state != kConnected)
    {
        if (block->moveField)
            NetField64_ClearAll(block->moveField);
        SharedVf0_util_826C0AB0(block, kStepNone);
        return;
    }
    if (!IsMovePending(block->moveField) || !IsMoveForSession(block))
    {
        if (block->moveField)
            NetField64_ClearAll(block->moveField);
        SharedVf0_util_826C0AB0(block, kStepLeave);
        return;
    }
    std::vector<NetMachine*> missing;
    for (const auto& [key, machine] : block->leader->activeLinks)
    {
        if (!Class82152810_util_helper(block->follower, machine->address))
            missing.push_back(machine);
    }
    bool go = missing.empty();
    bool expired = false;
    if (!go)
    {
        expired = SystemClock_GetInstance()->GetSeconds() > block->stepTime + kGatherSeconds;
        go = block->vf2(&missing, expired);
    }
    if (go)
    {
        NetField64_WriteField(block->moveField, 1, kMoveGo);
        SharedVf0_util_826C0AB0(block, kStepSent);
    }
    else if (expired)
    {
        NetField64_ClearAll(block->moveField);
        SharedVf0_util_826C0AB0(block, kStepLeave);
    }
}

// 0x826C03F8. The host waits up to 15 s for the go to reach every machine.
void SharedVf0_util_helper_826C03F8(PartyMover* block)
{
    constexpr float kSendSeconds = 15.0f;
    if (block->follower->state != kConnected)
    {
        if (block->moveField)
            NetField64_ClearAll(block->moveField);
        SharedVf0_util_826C0AB0(block, kStepNone);
        return;
    }
    if (!IsMovePending(block->moveField) || !NetField64_ReadField(block->moveField, kMoveGo))
    {
        if (block->moveField)
            NetField64_ClearAll(block->moveField);
        SharedVf0_util_826C0AB0(block, kStepLeave);
        return;
    }
    if (!Common_util_82679718(block->moveField))
    {
        if (SystemClock_GetInstance()->GetSeconds() > block->stepTime + kSendSeconds)
        {
            NetField64_ClearAll(block->moveField);
            SharedVf0_util_826C0AB0(block, kStepLeave);
        }
        return;
    }
    if (block->state != kFollowMoved)
    {
        SharedVf0_util_826C0AB0(block, kStepNone);
        block->state = kFollowMoved;
    }
}

// 0x826C0520. Another machine joins the posted match once the "Slave" party is idle, machines a quarter second apart
// by their peer slot.
void SharedVf0_util_helper_826C0520(PartyMover* block)
{
    const bool posted = !IsLocalHost(block->leader) && IsMovePending(block->moveField) &&
                        !NetField64_ReadField(block->moveField, kMoveGo) && block->isMoveWanted;
    const int32_t state = block->follower->state;
    if (!posted || (state >= 1 && state <= kConnected))
    {
        SharedVf0_util_826C0AB0(block, kStepNone);
        return;
    }
    if (state == kStateRemoving || state == kStateDeleting)
        return;
    const uint64_t now = SystemClock_GetInstance()->GetMilliseconds();
    if (!block->joinTime)
    {
        const NetMachine* const local = block->leader->localMachine;
        const uint32_t slot = local ? local->peerSlot : 0;
        block->joinTime = now + ((3 * slot % 5 * 1000) >> 2);
    }
    if (now < block->joinTime)
        return;
    block->joinTime = 0;

    XnAddr host{};
    XnKid id{};
    XnKey key{};
    uint32_t heldSlotId = 0;
    bool live = false;
    MatchSlots slots;
    uint8_t constantFlags = 0;
    bool force = false;
    uint32_t gameMode = 0;
    bool rankedMatch = false;
    bool socialMatch = false;
    SharedVf0_util_824CEF98(block->moveField, &host, &id, &key, &heldSlotId, &live, &slots, &constantFlags, &force, &gameMode, &rankedMatch,
                            &socialMatch);
    block->gameMode = gameMode;
    // The Xbox doesn't check the lookups.
    const std::string mode =
        LiveSearch_FindValueById(SlaveNetParty_FindLiveContextByName(block->follower, "Game Mode"), gameMode)->name;
    block->isMoveWanted = 0;
    bool flag2 = false;
    bool flag4 = false;
    bool flag8 = false;
    bool flag10 = false;
    bool flag100 = false;
    bool flag200 = false;
    bool flag400 = false;
    const int32_t players = block->leader->localMachine->playerCount;
    block->vf1(rankedMatch, socialMatch, &flag2, &flag4, &flag8, &flag10, &flag100, &flag200, &flag400);
    SharedVf0_util_826A2DA8(block->follower, static_cast<uint32_t>(block->joinUser), "Game Mode", mode);
    SharedVf0_util_82692860(block->follower, block->joinUser, players, players, static_cast<int32_t>(heldSlotId), &id, &key, &host,
                            rankedMatch, socialMatch, live, flag2, flag4, flag8, flag10, flag100, flag200, flag400, &slots, constantFlags,
                            0, force);
    block->wasToldToGo = 0;
    SharedVf0_util_826C0AB0(block, kStepJoining);
}

// 0x826C0908. Joined: waits for the host's go, leaving if the move goes away or turns out to be for another session.
void SharedVf0_util_helper_826C0908(PartyMover* block)
{
    if (IsLocalHost(block->leader))
    {
        SharedVf0_util_826C0AB0(block, kStepGather);
        return;
    }
    const int32_t state = block->follower->state;
    if (!state || !block->moveField)
    {
        SharedVf0_util_826C0AB0(block, kStepNone);
        return;
    }
    if (state != kConnected)
        return;
    if (!block->wasToldToGo && !NetField64_ReadField(block->moveField, kMovePending))
    {
        SharedVf0_util_826C0AB0(block, kStepLeave);
        return;
    }
    if (block->wasToldToGo || NetField64_ReadField(block->moveField, kMoveGo))
    {
        if (block->state != kFollowMoved)
        {
            SharedVf0_util_826C0AB0(block, kStepNone);
            block->state = kFollowMoved;
        }
    }
    else if (!IsMoveForSession(block))
    {
        SharedVf0_util_826C0AB0(block, kStepLeave);
    }
}

// 0x826BFDD8. A move's steps: the host posts it from the "Slave" party's new session and gathers the machines.
void SharedVf0_util_helper_826BFDD8(PartyMover* block)
{
    constexpr int32_t kNoFieldReason = 5;
    constexpr int32_t kLeaveReason = 4;
    MultiplayerSession* const slave = block->follower;
    switch (block->step)
    {
    case kStepNone:
        if (block->state)
        {
            SharedVf0_util_826C0AB0(block, kStepNone);
            block->state = kFollowIdle;
        }
        break;
    case kStepPost:
        if (!slave->state)
        {
            SharedVf0_util_826C0AB0(block, kStepNone);
        }
        else if (slave->state == kConnected)
        {
            if (block->moveField)
            {
                const LiveSession* const session = slave->session;
                SharedVf0_util_824CF6E8(block->moveField, &session->sessionInfo.hostAddress, &session->sessionInfo.sessionId,
                                        &session->sessionInfo.sessionKey, static_cast<uint32_t>(slave->heldSlotId),
                                        session->mode == 1, &slave->slots, session->constantFlags, false, block->gameMode,
                                        session->isRankedMatch != 0, session->isSocialMatch != 0);
                SharedVf0_util_826C0AB0(block, kStepGather);
            }
            else
            {
                Class82150178_util_82691D98(slave, kNoFieldReason);
                SharedVf0_util_826C0AB0(block, kStepNone);
            }
        }
        break;
    case kStepGather:
        SharedVf0_util_helper_826BFFC0(block);
        break;
    case kStepSent:
        SharedVf0_util_helper_826C03F8(block);
        break;
    case kStepJoin:
        SharedVf0_util_helper_826C0520(block);
        break;
    case kStepJoining:
        if (NetField64_ReadField(block->moveField, kMovePending) && NetField64_ReadField(block->moveField, kMoveGo))
            block->wasToldToGo = 1;
        if (slave->state == kConnected)
            SharedVf0_util_826C0AB0(block, kStepJoined);
        else if (!slave->state)
            SharedVf0_util_826C0AB0(block, kStepNone);
        break;
    case kStepJoined:
        SharedVf0_util_helper_826C0908(block);
        break;
    case kStepLeave:
        if (!slave->state)
            SharedVf0_util_826C0AB0(block, kStepNone);
        else if (slave->state == kConnected)
            Class82150178_util_82691D98(slave, kLeaveReason);
        break;
    default:
        break;
    }
}

// 0x826C6B10. 0 for a local session; else XSessionJoinLocal's result, or the last error when that's 1627.
uint32_t SharedVf0_util_helper_826C6B10(LiveSession* session, int32_t user, bool privateSlot)
{
    constexpr uint32_t kErrorFunctionFailed = 1627;
    if (!session->mode)
        return 0;
    const uint32_t users[1] = {static_cast<uint32_t>(user)};
    const uint32_t privateSlots[1] = {privateSlot};
    const uint32_t result = SharedVf0_util_helper_82C51A70(session->handle, 1, users, privateSlots, nullptr);
    return result == kErrorFunctionFailed ? j_GetLastError() : result;
}

// 0x826C6B80. The same for a remote player, through XSessionJoinRemote.
uint32_t SharedVf0_util_helper_826C6B80(LiveSession* session, uint64_t xuid, bool privateSlot)
{
    constexpr uint32_t kErrorFunctionFailed = 1627;
    if (!session->mode)
        return 0;
    const uint64_t xuids[1] = {xuid};
    const uint32_t privateSlots[1] = {privateSlot};
    const uint32_t result = SharedVf0_util_helper_82C51B20(session->handle, 1, xuids, privateSlots, nullptr);
    return result == kErrorFunctionFailed ? j_GetLastError() : result;
}

// 0x82693C28. The party or its session has a call under way.
bool SharedVf0_util_82693C28(MultiplayerSession* party)
{
    return MultiplayerPrompts_util_82695848(party) || LiveSession_util_826C6A98(party->session);
}

// 0x82693E60. Joins the player to the session or takes it off, then counts the slot taken or freed, clamped to the
// slots there are.
void SharedVf0_util_82693E60(MultiplayerSession* party, const PendingSessionPlayer* entry)
{
    constexpr int32_t kSessionHosting = 2;
    constexpr int32_t kSessionJoined = 4;
    LiveSession* const session = party->session;
    if (entry->joins)
    {
        if (entry->isLocal)
            SharedVf0_util_helper_826C6B10(session, entry->userIndex, entry->isPrivateSlot != 0);
        else
            SharedVf0_util_helper_826C6B80(session, entry->xuid, entry->isPrivateSlot != 0);
    }
    else if (entry->isLocal)
    {
        if (session->mode)
        {
            const uint32_t users[1] = {static_cast<uint32_t>(entry->userIndex)};
            SharedVf0_util_helper_82C51BD0(session->handle, 1, users, nullptr);
        }
    }
    else if (session->mode && (session->state == kSessionHosting || session->state == kSessionJoined))
    {
        const uint64_t xuids[1] = {entry->xuid};
        SharedVf0_util_helper_82C51C78(session->handle, 1, xuids, nullptr);
    }
    MatchSlots& slots = party->slots;
    if (entry->joins)
        ++(entry->isPrivateSlot ? slots.privateSlotsTaken : slots.publicSlotsTaken);
    else
        --(entry->isPrivateSlot ? slots.privateSlotsTaken : slots.publicSlotsTaken);
    if (slots.publicSlotsTaken > slots.publicSlots)
    {
        slots.publicSlotsTaken = slots.publicSlots;
        slots.hasSlots = 0;
    }
    if (slots.privateSlotsTaken > slots.privateSlots)
    {
        slots.privateSlotsTaken = slots.privateSlots;
        slots.hasSlots = 0;
    }
}

// 0x821D09B0. Joins or leaves the queued players once the party is connected and idle; without a session, drops them.
void SharedVf0_util_helper_821D09B0(MultiplayerSession* party)
{
    const int32_t state = party->state;
    const bool gone = state == kStateDeleting || state == kStateRemoving || !state;
    const bool ready = state == kConnected && !SharedVf0_util_82693C28(party);
    if (!gone)
    {
        if (!ready)
            return;
        for (const PendingSessionPlayer& entry : party->pendingSessionPlayers)
            SharedVf0_util_82693E60(party, &entry);
    }
    party->pendingSessionPlayers.clear();
}

// 0x8269A538. Puts the "Slave" party in the "Party" party's mode, turns the block off while either has none, the
// party isn't connected or there's no user, and runs its state.
void SharedVf0_util_helper_8269A538(PartyMover* block)
{
    if (block->leader->mode == kModeLive)
    {
        if (block->follower->mode != kModeLive)
            MultiplayerPrompts_util_8268D740(block->follower);
    }
    else if (block->leader->mode == kModeSystemLink)
    {
        if (block->follower->mode != kModeSystemLink)
            SharedVf0_util_helper_8269EAC8(block->follower);
    }
    const bool unusable = !block->leader->mode || !block->follower->mode || block->leader->state != kConnected ||
                          block->joinUser == -1;
    if (block->state == kFollowOff ? !unusable : unusable)
    {
        SharedVf0_util_826C0AB0(block, kStepNone);
        block->state = unusable ? kFollowOff : kFollowIdle;
    }
    switch (block->state)
    {
    case kFollowIdle:
        SharedVf0_util_helper_826BFC08(block);
        break;
    case kFollowMoving:
        SharedVf0_util_helper_826BFDD8(block);
        break;
    case kFollowMoved:
    {
        const int32_t state = block->follower->state;
        if (state && state != kStateRemoving && state != kStateDeleting)
            break;
        if (IsLocalHost(block->leader) && block->moveField)
            NetField64_ClearAll(block->moveField);
        if (block->state)
        {
            SharedVf0_util_826C0AB0(block, kStepNone);
            block->state = kFollowIdle;
        }
        break;
    }
    default:
        break;
    }
}

// 0x826B5198
SyncMachinesMsg_c::SyncMachinesMsg_c(const NetMachine* machine)
    : peerSlot(machine->peerSlot), machineKey(static_cast<uint32_t>(machine->key)), isConnected(machine->linkState == 1),
      playerCount(static_cast<uint32_t>(machine->playerCount)), machineName(machine->name)
{
    std::copy(std::begin(machine->address), std::end(machine->address), address);
}

// 0x826B50B0
// 0x826B5140 is its deleting form.
SyncMachinesMsg_c::~SyncMachinesMsg_c() = default;

// 0x82A6AA10, shared
int32_t SyncMachinesMsg_c::vf1()
{
    return 8;
}

// 0x826B52F8
void SyncMachinesMsg_c::vf20(BitStream* stream)
{
    BitStream_WriteBits(stream, static_cast<uint32_t>(syncType), 2);
    if (syncType == kReplySingleRemote)
    {
        BitStream_WriteZeroFlaggedBytes(stream, address, sizeof(address));
        BitStream_WriteBits(stream, peerSlot, 4);
        BitStream_WriteBits(stream, machineKey, 16);
        BitStream_WriteBits(stream, isConnected != 0, 1);
        const bool more = playerCount > 1;
        BitStream_WriteBits(stream, more, 1);
        if (more)
            BitStream_WriteBits(stream, playerCount - 1, 2);
    }
    else if (syncType == kReplyDoesntExist || syncType == kActivateMachine)
    {
        BitStream_WriteBits(stream, machineKey, 16);
    }
    const bool named = !machineName.empty();
    BitStream_WriteBits(stream, named, 1);
    if (named)
        BitStream_WriteCString(stream, machineName.c_str());
}

// 0x826B5430
void SyncMachinesMsg_c::vf21(BitStream* stream)
{
    syncType = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, 2));
    isConnected = 0;
    if (syncType == kReplySingleRemote)
    {
        BitStream_ReadZeroFlaggedBytes(stream, address, sizeof(address));
        peerSlot = BitStream_ReadBitsOrZero(stream, 4);
        machineKey = BitStream_ReadBitsOrZero(stream, 16);
        isConnected = BitStream_ReadBitsOrZero(stream, 1) != 0;
        playerCount = BitStream_ReadBool(stream) ? BitStream_ReadBitsOrZero(stream, 2) + 1 : 1;
    }
    else if (syncType == kReplyDoesntExist || syncType == kActivateMachine)
    {
        machineKey = BitStream_ReadBitsOrZero(stream, 16);
    }
    if (BitStream_ReadBool(stream))
    {
        char name[kNameBufferSize];
        BitStream_ReadCString(stream, name);
        machineName.assign(name);
    }
}

// 0x826B5680
std::string SyncMachinesMsg_c::vf24(int32_t unk)
{
    std::ostringstream text;
    text << "SyncMachinesMsg_c - msg type {" << kSyncMachinesTypes[syncType];
    if (syncType == kReplySingleRemote)
    {
        text << "}, address {" << XnAddr_ToHexString(address) << "}, SID {" << static_cast<long>(peerSlot) << "}, UID {"
             << static_cast<long>(machineKey) << "}, joined ok {" << (isConnected != 0) << "}, num players {"
             << static_cast<unsigned long>(playerCount);
    }
    else if (syncType == kReplyDoesntExist || syncType == kActivateMachine)
    {
        text << "}, UID {" << static_cast<long>(machineKey);
    }
    text << "}, name {" << machineName << "}";
    return text.str();
}

// 0x826B5290
bool SyncMachinesMsg_c::vf27()
{
    return SyncMachinesMsg_c_vf27_helper(party, peer, syncType, address, &party->session->sessionInfo.sessionId, peerSlot, machineKey,
                                         isConnected != 0, playerCount, &machineName);
}

// 0x826BEDE8
NetMessage* Class82165F78_Create()
{
    return new SyncMachinesMsg_c;
}

// 0x826B6178
bool BitStream_WriteCString(BitStream* stream, const char* text)
{
    for (;; ++text)
    {
        if (!BitStream_WriteBits(stream, static_cast<uint8_t>(*text), 8))
            return false;
        if (!*text)
            return true;
    }
}

// 0x826B5F30
bool BitStream_ReadCString(BitStream* stream, char* out)
{
    int32_t length = 0;
    bool cut = false;
    for (auto c = static_cast<char>(BitStream_ReadBits(stream, 8)); c;
         c = static_cast<char>(BitStream_ReadBits(stream, 8)))
    {
        if (length >= kNameBufferSize)
            cut = true;
        else
            out[length++] = c;
    }
    if (length < kNameBufferSize)
    {
        out[length] = '\0';
        return cut;
    }
    out[kNameBufferSize - 1] = '\0';
    return true;
}

// 0x826B5FD8
std::string XnAddr_ToHexString(const uint8_t* address)
{
    std::ostringstream text;
    text << "0x";
    for (uint32_t i = 0; i < 0x24; ++i)
        text << std::setw(2) << std::setfill('0') << std::hex << static_cast<long>(address[i]);
    return text.str();
}
