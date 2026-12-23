#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/actor_net_states.h"
#include "game/avatar_net_object.h"
#include "game/multiplayer.h"

struct Entity;

// An actor's net object (vtable 0x8210D358, 39 slots), 416 bytes on the Xbox: "actorNetObj_c", class 4. Its fields
// are a ActorNetFields.
class ActorNetObj : public AvatarNetObj
{
public:
    ActorNetObj(MultiplayerSession* party, uint16_t classId); // inlined in 0x823D17A8
    explicit ActorNetObj(const RemoteObjectParams* params);   // a remote one, inlined in 0x8235F620
    ~ActorNetObj();

    void vf0(int32_t flags) override;                        // 0x8227EA90
    bool vf5() override;                                     // 0x826B9BC8
    MultiplayerObject_vf8 vf8() override;                    // 0x823F31A0
    uint16_t vf14() override;                                // 0x826B6860, 4
    bool vf17() override;                                    // 0x8227EAF8, makes its actor from its asset alone
    bool vf19() override;                                    // 0x8227EBC8, sends its actor's state or, remote, takes it
    bool vf26() override;                                    // 0x8227F158, puts the state in its actor
    void vf33(const Vec4& position) override;                // 0x8227F400
    virtual int32_t vf34();                                  // 0x826B9BC8, 0; a player's gives its player value
    virtual bool vf35();                                     // 0x8227F080, its "True Player" field
    virtual ActorNetObjVDTStateDefault* vf36(int32_t state); // 0x8227F0C0, the value for the state, which vf5 fills
    virtual bool vf37(int32_t state);                        // 0x826B9BD0, true: whether state may move its actor
    virtual bool vf38();                                     // 0x826B9BD0, true

    // Over MultiplayerObject's unk184 on the Xbox; its pendingState is the state value yet to send.
    int32_t appliedState = 0; // 0x184, the state vf26 last put its actor in
    int32_t nextState = 0;    // 0x188, a state its remote actor is put in before the field's, 0 for none
    uint64_t stateDueTime;    // 0x190, SystemClock milliseconds when made, then 300 past a new state's
    uint8_t hasNewState = 1;  // 0x198, set by a new state
};

MultiplayerObject* ActorNetObj_New(MultiplayerSession* party); // port-only: a new one of the party's, for 0x8227CDE8
// Its step: sends the state still waiting, or puts its actor in the one the field has.
void actor_Slot5_helper_8227ED48(MultiplayerObject* net); // 0x8227ED48
// Puts the state field's value in the entity while vf37 lets it; whether it took.
bool actor_util_8227F170(ActorNetObj* net, Entity* entity); // 0x8227F170

// A player's or gruntbot's net object (vtable 0x82121CA0, 39 slots), 448 bytes on the Xbox: "banjoactorNetObj_c",
// class 8. Its fields are a BanjoactorNetFields, whose isLiveChallengeParticipant is set for one a Live player drives.
class BanjoactorNetObj : public ActorNetObj
{
public:
    explicit BanjoactorNetObj(MultiplayerSession* party);        // 0x823D17A8
    explicit BanjoactorNetObj(const RemoteObjectParams* params); // 0x823D18D0, a remote one
    ~BanjoactorNetObj(); // 0x823D19A0, tells the world its player left

    void vf0(int32_t flags) override;        // 0x823D1878
    bool vf7() override;                     // 0x826B9BC8
    MultiplayerObject_vf8 vf8() override;    // 0x823D1E20
    void vf9(NetMachine* oldOwner) override; // 0x823D1EE0
    uint16_t vf14() override;                // 0x82A6AA10, 8
    bool vf16() override;                    // 0x823D1FE8
    bool vf17() override;                    // 0x823D1AD8, makes its actor from its fields
    bool vf19() override;                    // 0x823D1D60
    uint32_t vf25() override;                // 0x823D2C78, 1 while its actor isn't in a vehicle
    bool vf27() override;                    // 0x826B9BC8
    bool vf28() override;                    // 0x823D2C90
    bool vf29() override;                    // 0x823D2D68
    bool vf31() override;                    // 0x823D2D68
    int32_t vf34() override;                 // 0x823D2C58
    bool vf37(int32_t state) override;       // 0x823D2B30
    bool vf38() override;                    // 0x823D2C08

    // MultiplayerObject has player, the player's net object, and actorFlags to freeze. actorFlags[3] is set for a
    // gruntbot that brings its own buggy.
    AssetId mindAsset = 0;       // 0x1A0, its actor's mind
    AssetId strategyAsset = 0;   // 0x1A4, its strategy
    uint8_t takenFromRemote = 0; // 0x1A8, set once it came to this machine from another
};
