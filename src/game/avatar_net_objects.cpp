#include "game/avatar_net_objects.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

#include "core/memory.h"
#include "game/avatar_net_fields.h"
#include "game/avatar_projectile.h"
#include "game/entity.h"
#include "game/net_actor_fields.h"
#include "game/net_vectors.h"
#include "game/profiles.h"
#include "game/session.h"

namespace
{
constexpr uint16_t kPropObjectClass = 5;
constexpr uint16_t kBallObjectClass = 12;
constexpr uint16_t kProjectileObjectClass = 13;
constexpr uint16_t kHoopObjectClass = 15;
constexpr float kNearZero = 0.15f; // unk_821003C8 + 0x10

ProjectileNetFields* ProjectileFields(const MultiplayerObject* net)
{
    return static_cast<ProjectileNetFields*>(net->fields);
}

bool NearZero(const Vec4& v)
{
    return std::fabs(v.x) <= kNearZero && std::fabs(v.y) <= kNearZero && std::fabs(v.z) <= kNearZero;
}

// Ends the flight of one that was launched.
void EndFlight(AvatarProjectile* projectile)
{
    if (projectile->state == kProjectileState1)
        entityAvatarProjectile_SetState(projectile, kProjectileState0);
    else if (projectile->state == kProjectileState2)
        entityAvatarProjectile_SetState(projectile, kProjectileState4);
}
} // namespace

PropsNetObj::PropsNetObj(MultiplayerSession* party) : AvatarNetObj(party, kPropObjectClass)
{
}

PropsNetObj::PropsNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
}

PropsNetObj::~PropsNetObj() = default;

// 0x823FDB70, shared
void PropsNetObj::vf0(int32_t flags)
{
    this->~PropsNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool PropsNetObj::vf5()
{
    return true;
}

// 0x826BC6E0
uint16_t PropsNetObj::vf14()
{
    return kPropObjectClass;
}

// 0x826B9BD0
bool PropsNetObj::vf31()
{
    return true;
}

EntityAvatarBallNetObj::EntityAvatarBallNetObj(MultiplayerSession* party) : AvatarNetObj(party, kBallObjectClass)
{
}

EntityAvatarBallNetObj::EntityAvatarBallNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
}

EntityAvatarBallNetObj::~EntityAvatarBallNetObj() = default;

// 0x823F3138
// 0x823F3328, from the 0x68 sub-object
void EntityAvatarBallNetObj::vf0(int32_t flags)
{
    this->~EntityAvatarBallNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool EntityAvatarBallNetObj::vf5()
{
    return true;
}

// 0x823F31A0, shared
MultiplayerObject_vf8 EntityAvatarBallNetObj::vf8()
{
    return AvatarNetObj::vf8();
}

// 0x82299350
uint16_t EntityAvatarBallNetObj::vf14()
{
    return kBallObjectClass;
}

// 0x823F31D0
void EntityAvatarBallNetObj::vf24(Profile* player)
{
    NetField_SetByteInRange(&static_cast<BallNetFields*>(fields)->lastContactId,
                            static_cast<uint8_t>(Session_LookupPlayerValue(player)));
}

// 0x826B9BD0
bool EntityAvatarBallNetObj::vf31()
{
    return true;
}

EntityAvatarProjectileNetObj::EntityAvatarProjectileNetObj(MultiplayerSession* party) : AvatarNetObj(party, kProjectileObjectClass)
{
}

EntityAvatarProjectileNetObj::EntityAvatarProjectileNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
}

EntityAvatarProjectileNetObj::~EntityAvatarProjectileNetObj()
{
    const auto found = std::find(g_localProjectileNetObjs.begin(), g_localProjectileNetObjs.end(), this);
    if (NetObj_IsLocal(this) && found != g_localProjectileNetObjs.end())
        g_localProjectileNetObjs.erase(found);
}

