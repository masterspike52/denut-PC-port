#pragma once

class MultiplayerObject;
class NetFieldBlock;
struct RemoteObjectParams;
struct MultiplayerSession;

// What the "Slave" party's net object classes make: a remote object from a create message, and an object's fields.
// Each does nothing, or gives null, with the heap out.

// Destroys an object, taking it from its linkedObject; a remote one has its DestroyLinkedObject called first.
void NetObj_Destroy(MultiplayerObject* object); // 0x8235F6C8

void ObjNetObj_Create(RemoteObjectParams* params);                    // 0x8235F4E0, "objNetObj_c"
NetFieldBlock* ObjNetFields_Create(MultiplayerObject* object); // 0x8235F530
void AvatarNetObj_Create(RemoteObjectParams* params);           // 0x8235F580, "avatarNetObj_c"
NetFieldBlock* AvatarNetFields_Create(MultiplayerObject* object); // 0x8235F5D0
void ActorNetObj_Create(RemoteObjectParams* params);           // 0x8235F620, "actorNetObj_c"
NetFieldBlock* ActorNetFields_Create(MultiplayerObject* object); // 0x8235F740
void PropsNetObj_Create(RemoteObjectParams* params);           // 0x8235F790, "propsNetObj_c"
NetFieldBlock* PropNetFields_Create(MultiplayerObject* object); // 0x8235F808
void LiveNetObject_Create(RemoteObjectParams* params);           // 0x8235F870, "liveNetObj_c"
NetFieldBlock* LiveNetFields_Create(MultiplayerObject* object); // 0x8235F8D8
NetFieldBlock* LobbyNetFields_Create(MultiplayerObject* object); // 0x8235F9C8, "liveGroupNetObj_c"

void banjoactorNetObj_c_Create(RemoteObjectParams* params);                               // 0x824C0568
NetFieldBlock* BanjoactorNetFields_Create(MultiplayerObject* object); // 0x824C05B8
void VehicleNetObj_Create(RemoteObjectParams* params); // 0x824C0608, "vehicleNetObj_c"
NetFieldBlock* VehicleNetFields_Create(MultiplayerObject* object); // 0x824C0658
void VehicleBlockNetObject_Create(RemoteObjectParams* params);                                    // 0x824C06A8
NetFieldBlock* VehicleBlockNetFields_Create(MultiplayerObject* object); // 0x824C0760
void WeaponBlockNetObject_Create(RemoteObjectParams* params);          // 0x824C07B0
NetFieldBlock* WeaponBlockNetFields_Create(MultiplayerObject* object); // 0x824C0868
void EntityAvatarBallNetObj_Create(RemoteObjectParams* params);        // 0x824C08D0
NetFieldBlock* BallNetFields_Create(MultiplayerObject* object);        // 0x824C0948, a hoop's too
void EntityAvatarProjectileNetObj_Create(RemoteObjectParams* params);  // 0x824C0A10
NetFieldBlock* ProjectileNetFields_Create(MultiplayerObject* object); // 0x824C0AD0
void EntityAvatarHoopNetObj_Create(RemoteObjectParams* params);           // 0x824C0C68
void VehicleBlockWeaponNetObjControls_Create(RemoteObjectParams* params); // 0x824C0CE0
NetFieldBlock* WeaponControlsNetFields_Create(MultiplayerObject* object); // 0x824C0D58
NetFieldBlock* MatchLobbyNetFields_Create(MultiplayerObject* object); // 0x824C0E58
void LevelGameObject_Create(RemoteObjectParams* params);                                    // 0x824C0EA8
NetFieldBlock* LevelGameNetFields_Create(MultiplayerObject* object); // 0x824C0F70

// A new net object of the party's for a vehicle.
MultiplayerObject* VehicleNetObj_New(MultiplayerSession* party); // 0x825D97B8

// Fill g_baseNetObjectClasses and g_gameNetObjectClasses. Static initialisers on the Xbox; here Network_InitSessions
// calls them, since they need the heap.
void Network_FillBaseNetObjectClasses();        // 0x82CEF4F0
void Network_FillGameNetObjectClasses(); // 0x82CF06C8
