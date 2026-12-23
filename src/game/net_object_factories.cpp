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
void MultiRef_callback_8235F6C8(MultiplayerObject* object)
{
    if (object->linkedObject)
        object->linkedObject->netObject = nullptr;
    if (!NetObj_IsLocal(object))
        object->vf18();
    object->vf0(1);
}

// 0x8235F4E0
void UsesStr_objNetObj_c_callback(RemoteObjectParams* params)
{
    MakeRemote<ObjNetObj>(params);
}

// 0x8235F530
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F530(MultiplayerObject* object)
{
    return new ObjNetFields(object);
}

// 0x8235F580
void UsesStr_objNetObj_c_callback_8235F580(RemoteObjectParams* params)
{
    MakeRemote<AvatarNetObj>(params);
}

// 0x8235F5D0
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F5D0(MultiplayerObject* object)
{
    return new AvatarNetFields(object);
}

// 0x8235F620
void UsesStr_objNetObj_c_callback_8235F620(RemoteObjectParams* params)
{
    MakeRemote<ActorNetObj>(params);
}

// 0x8235F740
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F740(MultiplayerObject* object)
{
    return new ActorNetFields(object);
}

// 0x8235F790
void UsesStr_objNetObj_c_callback_8235F790(RemoteObjectParams* params)
{
    MakeRemote<PropsNetObj>(params);
}

// 0x8235F808
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F808(MultiplayerObject* object)
{
    return new PropNetFields(object);
}

// 0x8235F870
void UsesStr_objNetObj_c_callback_8235F870(RemoteObjectParams* params)
{
    MakeRemote<LiveNetObject>(params);
}

// 0x8235F8D8
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F8D8(MultiplayerObject* object)
{
    return new NetObjectFields(object);
}

// 0x8235F9C8
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F9C8(MultiplayerObject* object)
{
    return new LobbyNetFields(object);
}

// 0x824C0568
void banjoactorNetObj_c_Create(RemoteObjectParams* params)
{
    MakeRemote<BanjoactorNetObj>(params);
}

// 0x824C05B8
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C05B8(MultiplayerObject* object)
{
    return new BanjoactorNetFields(object);
}

// 0x824C0608
void UsesStr_banjoactorNetObj_c_callback_824C0608(RemoteObjectParams* params)
{
    MakeRemote<VehicleNetObj>(params);
}

// 0x824C0658
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0658(MultiplayerObject* object)
{
    return new VehicleNetFields(object);
}

// 0x824C06A8
void VehicleBlockNetObject_Create(RemoteObjectParams* params)
{
    MakeRemote<VehicleBlockNetObject>(params);
}

// 0x824C0760
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0760(MultiplayerObject* object)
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
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0AD0(MultiplayerObject* object)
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
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0D58(MultiplayerObject* object)
{
    return new WeaponControlsNetFields(object);
}

// 0x824C0E58
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0E58(MultiplayerObject* object)
{
    return new MatchLobbyNetFields(object);
}

// 0x824C0EA8
void LevelGameObject_Create(RemoteObjectParams* params)
{
    MakeRemote<LevelGameObject>(params);
}

// 0x824C0F70
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0F70(MultiplayerObject* object)
{
    return new LevelGameNetFields(object);
}

// 0x825D97B8
MultiplayerObject* Vehicle_GetClass_callback_825D97B8(MultiplayerSession* party)
{
    void* const block = Mem_Alloc(sizeof(VehicleNetObj));
    return block ? new (block) VehicleNetObj(party) : nullptr;
}

