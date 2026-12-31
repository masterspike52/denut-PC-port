#include "game/net_object_factories.h"

#include <new>

#include "core/memory.h"
#include "game/actor_net_object.h"
#include "game/avatar_buggy_net.h"
#include "game/avatar_net_fields.h"
#include "game/avatar_net_object.h"
#include "game/avatar_net_objects.h"
#include "game/multiplayer.h"
#include "game/net_actor_fields.h"
#include "game/net_base_fields.h"
#include "game/net_defs.h"
#include "game/net_game_fields.h"
#include "game/net_linked_object.h"
#include "game/net_vehicle_fields.h"
#include "game/party_slave.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_net_object.h"

namespace
{
// A remote object, which its constructor hands to its party; null with the heap out.
template <class T>
T* MakeRemote(const RemoteObjectParams* params)
{
    void* const block = Mem_Alloc(sizeof(T));
    return block ? new (block) T(params) : nullptr;
}
} // namespace

// 0x8235F6C8
void NetObj_Destroy(MultiplayerObject* object)
{
    if (object->linkedObject)
        object->linkedObject->netObject = nullptr;
    if (!NetObj_IsLocal(object))
        static_cast<ObjNetObj*>(object)->DestroyLinkedObject();
    object->Destroy(1);
}

// 0x8235F4E0
void ObjNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<ObjNetObj>(params);
}

// 0x8235F530
NetFieldBlock* ObjNetFields_Create(MultiplayerObject* object)
{
    return new ObjNetFields(object);
}

// 0x8235F580
void AvatarNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<AvatarNetObj>(params);
}

// 0x8235F5D0
NetFieldBlock* AvatarNetFields_Create(MultiplayerObject* object)
{
    return new AvatarNetFields(object);
}

// 0x8235F620
void ActorNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<ActorNetObj>(params);
}

// 0x8235F740
NetFieldBlock* ActorNetFields_Create(MultiplayerObject* object)
{
    return new ActorNetFields(object);
}

// 0x8235F790
void PropsNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<PropsNetObj>(params);
}

// 0x8235F808
NetFieldBlock* PropNetFields_Create(MultiplayerObject* object)
{
    return new PropNetFields(object);
}

// 0x8235F870
void LiveNetObject_Create(RemoteObjectParams* params)
{
    MakeRemote<LiveNetObject>(params);
}

// 0x8235F8D8
NetFieldBlock* LiveNetFields_Create(MultiplayerObject* object)
{
    return new NetObjectFields(object);
}

// 0x8235F9C8
NetFieldBlock* LobbyNetFields_Create(MultiplayerObject* object)
{
    return new LobbyNetFields(object);
}

// 0x824C0568
void banjoactorNetObj_c_Create(RemoteObjectParams* params)
{
    MakeRemote<BanjoactorNetObj>(params);
}

// 0x824C05B8
NetFieldBlock* BanjoactorNetFields_Create(MultiplayerObject* object)
{
    return new BanjoactorNetFields(object);
}

// 0x824C0608
void VehicleNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<VehicleNetObj>(params);
}

// 0x824C0658
NetFieldBlock* VehicleNetFields_Create(MultiplayerObject* object)
{
    return new VehicleNetFields(object);
}

// 0x824C06A8
void VehicleBlockNetObject_Create(RemoteObjectParams* params)
{
    MakeRemote<VehicleBlockNetObject>(params);
}

// 0x824C0760
NetFieldBlock* VehicleBlockNetFields_Create(MultiplayerObject* object)
{
    return new VehicleBlockNetFields(object);
}

// 0x824C07B0
void WeaponBlockNetObject_Create(RemoteObjectParams* params)
{
    MakeRemote<WeaponBlockNetObject>(params);
}

// 0x824C0868
NetFieldBlock* WeaponBlockNetFields_Create(MultiplayerObject* object)
{
    return new WeaponBlockNetFields(object);
}

// 0x824C08D0
void EntityAvatarBallNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<EntityAvatarBallNetObj>(params);
}

// 0x824C0948
NetFieldBlock* BallNetFields_Create(MultiplayerObject* object)
{
    return new BallNetFields(object);
}

// 0x824C0A10
void EntityAvatarProjectileNetObj_Create(RemoteObjectParams* params)
{
    EntityAvatarProjectileNetObj* const object = MakeRemote<EntityAvatarProjectileNetObj>(params);
    if (object && NetObj_IsLocal(object))
        g_localProjectileNetObjs.push_back(object);
}

// 0x824C0AD0
NetFieldBlock* ProjectileNetFields_Create(MultiplayerObject* object)
{
    return new ProjectileNetFields(object);
}

// 0x824C0C68
void EntityAvatarHoopNetObj_Create(RemoteObjectParams* params)
{
    MakeRemote<EntityAvatarHoopNetObj>(params);
}

// 0x824C0CE0
void VehicleBlockWeaponNetObjControls_Create(RemoteObjectParams* params)
{
    MakeRemote<VehicleBlockWeaponNetObjControls>(params);
}

