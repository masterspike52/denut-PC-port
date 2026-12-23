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
void PartyGlobalObject::vf0(int32_t flags)
{
    this->~PartyGlobalObject();
    if (flags & 1)
        Mem_Free(this);
}

// 0x824B11A0
Object* PartyGlobalObject::vf1()
{
    return reinterpret_cast<Object*>(fields);
}

// 0x824B11A0
uint8_t* PartyGlobalObject::vf2()
{
    return reinterpret_cast<uint8_t*>(fields);
}

// 0x826B9BD0
bool PartyGlobalObject::vf3()
{
    return true;
}

// 0x8267EE90
std::string PartyGlobalObject::vf4(bool html)
{
    return NetObj_FormatDebugString(this, html);
}

// 0x826B9BD0
bool PartyGlobalObject::vf5()
{
    return true;
}

// 0x8269E778
float PartyGlobalObject::vf6()
{
    return 5.0f;
}

// 0x826B9BC8
bool PartyGlobalObject::vf7()
{
    return false;
}

// 0x8269E760
MultiplayerObject_vf8 PartyGlobalObject::vf8()
{
    return {0, 5};
}

// 0x824E3AD0
void PartyGlobalObject::vf9(NetMachine*) {}

// 0x824E3AD0
void PartyGlobalObject::vf10(NetPriorityOrigin*) {}

// 0x82357AA8
MultiplayerObject_vf11 PartyGlobalObject::vf11()
{
    return {0.0f};
}

// 0x826B9BC8
bool PartyGlobalObject::vf12()
{
    return false;
}

// 0x826B9BD0
bool PartyGlobalObject::vf13(NetMachine*)
{
    return true;
}

// Slots 14 to 26 aren't in the Xbox vtable; a call through them would run whatever follows it.
uint16_t PartyGlobalObject::vf14()
{
    std::abort();
}

bool PartyGlobalObject::vf15()
{
    std::abort();
}

bool PartyGlobalObject::vf16()
{
    std::abort();
}

bool PartyGlobalObject::vf17()
{
    std::abort();
}

intptr_t PartyGlobalObject::vf18()
{
    std::abort();
}

bool PartyGlobalObject::vf19()
{
    std::abort();
}

void PartyGlobalObject::vf20()
{
    std::abort();
}

void PartyGlobalObject::vf21()
{
    std::abort();
}

void PartyGlobalObject::vf22()
{
    std::abort();
}

bool PartyGlobalObject::vf23(int32_t)
{
    std::abort();
}

int32_t PartyGlobalObject::vf24()
{
    std::abort();
}

uint32_t PartyGlobalObject::vf25()
{
    std::abort();
}

bool PartyGlobalObject::vf26()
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
void StatsNetParty::vf16()
{
    machineFieldDescs = new MachineNetFieldDescs();
}

// 0x824B4840
void StatsNetParty::vf18(NetMachine* machine)
{
    machine->fields = new NetMachineFields(machine->party);
}

// 0x824B4890
void StatsNetParty::vf19()
{
    void* const block = Mem_Alloc(sizeof(PartyGlobalObject));
    if (!block)
        return;
    globalObject = new (block) PartyGlobalObject(this);
}

// 0x8235B988
void StatsNetParty::vf20()
{
    SlaveNetParty_util_8267C018("Global", kGlobalClass, 1, NetObjectFields_Create, PartyGlobalObject_Create, nullptr,
                                new LiveNetFieldDescs(), this, false);
    SlaveNetParty_util_8267C018("Player", kPlayerClass, 1, StatsNetParty_vf20_callback_8235F440,
                                StatsNetParty_vf20_callback_8235F490, nullptr, new PlayerNetFieldDescs(), this, false);
}

// Slots 23 to 27 aren't in the Xbox vtable; a call through them would run whatever follows it.
void StatsNetParty::vf23()
{
    std::abort();
}

void StatsNetParty::vf24(PartyMessage*)
{
    std::abort();
}

void StatsNetParty::vf25(PartyMessage*, Object*)
{
    std::abort();
}

bool StatsNetParty::vf26()
{
    std::abort();
}

void StatsNetParty::vf27()
{
    std::abort();
}
