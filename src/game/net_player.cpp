#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sstream>
#include <string>

#include "core/memory.h"
#include "game/audio.h"
#include "game/multiplayer.h"
#include "game/network.h"
#include "game/profiles.h"

namespace
{
constexpr uint16_t kPlayerClass = 1;
constexpr int32_t kLocalPlay = 3; // a party's mode for local play, where players get no voice

static_assert(sizeof(XnAddr) == sizeof(ProfileCreateArg), "a remote profile's unk30 is its peer's address");

// The session slot entry for the player, to join or to leave.
PendingSessionPlayer SlotEntry(MultiplayerObject* player, bool join, bool privateSlot)
{
    PlayerNetFields* const fields = PlayerFields(player);
    PendingSessionPlayer entry{};
    entry.joins = join ? 1 : 0;
    entry.isPrivateSlot = privateSlot ? 1 : 0;
    entry.isLocal = NetObj_IsLocal(player) ? 1 : 0;
    entry.userIndex = static_cast<uint8_t>(fields->userIndex()->GetLocalValue());
    entry.xuid = NetPlayer_GetXuid(player);
    return entry;
}

// Hands the entry on now, or queues it while a call is under way.
void SubmitSlotEntry(MultiplayerSession* party, const PendingSessionPlayer& entry)
{
    if (MultiplayerSession_IsBusy(party))
        party->pendingSessionPlayers.push_back(entry);
    else
        MultiplayerSession_ApplyPendingPlayer(party, &entry);
}
} // namespace

// 0x82692A68
PlayerNetObject::PlayerNetObject(MultiplayerSession* party, Profile* profile, bool privateSlot)
    : MultiplayerObject(party, kPlayerClass)
{
    this->profile = profile;
    PlayerNetFields* const fields = Fields();
    NetField_SetBytes8(fields->xuid(), reinterpret_cast<const uint8_t*>(&profile->xuid));
    uint8_t name[16] = {};
    std::memcpy(name, profile->userName.data(), std::min(profile->userName.size(), sizeof(name)));
    NetField_SetBytes16(fields->gamerTag(), name);
    NetField_SetByteInRange(fields->userIndex(), static_cast<uint8_t>(profile->padIndex));
    NetField_SetBool(fields->isPrivateSlot(), privateSlot);
    NetField_SetBool(fields->isAi(), profile->isAI != 0);
    NetField_SetBool(fields->hasGamercard(), Profile_HasGamercard(profile));
    NetField_SetBool(fields->isGuest(), profile->isGuest != 0);
    PlayerNetObject_JoinParty(this);
}

// 0x82692BD8. Without the owner's peer the Xbox hands the profile maker a null address; the port gives zeros.
PlayerNetObject::PlayerNetObject(const RemoteObjectParams* params) : MultiplayerObject(params)
{
    ProfileCreateArg address{};
    if (const NetPeer* const peer = Network_FindPeer(static_cast<uint32_t>(this->fields->owner->peerId)))
        std::memcpy(&address, &peer->xnAddress, sizeof(address));
    PlayerNetFields* const fields = Fields();
    const uint64_t xuid = NetPlayer_GetXuid(this);
    const auto user = static_cast<uint8_t>(fields->userIndex()->GetLocalValue());
    profile = Profile_AcquireRemote(NetPlayer_GetName(this), &xuid, user, &address);
    profile->remoteHasGamercard = static_cast<uint8_t>(fields->hasGamercard()->GetLocalValue());
    PlayerNetObject_JoinParty(this);
}

// 0x82692B70 without the free
PlayerNetObject::~PlayerNetObject()
{
    PlayerNetObject_LeaveParty(this);
}

