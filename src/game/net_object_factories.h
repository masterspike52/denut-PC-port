#pragma once

class MultiplayerObject;
class NetFieldBlock;
struct RemoteObjectParams;
struct MultiplayerSession;

// What the "Slave" party's net object classes make: a remote object from a create message, and an object's fields.
// Each does nothing, or gives null, with the heap out.

// Destroys an object, taking it from its linkedObject; a remote one has its vf18 called first.
void MultiRef_callback_8235F6C8(MultiplayerObject* object); // 0x8235F6C8

void UsesStr_objNetObj_c_callback(RemoteObjectParams* params);                    // 0x8235F4E0, "objNetObj_c"
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F530(MultiplayerObject* object); // 0x8235F530
void UsesStr_objNetObj_c_callback_8235F580(RemoteObjectParams* params);           // 0x8235F580, "avatarNetObj_c"
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F5D0(MultiplayerObject* object); // 0x8235F5D0
void UsesStr_objNetObj_c_callback_8235F620(RemoteObjectParams* params);           // 0x8235F620, "actorNetObj_c"
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F740(MultiplayerObject* object); // 0x8235F740
void UsesStr_objNetObj_c_callback_8235F790(RemoteObjectParams* params);           // 0x8235F790, "propsNetObj_c"
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F808(MultiplayerObject* object); // 0x8235F808
void UsesStr_objNetObj_c_callback_8235F870(RemoteObjectParams* params);           // 0x8235F870, "liveNetObj_c"
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F8D8(MultiplayerObject* object); // 0x8235F8D8
NetFieldBlock* UsesStr_objNetObj_c_callback_8235F9C8(MultiplayerObject* object); // 0x8235F9C8, "liveGroupNetObj_c"

void banjoactorNetObj_c_Create(RemoteObjectParams* params);                               // 0x824C0568
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C05B8(MultiplayerObject* object); // 0x824C05B8
void UsesStr_banjoactorNetObj_c_callback_824C0608(RemoteObjectParams* params); // 0x824C0608, "vehicleNetObj_c"
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0658(MultiplayerObject* object); // 0x824C0658
void VehicleBlockNetObject_Create(RemoteObjectParams* params);                                    // 0x824C06A8
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0760(MultiplayerObject* object); // 0x824C0760
void WeaponBlockNetObject_Create(RemoteObjectParams* params);          // 0x824C07B0
NetFieldBlock* WeaponBlockNetFields_Create(MultiplayerObject* object); // 0x824C0868
void EntityAvatarBallNetObj_Create(RemoteObjectParams* params);        // 0x824C08D0
NetFieldBlock* BallNetFields_Create(MultiplayerObject* object);        // 0x824C0948, a hoop's too
void EntityAvatarProjectileNetObj_Create(RemoteObjectParams* params);  // 0x824C0A10
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0AD0(MultiplayerObject* object); // 0x824C0AD0
void EntityAvatarHoopNetObj_Create(RemoteObjectParams* params);           // 0x824C0C68
void VehicleBlockWeaponNetObjControls_Create(RemoteObjectParams* params); // 0x824C0CE0
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0D58(MultiplayerObject* object); // 0x824C0D58
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0E58(MultiplayerObject* object); // 0x824C0E58
void LevelGameObject_Create(RemoteObjectParams* params);                                    // 0x824C0EA8
NetFieldBlock* UsesStr_banjoactorNetObj_c_callback_824C0F70(MultiplayerObject* object); // 0x824C0F70

// A new net object of the party's for a vehicle.
MultiplayerObject* Vehicle_GetClass_callback_825D97B8(MultiplayerSession* party); // 0x825D97B8

// Fill g_baseNetObjectClasses and g_gameNetObjectClasses. Static initialisers on the Xbox; here Network_InitSessions
// calls them, since they need the heap.
void UsesStr_objNetObj_c();        // 0x82CEF4F0
void UsesStr_banjoactorNetObj_c(); // 0x82CF06C8
