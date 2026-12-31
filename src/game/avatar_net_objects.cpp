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
    if (projectile->state == kProjectileStateLaunched)
        entityAvatarProjectile_SetState(projectile, kProjectileStateIdle);
    else if (projectile->state == kProjectileStateFlight)
        entityAvatarProjectile_SetState(projectile, kProjectileStateTimedOut);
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
void PropsNetObj::Destroy(int32_t flags)
{
    this->~PropsNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool PropsNetObj::CanPassToHost()
{
    return true;
}

// 0x826BC6E0
uint16_t PropsNetObj::GetClassId()
{
    return kPropObjectClass;
}

// 0x826B9BD0
bool PropsNetObj::ClaimsWhenTouched()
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
void EntityAvatarBallNetObj::Destroy(int32_t flags)
{
    this->~EntityAvatarBallNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool EntityAvatarBallNetObj::CanPassToHost()
{
    return true;
}

// 0x823F31A0, shared
NetObjOwnershipPermission EntityAvatarBallNetObj::GetOwnershipPermission()
{
    return AvatarNetObj::GetOwnershipPermission();
}

// 0x82299350
uint16_t EntityAvatarBallNetObj::GetClassId()
{
    return kBallObjectClass;
}

// 0x823F31D0
void EntityAvatarBallNetObj::OnTouchedByPlayer(Profile* player)
{
    NetField_SetByteInRange(&static_cast<BallNetFields*>(fields)->lastContactId,
                            static_cast<uint8_t>(Session_LookupPlayerValue(player)));
}

// 0x826B9BD0
bool EntityAvatarBallNetObj::ClaimsWhenTouched()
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
void EntityAvatarProjectileNetObj::Destroy(int32_t flags)
{
    this->~EntityAvatarProjectileNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BC8
bool EntityAvatarProjectileNetObj::CanPassToHost()
{
    return false;
}

// 0x82417240
NetObjOwnershipPermission EntityAvatarProjectileNetObj::GetOwnershipPermission()
{
    return {0, 23};
}

// 0x82417258
bool EntityAvatarProjectileNetObj::ShouldSendUpdateTo(NetMachine* link)
{
    return std::exchange(peerUpdateDue[link->peerSlot], uint8_t{0}) != 0;
}

// 0x828B0D88
uint16_t EntityAvatarProjectileNetObj::GetClassId()
{
    return kProjectileObjectClass;
}

// 0x82416908. One that's already over when its message arrives isn't launched.
bool EntityAvatarProjectileNetObj::CreateLinkedObject()
{
    if (!g_canMakeNetEntities)
        return false;
    ProjectileNetFields* const fields = ProjectileFields(this);
    NetObjKey key;
    NetField_ReadObjKey(&key, &fields->firingBlockKey);
    MultiplayerObject* const block = PartyNetObjects_Find(party->netObjects, &key);
    if (!block || static_cast<uint8_t>(fields->isExpired.GetLocalValue()))
        return false;
    Vec4 position{};
    NetField_ReadPosition(&fields->explosionPosition, &position.x);
    if (!NearZero(position) || EntityAvatarProjectileNetObj_HasHitNetObject(this))
        return false;
    return EntityAvatarProjectileNetObj_FireFromBlock(this, block);
}

// 0x82416A28
void EntityAvatarProjectileNetObj::DestroyLinkedObject()
{
    if (AvatarProjectile* const projectile = GetProjectile())
        EndFlight(projectile);
}

// 0x82416A60. The Xbox takes a firing block to have its net object.
void EntityAvatarProjectileNetObj::OnObjectLinked()
{
    AvatarNetObj::OnObjectLinked();
    if (!NetObj_IsLocal(this))
        return;
    if (const VehicleBlock* const block = GetProjectile()->firingBlock)
    {
        if (block->netObject)
        {
            const NetObjKey key = block->netObject->key;
            NetField_WriteObjKey(&ProjectileFields(this)->firingBlockKey, &key);
        }
    }
}

// 0x826B9BC8
bool EntityAvatarProjectileNetObj::WarpsOnFarMoves()
{
    return false;
}

// 0x82416EA8
bool EntityAvatarProjectileNetObj::SendsTransform()
{
    const AvatarProjectile* const projectile = GetProjectile();
    return projectile->state != kProjectileStateIdle && !projectile->skipsNetTransform;
}

// 0x82416ED0
bool EntityAvatarProjectileNetObj::TakesTransform()
{
    return GetProjectile()->skipsNetTransform == 0;
}

// 0x82416E78
bool EntityAvatarProjectileNetObj::MovesThroughActuator()
{
    const AvatarProjectile* const projectile = GetProjectile();
    return projectile && !projectile->skipsNetTransform && projectile->takesBodyFromAsset;
}

// 0x826B9BD0
bool EntityAvatarProjectileNetObj::ExtrapolatesFromLastSample()
{
    return true;
}

// 0x826B9BD0
bool EntityAvatarProjectileNetObj::UsesSentVelocity()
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
void EntityAvatarHoopNetObj::Destroy(int32_t flags)
{
    this->~EntityAvatarHoopNetObj();
    if (flags & 1)
        Mem_Free(this);
}

// 0x826B9BD0
bool EntityAvatarHoopNetObj::CanPassToHost()
{
    return true;
}

// 0x82434C38
NetObjOwnershipPermission EntityAvatarHoopNetObj::GetOwnershipPermission()
{
    return {0, 25};
}

// 0x82A57B08
uint16_t EntityAvatarHoopNetObj::GetClassId()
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
bool EntityAvatarProjectileNetObj_FireFromBlock(EntityAvatarProjectileNetObj* net, MultiplayerObject* blockNet)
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
    AvatarProjectile* const projectile = vehicleBlockWeapon_FireRemoteProjectile(
        reinterpret_cast<VehicleBlock*>(blockNet->linkedObject), &position, &rotation, &velocity);
    if (!projectile)
        return false;
    auto* const object = reinterpret_cast<Object*>(projectile);
    NetObj_SetLinkedObject(net, object);
    object->netObject = net;
    object->isNetworked = 1;
    net->OnObjectLinked();
    return true;
}

// 0x82626070
AvatarProjectile* vehicleBlockWeapon_FireRemoteProjectile(VehicleBlock* block, const Vec4* position,
                                                     const Vec4* rotation, const Vec4* velocity)
{
    AvatarProjectile* projectile = nullptr;
    for (Entity* const entity : block->remoteProjectiles)
    {
        auto* const candidate = static_cast<AvatarProjectile*>(entity);
        if (candidate && candidate->state == kProjectileStateIdle && !candidate->netObject)
        {
            projectile = candidate;
            break;
        }
    }
    if (!projectile || (g_isOnline && !projectile->world))
        return nullptr;
    const bool still = velocity->x == 0.0f && velocity->y == 0.0f && velocity->z == 0.0f;
    const Vec4 direction = still ? Vec4{0.0f, 1.0f, 0.0f, 0.0f} : Vec3_Normalize(*velocity);
    entityAvatarProjectile_Launch(projectile, position, rotation, &direction, velocity, 0, 0, nullptr, nullptr, true);
    return projectile;
}

// 0x824178A8
void AvatarProjectile_EndFlightAndNetObject(AvatarProjectile* projectile)
{
    if (MultiplayerObject* const net = projectile->netObject)
    {
        if (NetObj_IsLocal(net))
        {
            net->Destroy(1);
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