// 0x82CEF4F0
void UsesStr_objNetObj_c()
{
    g_baseNetObjectClasses[0] = {"objNetObj_c", UsesStr_objNetObj_c_callback, MultiRef_callback_8235F6C8,
                       UsesStr_objNetObj_c_callback_8235F530, new ObjNetFieldDescs(), 2, 1, 0};
    g_baseNetObjectClasses[1] = {"avatarNetObj_c", UsesStr_objNetObj_c_callback_8235F580, MultiRef_callback_8235F6C8,
                       UsesStr_objNetObj_c_callback_8235F5D0, new AvatarNetFieldDescs(), 3, 8, 0};
    g_baseNetObjectClasses[2] = {"actorNetObj_c", UsesStr_objNetObj_c_callback_8235F620, MultiRef_callback_8235F6C8,
                       UsesStr_objNetObj_c_callback_8235F740, new ActorNetFieldDescs(), 4, 1, 0};
    g_baseNetObjectClasses[3] = {"propsNetObj_c", UsesStr_objNetObj_c_callback_8235F790, MultiRef_callback_8235F6C8,
                       UsesStr_objNetObj_c_callback_8235F808, new PropNetFieldDescs(), 5, 8, 0};
    g_baseNetObjectClasses[4] = {"liveNetObj_c", UsesStr_objNetObj_c_callback_8235F870, nullptr,
                       UsesStr_objNetObj_c_callback_8235F8D8, new LiveNetFieldDescs(), 6, 1, 0};
    g_baseNetObjectClasses[5] = {"liveGroupNetObj_c", UsesStr_objNetObj_c_callback_8235F928, nullptr,
                       UsesStr_objNetObj_c_callback_8235F9C8, new LobbyNetFieldDescs(), 7, 1, 0};
}

// 0x82CF06C8
void UsesStr_banjoactorNetObj_c()
{
    g_gameNetObjectClasses[0] = {"banjoactorNetObj_c", banjoactorNetObj_c_Create, MultiRef_callback_8235F6C8,
                       UsesStr_banjoactorNetObj_c_callback_824C05B8, new BanjoactorNetFieldDescs(), 8, 16, 0};
    g_gameNetObjectClasses[1] = {"vehicleNetObj_c", UsesStr_banjoactorNetObj_c_callback_824C0608, MultiRef_callback_8235F6C8,
                       UsesStr_banjoactorNetObj_c_callback_824C0658, new VehicleNetFieldDescs(), 9, 8, 1};
    g_gameNetObjectClasses[2] = {"vehicleBlockNetObj_c", VehicleBlockNetObject_Create, MultiRef_callback_8235F6C8,
                       UsesStr_banjoactorNetObj_c_callback_824C0760, new VehicleBlockNetFieldDescs(), 10, 255, 0};
    g_gameNetObjectClasses[3] = {"vehicleBlockWeaponNetObj_c", WeaponBlockNetObject_Create, MultiRef_callback_8235F6C8,
                       WeaponBlockNetFields_Create, new WeaponBlockNetFieldDescs(), 11, 255, 0};
    g_gameNetObjectClasses[4] = {"entityAvatarBallNetObj_c", EntityAvatarBallNetObj_Create, MultiRef_callback_8235F6C8,
                       BallNetFields_Create, new BallNetFieldDescs(), 12, 8, 1};
    g_gameNetObjectClasses[5] = {"entityAvatarProjectileNetObj_c", EntityAvatarProjectileNetObj_Create, MultiRef_callback_8235F6C8,
                       UsesStr_banjoactorNetObj_c_callback_824C0AD0, new ProjectileNetFieldDescs(), 13, 128, 0};
    g_gameNetObjectClasses[6] = {"entityAvatarBuggyNetObj_c", EntityAvatarBuggyNetObj_Create, MultiRef_callback_8235F6C8,
                       BuggyNetFields_Create, new BuggyNetFieldDescs(), 14, 8, 0};
    g_gameNetObjectClasses[7] = {"entityAvatarHoopNetObj_c", EntityAvatarHoopNetObj_Create, MultiRef_callback_8235F6C8,
                       BallNetFields_Create, new HoopNetFieldDescs(), 15, 1, 0};
    g_gameNetObjectClasses[8] = {"vehicleBlockWeaponNetObjControls_c", VehicleBlockWeaponNetObjControls_Create, nullptr,
                       UsesStr_banjoactorNetObj_c_callback_824C0D58, new WeaponControlsNetFieldDescs(), 16, 31, 0};
    g_gameNetObjectClasses[9] = {"gameLiveGroupNetObj_c", UsesStr_banjoactorNetObj_c_callback_824C0DA8, nullptr,
                       UsesStr_banjoactorNetObj_c_callback_824C0E58, new MatchLobbyNetFieldDescs(), 17, 1, 0};
    g_gameNetObjectClasses[10] = {"challengeManNetObj_c", LevelGameObject_Create, nullptr,
                        UsesStr_banjoactorNetObj_c_callback_824C0F70, new LevelGameNetFieldDescs(), 18, 1, 0};
}
