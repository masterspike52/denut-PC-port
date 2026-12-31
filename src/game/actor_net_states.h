#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/math.h"
#include "game/multiplayer.h"
#include "game/net_message.h"

struct Entity;

// "actorNetObjVDTStateDefault_c", vtable 0x8210D48C, 12 bytes on the Xbox: an actor's body state as its net object
// sends it. Its base vtable is 0x8210D5B0; TakeStateFrom fills it from the actor and ApplyStateTo puts it on one.
class ActorNetObjVDTStateDefault : public NetFieldCounted
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    ActorNetObjVDTStateDefault();
    void Write(void* unk, BitStream* stream) override; // 0x8227F958
    void Read(void* unk, BitStream* stream) override; // 0x8227F970
    int32_t GetType() override;                          // 0x826B9BD0, 1
    std::string FormatText(int32_t html) override;          // 0x8227F9D8
    void Destroy(int32_t flags) override;                // 0x8227F910, the base's deleting destructor
    virtual bool TakeStateFrom(Entity* entity);                // 0x8227FA70, always true
    virtual bool ApplyStateTo(Entity* entity);                // 0x8227FA88

    int32_t stateId = 0; // 0x08, the state id
};

// "banjoactorNetObjVDTStateDriveBuggy_c", vtable 0x82121D70, 20 bytes on the Xbox: the state and the buggy it drives.
class BanjoactorNetObjVDTStateDriveBuggy : public ActorNetObjVDTStateDefault
{
public:
    void Write(void* party, BitStream* stream) override; // 0x823D3230
    void Read(void* party, BitStream* stream) override; // 0x823D3278
    int32_t GetType() override;                            // 0x826B6860, 4
    std::string FormatText(int32_t html) override;            // 0x823D32B0
    void Destroy(int32_t flags) override;                  // 0x823D3B90, marks the key dead
    bool TakeStateFrom(Entity* entity) override;                 // 0x823D3340
    bool ApplyStateTo(Entity* entity) override;                 // 0x823D33B8

    NetObjKey buggyKey = kNoNetObjKey; // 0x0C, the buggy's
};

// "banjoactorNetObjVDTStateDriveVehicle_c", vtable 0x82121DD0, 28 bytes on the Xbox: the state, the vehicle and the
// seat it sits in.
class BanjoactorNetObjVDTStateDriveVehicle : public ActorNetObjVDTStateDefault
{
public:
    void Write(void* party, BitStream* stream) override; // 0x823D3488
    void Read(void* party, BitStream* stream) override; // 0x823D34F8
    int32_t GetType() override;                            // 0x826B6478, 3
    std::string FormatText(int32_t html) override;            // 0x823D3578
    void Destroy(int32_t flags) override;                  // 0x823D3B90, marks the key dead
    bool TakeStateFrom(Entity* entity) override;                 // 0x823D3620
    bool ApplyStateTo(Entity* entity) override;                 // 0x823D3700

    NetObjKey vehicleKey = kNoNetObjKey; // 0x0C, the vehicle's
    uint32_t seatIndex = 0; // 0x14, the seat's index in the vehicle's blocks
    uint8_t boardedAtOnce = 0;      // 0x18, the actor's 0xC44 byte
};

// "banjoactorNetObjVDTStateLastHitBy_c", vtable 0x82121E7C, 20 bytes on the Xbox: the state and the avatar that last
// hit the actor.
class BanjoactorNetObjVDTStateLastHitBy : public ActorNetObjVDTStateDefault
{
public:
    void Write(void* party, BitStream* stream) override; // 0x823D3BE0
    void Read(void* party, BitStream* stream) override; // 0x823D3C48
    int32_t GetType() override;                            // 0x826BBF00, 6
    std::string FormatText(int32_t html) override;            // 0x823D3C90
    void Destroy(int32_t flags) override;                  // 0x823D3B90, marks the key dead
    bool TakeStateFrom(Entity* entity) override;                 // 0x823D3D20
    bool ApplyStateTo(Entity* entity) override;                 // 0x823D3D98

    NetObjKey lastHitByKey = kNoNetObjKey; // 0x0C, the avatar's; without isValid there's none
};

// "banjoactorNetObjVDTStateKnockDown_c", vtable 0x82121E28, 48 bytes on the Xbox: a LastHitBy state with the
// velocity of the hit.
class BanjoactorNetObjVDTStateKnockDown : public BanjoactorNetObjVDTStateLastHitBy
{
public:
    void Write(void* party, BitStream* stream) override; // 0x823D38A0
    void Read(void* party, BitStream* stream) override; // 0x823D3910
    int32_t GetType() override;                            // 0x826BC6E0, 5
    std::string FormatText(int32_t html) override;            // 0x823D3968
    void Destroy(int32_t flags) override;                  // 0x823D3B90, marks the key dead
    bool TakeStateFrom(Entity* entity) override;                 // 0x823D3A58
    bool ApplyStateTo(Entity* entity) override;                 // 0x823D3AB0

    Vec4 hitVelocity{}; // 0x20, the hit's velocity
};

ActorNetObjVDTStateDefault* ActorNetObjVDTStateDefault_Create();                     // 0x824B6EA0
BanjoactorNetObjVDTStateDriveVehicle* BanjoactorNetObjVDTStateDriveVehicle_Create(); // 0x824B6EF8
BanjoactorNetObjVDTStateDriveBuggy* BanjoactorNetObjVDTStateDriveBuggy_Create();     // 0x824B6F78
BanjoactorNetObjVDTStateKnockDown* BanjoactorNetObjVDTStateKnockDown_Create();       // 0x824B6FF0
BanjoactorNetObjVDTStateLastHitBy* BanjoactorNetObjVDTStateLastHitBy_Create();       // 0x824B7070
// The block's index in the vehicle net object's blocks, or -1; the Xbox's checked iterators trap on a broken list.
int32_t VehicleNetObj_FindBlockIndex(const MultiplayerObject* vehicle, const struct VehicleSeat* block); // 0x825F2600