// 0x824167F8
// 0x82418230, from the 0x68 sub-object
void EntityAvatarProjectileNetObj::vf0(int32_t flags)
{
    this->~EntityAvatarProjectileNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool EntityAvatarProjectileNetObj::vf5()
{
    return false;
}

// 0x82417240
MultiplayerObject_vf8 EntityAvatarProjectileNetObj::vf8()
{
    return {0, 23};
}

// 0x82417258
bool EntityAvatarProjectileNetObj::vf13(NetMachine* link)
{
    return std::exchange(peerUpdateDue[link->peerSlot], uint8_t{0}) != 0;
}

// 0x828B0D88
uint16_t EntityAvatarProjectileNetObj::vf14()
{
    return kProjectileObjectClass;
}

// 0x82416908. One that's already over when its message arrives isn't launched.
bool EntityAvatarProjectileNetObj::vf17()
{
    if (!g_canMakeNetEntities)
        return false;
    ProjectileNetFields* const fields = ProjectileFields(this);
    NetObjKey key;
    Common_util_82356E58(&key, &fields->firingBlockKey);
    MultiplayerObject* const block = Class821638AC_FindNetObj(party->netObjects, &key);
    if (!block || static_cast<uint8_t>(fields->isExpired.vf14()))
        return false;
    Vec4 position{};
    NetField_ReadPosition(&fields->explosionPosition, &position.x);
    if (!NearZero(position) || EntityAvatarProjectileNetObj_util_82417278(this))
        return false;
    return EntityAvatarProjectileNetObj_vf17_helper(this, block);
}

// 0x82416A28
intptr_t EntityAvatarProjectileNetObj::vf18()
{
    if (AvatarProjectile* const projectile = GetProjectile())
        EndFlight(projectile);
    return 0;
}

// 0x82416A60. The Xbox takes a firing block to have its net object, and returns whatever its last call left.
bool EntityAvatarProjectileNetObj::vf19()
{
    AvatarNetObj::vf19();
    if (!NetObj_IsLocal(this))
        return true;
    if (const VehicleBlock* const block = GetProjectile()->firingBlock)
    {
        if (block->netObject)
        {
            const NetObjKey key = block->netObject->key;
            Common_util_82356EC0(&ProjectileFields(this)->firingBlockKey, &key);
        }
    }
    return true;
}

// 0x826B9BC8
uint32_t EntityAvatarProjectileNetObj::vf25()
{
    return 0;
}

// 0x82416EA8
bool EntityAvatarProjectileNetObj::vf27()
{
    const AvatarProjectile* const projectile = GetProjectile();
    return projectile->state != kProjectileState0 && !projectile->unkD04;
}

// 0x82416ED0
bool EntityAvatarProjectileNetObj::vf28()
{
    return GetProjectile()->unkD04 == 0;
}

// 0x82416E78
bool EntityAvatarProjectileNetObj::vf29()
{
    const AvatarProjectile* const projectile = GetProjectile();
    return projectile && !projectile->unkD04 && projectile->takesBodyFromAsset;
}

// 0x826B9BD0
bool EntityAvatarProjectileNetObj::vf30()
{
    return true;
}

// 0x826B9BD0
bool EntityAvatarProjectileNetObj::vf32()
{
    return true;
}

AvatarProjectile* EntityAvatarProjectileNetObj::GetProjectile() const
{
    return static_cast<AvatarProjectile*>(GetEntity());
}

EntityAvatarHoopNetObj::EntityAvatarHoopNetObj(MultiplayerSession* party) : AvatarNetObj(party, kHoopObjectClass)
{
}

EntityAvatarHoopNetObj::EntityAvatarHoopNetObj(const RemoteObjectParams* params) : AvatarNetObj(params)
{
}

EntityAvatarHoopNetObj::~EntityAvatarHoopNetObj() = default;

// 0x82434BD0
// 0x82434CD0, from the 0x68 sub-object
void EntityAvatarHoopNetObj::vf0(int32_t flags)
{
    this->~EntityAvatarHoopNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool EntityAvatarHoopNetObj::vf5()
{
    return true;
}

// 0x82434C38
MultiplayerObject_vf8 EntityAvatarHoopNetObj::vf8()
{
    return {0, 25};
}

// 0x82A57B08
uint16_t EntityAvatarHoopNetObj::vf14()
{
    return kHoopObjectClass;
}

// 0x823F30C0
MultiplayerObject* EntityAvatarBallNetObj_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(EntityAvatarBallNetObj));
    return block ? new (block) EntityAvatarBallNetObj(party) : nullptr;
}

MultiplayerObject* PropsNetObj_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(PropsNetObj));
    return block ? new (block) PropsNetObj(party) : nullptr;
}

EntityAvatarProjectileNetObj* EntityAvatarProjectileNetObj_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(EntityAvatarProjectileNetObj));
    return block ? new (block) EntityAvatarProjectileNetObj(party) : nullptr;
}

MultiplayerObject* EntityAvatarHoopNetObj_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(EntityAvatarHoopNetObj));
    return block ? new (block) EntityAvatarHoopNetObj(party) : nullptr;
}

// 0x824177B8
bool EntityAvatarProjectileNetObj_vf17_helper(EntityAvatarProjectileNetObj* net, MultiplayerObject* blockNet)
{
    if (!blockNet->linkedObject)
        return false;
    ProjectileNetFields* const fields = ProjectileFields(net);
    Vec4 position{};
    Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f};
    Vec4 velocity{};
    NetField_ReadPosition(&fields->position, &position.x);
    NetField_ReadRotation(&fields->rotation, &rotation);
    NetField_ReadVec3Mag7(&fields->linearVelocity, &velocity.x);
    AvatarProjectile* const projectile = EntityAvatarProjectileNetObj_vf17_helper_82626070(
        reinterpret_cast<VehicleBlock*>(blockNet->linkedObject), &position, &rotation, &velocity);
    if (!projectile)
        return false;
    auto* const object = reinterpret_cast<Object*>(projectile);
    NetObj_SetLinkedObject(net, object);
    object->netObject = net;
    object->isNetworked = 1;
    net->vf19();
    return true;
}

// 0x82626070
AvatarProjectile* EntityAvatarProjectileNetObj_vf17_helper_82626070(VehicleBlock* block, const Vec4* position,
                                                     const Vec4* rotation, const Vec4* velocity)
{
    AvatarProjectile* projectile = nullptr;
    for (Entity* const entity : block->remoteProjectiles)
    {
        auto* const candidate = static_cast<AvatarProjectile*>(entity);
        if (candidate && candidate->state == kProjectileState0 && !candidate->netObject)
        {
            projectile = candidate;
            break;
        }
    }
    if (!projectile || (g_isOnline && !projectile->world))
        return nullptr;
    const bool still = velocity->x == 0.0f && velocity->y == 0.0f && velocity->z == 0.0f;
    const Vec4 direction = still ? Vec4{0.0f, 1.0f, 0.0f, 0.0f} : Vec3_Normalize(*velocity);
    Common_util_82410E60(projectile, position, rotation, &direction, velocity, 0, 0, nullptr, nullptr, true);
    return projectile;
}

// 0x824178A8
void WeaponBlockNetObject_vf9_helper(AvatarProjectile* projectile)
{
    if (MultiplayerObject* const net = projectile->netObject)
    {
        if (NetObj_IsLocal(net))
        {
            net->vf0(1);
            projectile->netObject = nullptr;
        }
        else
        {
            projectile->netObject = nullptr;
            NetObj_SetLinkedObject(net, nullptr);
        }
    }
    EndFlight(projectile);
}