// 0x82692B70
void PlayerNetObject::Destroy(int32_t flags)
{
    this->~PlayerNetObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* PlayerNetObject::GetConstFields()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* PlayerNetObject::GetFields()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x826B9BD0
bool PlayerNetObject::TryFinishSetup()
{
    return true;
}

// 0x826933E8. The XUID's bytes print in the Xbox's order, high byte first.
std::string PlayerNetObject::FormatDebugString(bool html)
{
    PlayerNetFields* const fields = Fields();
    const uint64_t xuid = NetPlayer_GetXuid(this);
    char hex[24];
    std::snprintf(hex, sizeof(hex), "0x%016llX", static_cast<unsigned long long>(xuid));
    const char* const kind = static_cast<uint8_t>(fields->isAi()->GetLocalValue()) ? "AI" : "human";
    const char* const side = NetObj_IsLocal(this) ? "local" : "remote";
    const auto user = static_cast<unsigned long>(static_cast<uint8_t>(fields->userIndex()->GetLocalValue()));
    const std::string name = NetPlayer_GetName(this);
    std::ostringstream text;
    if (html)
        text << "<font color=blue>PLAYER</font>{<font color=green>" << name << "</font>, " << side << ", " << kind
             << ", UserIndex=" << user << ", XUID=" << hex << "}";
    else
        text << "PLAYER: {'" << name << "'" << side << ", " << kind << " , UserIndex=" << user << ", XUID=" << hex
             << "}";
    return text.str();
}

// 0x826B9BC8
bool PlayerNetObject::CanPassToHost()
{
    return false;
}

// 0x8227F418
float PlayerNetObject::GetDestroyDelay()
{
    return 2.0f;
}

// 0x826B9BD0
bool PlayerNetObject::CanRequestOwnership()
{
    return true;
}

// 0x82357AB8
NetObjOwnershipPermission PlayerNetObject::GetOwnershipPermission()
{
    return {0, 1};
}

// 0x824E3AD0
void PlayerNetObject::OnOwnerChanged(NetMachine*) {}

// 0x824E3AD0
void PlayerNetObject::FillPriorityOrigin(NetPriorityOrigin*) {}

// 0x82357AA8
NetObjHandoverPriority PlayerNetObject::GetHandoverPriority()
{
    return {0.0f};
}

// 0x826B9BC8
bool PlayerNetObject::TakesNearbyObjects()
{
    return false;
}

// 0x826B9BD0
bool PlayerNetObject::ShouldSendUpdateTo(NetMachine*)
{
    return true;
}

// 0x826B9BD0
uint16_t PlayerNetObject::GetClassId()
{
    return kPlayerClass;
}

// 0x826B9BD0
bool PlayerNetObject::CarriesVoice()
{
    return true;
}

// The next four aren't in the Xbox vtable; a call through them would run whatever follows it.
void PlayerNetObject::Update()
{
    std::abort();
}

bool PlayerNetObject::HasEntity()
{
    std::abort();
}

Object* PlayerNetObject::GetEntity()
{
    std::abort();
}

void PlayerNetObject::UpdateColourAndSide()
{
    std::abort();
}

// 0x8235F490
void PlayerNetObject_Create(RemoteObjectParams* params)
{
    if (void* const block = Mem_Alloc(sizeof(PlayerNetObject)))
        new (block) PlayerNetObject(params);
}

// 0x82693788
void PlayerNetObject_JoinParty(PlayerNetObject* player)
{
    PlayerNetFields* const fields = player->Fields();
    if (static_cast<uint8_t>(fields->isAi()->GetLocalValue()))
        return;
    if (player->party->mode != kLocalPlay)
        VoiceChat_AddPlayer(VoiceChat_GetInstance(), player);
    MultiplayerSession_SubmitPlayerJoin(player->party, player, static_cast<uint8_t>(fields->isPrivateSlot()->GetLocalValue()) != 0);
    player->fields->owner->players.insert(player);
}

// 0x82693850. The Xbox erases what its find gives, even the end when the player isn't there.
void PlayerNetObject_LeaveParty(PlayerNetObject* player)
{
    PlayerNetFields* const fields = player->Fields();
    if (static_cast<uint8_t>(fields->isAi()->GetLocalValue()))
        return;
    if (player->party->mode != kLocalPlay)
        VoiceChat_RemovePlayer(VoiceChat_GetInstance(), player);
    MultiplayerSession_SubmitPlayerLeave(player->party, player, static_cast<uint8_t>(fields->isPrivateSlot()->GetLocalValue()) != 0);
    player->fields->owner->players.erase(player);
}

// 0x82693C90
void MultiplayerSession_SubmitPlayerJoin(MultiplayerSession* party, MultiplayerObject* player, bool privateSlot)
{
    SubmitSlotEntry(party, SlotEntry(player, true, privateSlot));
}

// 0x82693D78
void MultiplayerSession_SubmitPlayerLeave(MultiplayerSession* party, MultiplayerObject* player, bool privateSlot)
{
    SubmitSlotEntry(party, SlotEntry(player, false, privateSlot));
}
