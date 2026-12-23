#pragma once

#include <cstdint>
#include <deque>

#include "core/math.h"
#include "game/avatar_net_object.h"
#include "game/multiplayer.h"

struct AvatarProjectile;
struct Entity;
struct Profile;
struct VehicleBlock;

// The net objects of the avatars no actor or vehicle is: props, balls, hoops and projectiles. The buggies' is in
// avatar_buggy_net.h.

// A prop's (vtable 0x8211E598, 34 slots), 384 bytes on the Xbox: "propsNetObj_c", class 5. Its fields are a
// PropNetFields.
class PropsNetObj : public AvatarNetObj
{
public:
    explicit PropsNetObj(MultiplayerSession* party);        // inlined in 0x8236F638
    explicit PropsNetObj(const RemoteObjectParams* params); // a remote one, inlined in 0x8235F790
    ~PropsNetObj();

    void vf0(int32_t flags) override; // 0x823FDB70
    bool vf5() override;              // 0x826B9BD0
    uint16_t vf14() override;         // 0x826BC6E0, 5
    bool vf31() override;             // 0x826B9BD0
};

// A ball's (vtable 0x82122F30, 34 slots), 384 bytes on the Xbox: "entityAvatarBallNetObj_c", class 12. Its fields
// are a BallNetFields, whose lastContactId is the last player to touch it.
class EntityAvatarBallNetObj : public AvatarNetObj
{
public:
    explicit EntityAvatarBallNetObj(MultiplayerSession* party);        // inlined in 0x823F30C0
    explicit EntityAvatarBallNetObj(const RemoteObjectParams* params); // a remote one, inlined in 0x824C08D0
    ~EntityAvatarBallNetObj();

    using AvatarNetObj::vf24;

    void vf0(int32_t flags) override;     // 0x823F3138
    bool vf5() override;                  // 0x826B9BD0
    MultiplayerObject_vf8 vf8() override; // 0x823F31A0
    uint16_t vf14() override;             // 0x82299350, 12
    void vf24(Profile* player) override;  // 0x823F31D0
    bool vf31() override;                 // 0x826B9BD0
};

// A projectile's (vtable 0x82123620, 34 slots), 416 bytes on the Xbox: "entityAvatarProjectileNetObj_c", class 13.
// Its fields are a ProjectileNetFields.
class EntityAvatarProjectileNetObj : public AvatarNetObj
{
public:
    explicit EntityAvatarProjectileNetObj(MultiplayerSession* party);        // inlined in 0x82411CD8
    explicit EntityAvatarProjectileNetObj(const RemoteObjectParams* params); // a remote one, inlined in 0x824C0A10
    ~EntityAvatarProjectileNetObj();

    void vf0(int32_t flags) override;     // 0x824167F8
    bool vf5() override;                  // 0x826B9BC8
    MultiplayerObject_vf8 vf8() override; // 0x82417240, {0, 23}: it never changes owner
    bool vf13(NetMachine* link) override; // 0x82417258, once a turn of g_localProjectileNetObjs
    uint16_t vf14() override;             // 0x828B0D88, 13
    bool vf17() override;                 // 0x82416908, launches one of its firing block's own projectiles
    intptr_t vf18() override;             // 0x82416A28, ends its projectile
    bool vf19() override;                 // 0x82416A60, sends its firing block's key
    uint32_t vf25() override;             // 0x826B9BC8, 0
    bool vf27() override;                 // 0x82416EA8
    bool vf28() override;                 // 0x82416ED0
    bool vf29() override;                 // 0x82416E78
    bool vf30() override;                 // 0x826B9BD0
    bool vf32() override;                 // 0x826B9BD0

    AvatarProjectile* GetProjectile() const;

    // On the Xbox over MultiplayerObject's pendingState and unk184.
    uint32_t overTime = 0;          // 0x180, SystemClock milliseconds when it hit or ran out
    uint8_t isOver = 0;             // 0x184, set then, and on the other machines once they saw it
    uint8_t peerUpdateDue[16] = {}; // 0x185, per peer slot; ReplaySaving_Update sets all as it moves it to the back
};
extern std::deque<EntityAvatarProjectileNetObj*> g_localProjectileNetObjs; // 0x82E1BEAC, the local ones

// A hoop's (vtable 0x821238B8, 34 slots), 384 bytes on the Xbox: "entityAvatarHoopNetObj_c", class 15. Its fields
// are a BallNetFields.
class EntityAvatarHoopNetObj : public AvatarNetObj
{
public:
    explicit EntityAvatarHoopNetObj(MultiplayerSession* party);        // inlined in 0x82434B58
    explicit EntityAvatarHoopNetObj(const RemoteObjectParams* params); // a remote one, inlined in 0x824C0C68
    ~EntityAvatarHoopNetObj();

    void vf0(int32_t flags) override;     // 0x82434BD0
    bool vf5() override;                  // 0x826B9BD0
    MultiplayerObject_vf8 vf8() override; // 0x82434C38, {0, 25}
    uint16_t vf14() override;             // 0x82A57B08, 15
};

MultiplayerObject* EntityAvatarBallNetObj_New(MultiplayerSession* party); // 0x823F30C0, a new one of the party's
// Port-only: likewise, for the slots 4 that inline them.
MultiplayerObject* PropsNetObj_New(MultiplayerSession* party);
EntityAvatarProjectileNetObj* EntityAvatarProjectileNetObj_New(MultiplayerSession* party); // not in a list yet
MultiplayerObject* EntityAvatarHoopNetObj_New(MultiplayerSession* party);

// Launches one of the firing block's projectiles as its fields say and gives it that one; false when none is idle.
bool EntityAvatarProjectileNetObj_vf17_helper(EntityAvatarProjectileNetObj* net, MultiplayerObject* blockNet); // 0x824177B8
// Launches the first of the weapon's remote projectiles at rest without a net object, or gives null.
AvatarProjectile* EntityAvatarProjectileNetObj_vf17_helper_82626070(VehicleBlock* block, const Vec4* position,
                                                     const Vec4* rotation, const Vec4* velocity); // 0x82626070
// Frees the projectile's net object, or lets go of a remote one, and ends its flight.
void WeaponBlockNetObject_vf9_helper(AvatarProjectile* projectile); // 0x824178A8
