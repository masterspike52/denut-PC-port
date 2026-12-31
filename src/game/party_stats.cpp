#include <cstdlib>
#include <new>
#include <string>

#include "core/memory.h"
#include "game/multiplayer.h"
#include "game/net_defs.h"

namespace
{
constexpr uint16_t kGlobalClass = 0;
constexpr uint16_t kPlayerClass = 1;
} // namespace

// 0x8269E680 without the free
PartyGlobalObject::~PartyGlobalObject()
{
    party->globalObject = nullptr;
}

// 0x8269E680
void PartyGlobalObject::Destroy(int32_t flags)
{
    this->~PartyGlobalObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* PartyGlobalObject::GetConstFields()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* PartyGlobalObject::GetFields()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x826B9BD0
bool PartyGlobalObject::TryFinishSetup()
{
    return true;
}

// 0x8267EE90
std::string PartyGlobalObject::FormatDebugString(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BD0
bool PartyGlobalObject::CanPassToHost()
{
    return true;
}

// 0x8269E778
float PartyGlobalObject::GetDestroyDelay()
{
    return 5.0f;
}

// 0x826B9BC8
bool PartyGlobalObject::CanRequestOwnership()
{
    return false;
}

// 0x8269E760
NetObjOwnershipPermission PartyGlobalObject::GetOwnershipPermission()
{
    return {0, 5};
}

// 0x824E3AD0
void PartyGlobalObject::OnOwnerChanged(NetMachine*) {}

// 0x824E3AD0
void PartyGlobalObject::FillPriorityOrigin(NetPriorityOrigin*) {}

// 0x82357AA8
NetObjHandoverPriority PartyGlobalObject::GetHandoverPriority()
{
    return {0.0f};
}

// 0x826B9BC8
bool PartyGlobalObject::TakesNearbyObjects()
{
    return false;
}

// 0x826B9BD0
bool PartyGlobalObject::ShouldSendUpdateTo(NetMachine*)
{
    return true;
}

// The next two aren't in the Xbox vtable; a call through them would run whatever follows it.
uint16_t PartyGlobalObject::GetClassId()
{
    std::abort();
}

bool PartyGlobalObject::CarriesVoice()
{
    std::abort();
}

// 0x8235F3D0
void PartyGlobalObject_Create(RemoteObjectParams* params)
{
    void* const block = Mem_Alloc(sizeof(PartyGlobalObject));
    if (!block)
        return;
    auto* const global = new (block) PartyGlobalObject(params);
    global->party->globalObject = global;
}

// 0x824B4068
StatsNetParty::~StatsNetParty() = default;

// 0x824B47F0
void StatsNetParty::MakeMachineFieldDescs()
{
    machineFieldDescs = new MachineNetFieldDescs();
}

// 0x824B4840
void StatsNetParty::MakeMachineFields(NetMachine* machine)
{
    machine->fields = new NetMachineFields(machine->party);
}

// 0x824B4890
void StatsNetParty::MakeGlobalObject()
{
    void* const block = Mem_Alloc(sizeof(PartyGlobalObject));
    if (!block)
        return;
    globalObject = new (block) PartyGlobalObject(this);
}

// 0x8235B988
void StatsNetParty::AddNetObjectClasses()
{
    MultiplayerSession_AddNetObjectClass("Global", kGlobalClass, 1, NetObjectFields_Create, PartyGlobalObject_Create, nullptr,
                                new LiveNetFieldDescs(), this, false);
    MultiplayerSession_AddNetObjectClass("Player", kPlayerClass, 1, PlayerNetFields_Create,
                                PlayerNetObject_Create, nullptr, new PlayerNetFieldDescs(), this, false);
}

// The next five aren't in the Xbox vtable; a call through them would run whatever follows it.
void StatsNetParty::MakeLobby()
{
    std::abort();
}

void StatsNetParty::SendToHost(PartyMessage*)
{
    std::abort();
}

void StatsNetParty::SendToObjectOwner(PartyMessage*, Object*)
{
    std::abort();
}

bool StatsNetParty::HasNoPlayerInGarage()
{
    std::abort();
}

void StatsNetParty::OnPlayersForceLeave()
{
    std::abort();
}