// 0x824C0D58
NetFieldBlock* WeaponControlsNetFields_Create(MultiplayerObject* object)
{
    return new WeaponControlsNetFields(object);
}

// 0x824C0E58
NetFieldBlock* MatchLobbyNetFields_Create(MultiplayerObject* object)
{
    return new MatchLobbyNetFields(object);
}

// 0x824C0EA8
void LevelGameObject_Create(RemoteObjectParams* params)
{
    MakeRemote<LevelGameObject>(params);
}

// 0x824C0F70
NetFieldBlock* LevelGameNetFields_Create(MultiplayerObject* object)
{
    return new LevelGameNetFields(object);
}

// 0x825D97B8
MultiplayerObject* VehicleNetObj_New(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(VehicleNetObj));
    return block ? new (block) VehicleNetObj(party) : nullptr;
}

// 0x82CEF4F0
void Network_FillBaseNetObjectClasses()
{
    g_baseNetObjectClasses[0] = {"objNetObj_c", ObjNetObj_Create, NetObj_Destroy,
                       ObjNetFields_Create, new ObjNetFieldDescs(), 2, 1, 0};
    g_baseNetObjectClasses[1] = {"avatarNetObj_c", AvatarNetObj_Create, NetObj_Destroy,
                       AvatarNetFields_Create, new AvatarNetFieldDescs(), 3, 8, 0};
    g_baseNetObjectClasses[2] = {"actorNetObj_c", ActorNetObj_Create, NetObj_Destroy,
                       ActorNetFields_Create, new ActorNetFieldDescs(), 4, 1, 0};
    g_baseNetObjectClasses[3] = {"propsNetObj_c", PropsNetObj_Create, NetObj_Destroy,
                       PropNetFields_Create, new PropNetFieldDescs(), 5, 8, 0};
    g_baseNetObjectClasses[4] = {"liveNetObj_c", LiveNetObject_Create, nullptr,
                       LiveNetFields_Create, new LiveNetFieldDescs(), 6, 1, 0};
    g_baseNetObjectClasses[5] = {"liveGroupNetObj_c", LobbyNetObject_Create, nullptr,
                       LobbyNetFields_Create, new LobbyNetFieldDescs(), 7, 1, 0};
}

// 0x82CF06C8
void Network_FillGameNetObjectClasses()
{
    g_gameNetObjectClasses[0] = {"banjoactorNetObj_c", banjoactorNetObj_c_Create, NetObj_Destroy,
                       BanjoactorNetFields_Create, new BanjoactorNetFieldDescs(), 8, 16, 0};
    g_gameNetObjectClasses[1] = {"vehicleNetObj_c", VehicleNetObj_Create, NetObj_Destroy,
                       VehicleNetFields_Create, new VehicleNetFieldDescs(), 9, 8, 1};
    g_gameNetObjectClasses[2] = {"vehicleBlockNetObj_c", VehicleBlockNetObject_Create, NetObj_Destroy,
                       VehicleBlockNetFields_Create, new VehicleBlockNetFieldDescs(), 10, 255, 0};
    g_gameNetObjectClasses[3] = {"vehicleBlockWeaponNetObj_c", WeaponBlockNetObject_Create, NetObj_Destroy,
                       WeaponBlockNetFields_Create, new WeaponBlockNetFieldDescs(), 11, 255, 0};
    g_gameNetObjectClasses[4] = {"entityAvatarBallNetObj_c", EntityAvatarBallNetObj_Create, NetObj_Destroy,
                       BallNetFields_Create, new BallNetFieldDescs(), 12, 8, 1};
    g_gameNetObjectClasses[5] = {"entityAvatarProjectileNetObj_c", EntityAvatarProjectileNetObj_Create, NetObj_Destroy,
                       ProjectileNetFields_Create, new ProjectileNetFieldDescs(), 13, 128, 0};
    g_gameNetObjectClasses[6] = {"entityAvatarBuggyNetObj_c", EntityAvatarBuggyNetObj_Create, NetObj_Destroy,
                       BuggyNetFields_Create, new BuggyNetFieldDescs(), 14, 8, 0};
    g_gameNetObjectClasses[7] = {"entityAvatarHoopNetObj_c", EntityAvatarHoopNetObj_Create, NetObj_Destroy,
                       BallNetFields_Create, new HoopNetFieldDescs(), 15, 1, 0};
    g_gameNetObjectClasses[8] = {"vehicleBlockWeaponNetObjControls_c", VehicleBlockWeaponNetObjControls_Create, nullptr,
                       WeaponControlsNetFields_Create, new WeaponControlsNetFieldDescs(), 16, 31, 0};
    g_gameNetObjectClasses[9] = {"gameLiveGroupNetObj_c", SlaveLobby_Create, nullptr,
                       MatchLobbyNetFields_Create, new MatchLobbyNetFieldDescs(), 17, 1, 0};
    g_gameNetObjectClasses[10] = {"challengeManNetObj_c", LevelGameObject_Create, nullptr,
                        LevelGameNetFields_Create, new LevelGameNetFieldDescs(), 18, 1, 0};
}
