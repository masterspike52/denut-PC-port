#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/model_instance.h"
#include "game/objects.h"
#include "game/worlds.h"

// Banjoland's own avatars and props. Each keeps its fields in its entity's 0xAC0 union (game/entity.h).

struct WorldMessageCactusHit : WorldMessage // objMsgId_Banjo_Cactus_Hit, 12 bytes on the Xbox
{
    float impact;   // 0x04, the impact
    Entity* hitter; // 0x08, whose it was
};
struct WorldMessageMansionPieceNotify : WorldMessage // objMsgId_Banjo_MansionPiece_Notify, 24 bytes on the Xbox
{
    int32_t joinedCount;     // 0x04, how many pieces took sender as the one that goes with them
    int32_t isInPlace;       // 0x08, whether the last piece told is in place
    Entity* sender;          // 0x0C, the piece it's from
    int32_t senderPiece;     // 0x10, and which it is
    int32_t hasQueuedDialog; // 0x14, set once sender has queued its dialog, so that the others don't
};
struct WorldMessageSwitchActivate : WorldMessage // objMsgId_Banjo_Switch_Activate, 16 bytes on the Xbox
{
    uint8_t switchId[4]; // 0x04
    int32_t isOn;        // 0x08, whether it's on
    uint8_t unk0C[4];
};

// What a props class's params have in place of the avatar's, before its own.
struct BanjolandPropsParams : AvatarParams
{
    uint8_t propsParams[0xEC]; // 0x1C0, the props class's
};
static_assert(sizeof(BanjolandPropsParams) == 0x2AC);

// Type 44: the cactus bell, which a hit on its platform sends up.
struct EntityAvatarBanjolandCactusParams : AvatarParams
{
    float upTime;    // 0x1C0, how long it stays up
    float maxImpact; // 0x1C4, the impact that sends it off fastest
    uint8_t unk1C8[4];
    float fastestRiseTime; // 0x1CC, how long the hardest hit's way up takes
    uint32_t riseCue;      // 0x1D0, the cues as it goes up, comes down and gets to the top
    uint32_t fallCue;      // 0x1D4
    uint32_t topCue;       // 0x1D8
};
static_assert(sizeof(EntityAvatarBanjolandCactusParams) == 0x1DC);

const ObjectClass* EntityAvatarBanjolandCactus_GetClass();                               // 0x823F3348
void EntityAvatarBanjolandCactus_GetSize(ObjectSizes* sizes);                            // 0x823F3330
int32_t EntityAvatarBanjolandCactus_Init(Object* object, const ObjCreateParams* params); // 0x823F33D8
void EntityAvatarBanjolandCactus_Slot5(Entity* entity, GameWorld* world);                // 0x823F34B0
void EntityAvatarBanjolandCactus_HandleMessage(Object* object, void* message);           // 0x823F3750
void EntityAvatarBanjolandCactus_ApplyImpact(Entity* entity, float impact, Entity* who); // 0x823F37F0
// The step of its model's emitter: moves it up by the float at context.
void Matrix_Translation_flt_82000C20(const RenderGraphEmitterDesc* desc, RenderGraphEffects* effects,
                                     RenderGraphEmitter* emitter, float dt, void* context); // 0x823F38A8

// Type 45: what the cactus is hit through. It has only the avatar's params.
void MultiRef_callback_82443B20(ObjectSizes* sizes); // 0x82443B20, three classes'
const ObjectClass* EntityAvatarBanjolandCactusPlatform_GetClass();                               // 0x823F38C8
int32_t EntityAvatarBanjolandCactusPlatform_Init(Object* object, const ObjCreateParams* params); // 0x823F3958
void EntityAvatarBanjolandCactusPlatform_Slot5(Entity* entity, GameWorld* world);                // 0x823F3990
int32_t EntityAvatarBanjolandCactusPlatform_UpdateImpact(Entity* entity);                        // 0x823F39D8

// The step after the physics of every class deriving from props.
void MultiRef_callback_823F3CE8(Entity* entity, GameWorld* world); // 0x823F3CE8

// Type 46: an information point.
using EntityAvatarBanjolandInfoPointParams = BanjolandPropsParams;

const ObjectClass* EntityAvatarBanjolandInfoPoint_GetClass();                               // 0x822603D0
void EntityAvatarBanjolandInfoPoint_GetSize(ObjectSizes* sizes);                            // 0x823F3F00
int32_t EntityAvatarBanjolandInfoPoint_Init(Object* object, const ObjCreateParams* params); // 0x823F3F18
void EntityAvatarBanjolandInfoPoint_Slot5(Entity* entity, GameWorld* world);                // 0x823F3F68
void EntityAvatarBanjolandInfoPoint_HandleMessage(Object* object, void* message);           // 0x823F3FF0
// The place and rotation of the level element its linkedElementId names; 0 without one.
int32_t EntityAvatarBanjolandInfoPoint_GetClass_callback_helper(Entity* entity, Vec4* position,
                                                                Vec4* rotation); // 0x823F4120

// A light of the Christmas tree, whose model's emitter runs along it.
struct EntityAvatarBanjolandChristmasTreeLightParams : BanjolandPropsParams
{
    float startOffset; // 0x2AC, the U offset it starts at
    float runOnTime;   // 0x2B0, how long it runs on once isAttached is clear
    float minSpeed;    // 0x2B4, the speeds it then picks from
    float maxSpeed;    // 0x2B8
    float normalSpeed; // 0x2BC, its speed before
};
static_assert(sizeof(EntityAvatarBanjolandChristmasTreeLightParams) == 0x2C0);

const ObjectClass* EntityAvatarBanjolandChristmasTreeLight_GetClass();                               // 0x823F3B98
void EntityAvatarBanjolandChristmasTreeLight_GetSize(ObjectSizes* sizes);                            // 0x823F3B80
int32_t EntityAvatarBanjolandChristmasTreeLight_Init(Object* object, const ObjCreateParams* params); // 0x823F3C28
// The step of its model's emitter; context is the entity.
void EntityAvatarBanjolandChristmasTreeLight_UpdateNodeTransform(const RenderGraphEmitterDesc* desc,
                                                                 RenderGraphEffects* effects,
                                                                 RenderGraphEmitter* emitter, float dt,
                                                                 void* context); // 0x823F3D30

// Type 47: Loggo, whose six doors open while only objects of one type are near.
struct EntityAvatarBanjolandLoggoParams : AvatarParams
{
    char openForTypeName[0x40]; // 0x1C0, the name of that type
    float reachLength;          // 0x200, the length and radius of the cylinder it looks in
    float reachRadius;          // 0x204
    float doorSpeed;            // 0x208, the doors' speed
    float doorTime;             // 0x20C, how long they take
};
static_assert(sizeof(EntityAvatarBanjolandLoggoParams) == 0x210);

const ObjectClass* EntityAvatarBanjolandLoggo_GetClass();                               // 0x823F45F8
void EntityAvatarBanjolandLoggo_GetSize(ObjectSizes* sizes);                            // 0x823F45E0
int32_t EntityAvatarBanjolandLoggo_Init(Object* object, const ObjCreateParams* params); // 0x823F4688
void EntityAvatarBanjolandLoggo_Slot6(Entity* entity, GameWorld* world);                // 0x823F46F8
void EntityAvatarBanjolandLoggo_HandleMessage(Object* object, void* message);           // 0x823F4A28

// Type 48: one of the mansion's four pieces, which goes in its place once the ones it joins are there.
struct EntityAvatarBanjolandMansionPieceParams : AvatarParams
{
    int32_t piece;          // 0x1C0, the piece it is, 1 to 4
    AssetId blockedDialog;  // 0x1C4, the dialog when something is in the way
    float placePosition[3]; // 0x1C8, its place
    float placeAngles[3];   // 0x1D4, and its angles there
};
static_assert(sizeof(EntityAvatarBanjolandMansionPieceParams) == 0x1E0);

const ObjectClass* EntityAvatarBanjolandMansionPiece_GetClass();                               // 0x823F4B30
void EntityAvatarBanjolandMansionPiece_GetSize(ObjectSizes* sizes);                            // 0x823F4B18
int32_t EntityAvatarBanjolandMansionPiece_Init(Object* object, const ObjCreateParams* params); // 0x823F4BC0
void EntityAvatarBanjolandMansionPiece_Slot6(Entity* entity, GameWorld* world);                // 0x823F50F0
void EntityAvatarBanjolandMansionPiece_HandleMessage(Object* object, void* message);           // 0x823F5490
// Queues its dialog when no other is; 1 also when it has none.
int32_t EntityAvatarBanjolandMansionPiece_TryStartDialog(Entity* entity); // 0x823F5A48
// Whether nothing but it and pieces already in place is in the box where it goes.
bool EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5B08(Entity* entity); // 0x823F5B08
void EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5C78(const BanjolandMansionFrame* frame,
                                                                         Vec4* out); // 0x823F5C78, in the world
// Fills in the other piece's side of the join from its model.
void EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F5DD0(Entity* entity,
                                                                         BanjolandMansionJoin* join); // 0x823F5DD0
void EntityAvatarBanjolandMansionPiece_GetClass_callback_helper_823F6330(Entity* entity); // 0x823F6330, and its own

// A "fixedDustLocator" of a Targetzan, 160 bytes on the Xbox.
struct BanjolandTargetzanDust
{
    Effect* locator;        // 0x00
    Vec4 position;          // 0x10, where it is
    Vec4 direction;         // 0x20, and its direction
    CalloutEffects effects; // 0x30, the dust there
};

// Type 49: a Targetzan, which rises, spits something out of its mouth and goes down again.
struct EntityAvatarBanjolandTargetzanParams : AvatarParams
{
    float riseTime;    // 0x1C0, how long states 1 to 4 last
    float sinkTime;    // 0x1C4
    float aimTime;     // 0x1C8
    float spitTime;    // 0x1CC
    float riseHeight;  // 0x1D0, how high it rises
    float spitSpeed;   // 0x1D4, how fast what it spits flies
    AssetId spitAsset; // 0x1D8, and what that is
    uint8_t unk1DC;    // 0x1DC
    uint8_t unk1DD[3];
    uint32_t maxSpitCount; // 0x1E0, the most it has out at once
};
static_assert(sizeof(EntityAvatarBanjolandTargetzanParams) == 0x1E4);

const ObjectClass* EntityAvatarBanjolandTargetzan_GetClass();                               // 0x823F68A0
void EntityAvatarBanjolandTargetzan_GetSize(ObjectSizes* sizes);                            // 0x823F6888
int32_t EntityAvatarBanjolandTargetzan_Init(Object* object, const ObjCreateParams* params); // 0x823F6930
void EntityAvatarBanjolandTargetzan_Destroy(Object* object);                                // 0x823F6A10
void EntityAvatarBanjolandTargetzan_Slot5(Entity* entity, GameWorld* world);                // 0x823F6A48
void EntityAvatarBanjolandTargetzan_Slot6(Entity* entity, GameWorld* world);                // 0x823F6BD0
void EntityAvatarBanjolandTargetzan_HandleMessage(Object* object, void* message);           // 0x823F6F30
int32_t EntityAvatarBanjolandTargetzan_SetState(Entity* entity, uint32_t state, float dt);  // 0x823F7130
void EntityAvatarBanjolandTargetzan_CollectDustLocators(Entity* entity);                    // 0x823F73F0
int32_t EntityAvatarBanjolandTargetzan_GetMouthLocator(Entity* entity, Vec4* position, float* angles,
                                                       Vec4* direction); // 0x823F7508, 0 without one
void EntityAvatarBanjolandTargetzan_SpawnAtMouth(Entity* entity);        // 0x823F75E0
// Flies what it spat out of its mouth, turning, growing and changing colour; lets go of it at the end.
void EntityAvatarBanjolandTargetzan_GetClass_callback_helper_823F76F8(Entity* entity, float dt); // 0x823F76F8
// Holds the player's camera at the level element its linkedElementId names.
void EntityAvatarBanjolandTargetzan_GetClass_callback_helper_823F7ED8(Entity* entity); // 0x823F7ED8

// Clanker's eye, which follows the nearest object of one type, blinks and talks.
struct EntityPropsBanjolandClankerEyeParams : BanjolandPropsParams
{
    AssetId defeatedDialog;     // 0x2AC, its dialogs: when it's done for,
    AssetId targetGoneDialog;   // 0x2B0, when what it watches is gone,
    AssetId hitDialog;          // 0x2B4, when it's hit
    AssetId targetSeenDialog;   // 0x2B8, and when it sees that near
    char watchedTypeName[0x40]; // 0x2BC, the name of the type it watches
    float minQuietTime;         // 0x2FC, how long it then keeps quiet, from this
    float maxQuietTime;         // 0x300, to this
    float minHitDamage;         // 0x304, the least damage it minds
};
static_assert(sizeof(EntityPropsBanjolandClankerEyeParams) == 0x308);

const ObjectClass* EntityPropsBanjolandClankerEye_GetClass();                               // 0x8243EE00
void EntityPropsBanjolandClankerEye_GetSize(ObjectSizes* sizes);                            // 0x8243EDE8
int32_t EntityPropsBanjolandClankerEye_Init(Object* object, const ObjCreateParams* params); // 0x8243EE90
void EntityPropsBanjolandClankerEye_Slot5(Entity* entity, GameWorld* world);                // 0x8243EF60
void EntityPropsBanjolandClankerEye_HandleMessage(Object* object, void* message);           // 0x8243F220
void UsesStr_blink_helper(Entity* entity); // 0x8243F420, finds what the eyes watch and turns this one to it
// Queues the dialog, not while it keeps quiet unless forced; whether it's done, which it is without one.
int32_t UsesStr_blink_helper_8243F698(Entity* entity, const AssetId* dialog, int32_t force); // 0x8243F698
void EntityPropsBanjolandClankerEye_util(Entity* entity); // 0x8243F7D8, puts it with the other eye
// The nearest entity of the type (any for 0) within 50 of the point, or of entity, whose way from there is within
// 1.5 of the yaw; also gives its yaw and distance.
Entity* UsesStr_blink_helper_8239DA30(GameWorld* world, Entity* entity, float yaw, float* yawOut,
                                      float* distanceOut, int32_t type, const Vec4* point); // 0x8239DA30
int32_t UsesStr_blink_callback(void* entry, void* context); // 0x8239DF00

// A security camera, which a bolt head turns off.
struct EntityPropsBanjolandSecurityCameraParams : BanjolandPropsParams
{
    float unk2AC;           // 0x2AC, in degrees
    float unk2B0;           // 0x2B0
    float unk2B4[6];        // 0x2B4, in degrees
    float unk2CC;           // 0x2CC
    float turnOnBlinkTime;  // 0x2D0, how long its light blinks at as it goes on
    float onBlinkTime;      // 0x2D4, and once it's on
    AssetId unk2D8;         // 0x2D8
    float unk2DC;           // 0x2DC
    float boltHeadWaitTime; // 0x2E0, what it registers with its bolt head
    AssetId placedAsset;    // 0x2E4, what it puts where it is
};
static_assert(sizeof(EntityPropsBanjolandSecurityCameraParams) == 0x2E8);

const ObjectClass* EntityPropsBanjolandSecurityCamera_GetClass();                               // 0x8243F8D8
void EntityPropsBanjolandSecurityCamera_GetSize(ObjectSizes* sizes);                            // 0x8243F8C0
int32_t EntityPropsBanjolandSecurityCamera_Init(Object* object, const ObjCreateParams* params); // 0x8243F968
void EntityPropsBanjolandSecurityCamera_Destroy(Object* object);                                // 0x8243FA80
void EntityPropsBanjolandSecurityCamera_Slot5(Entity* entity, GameWorld* world);                // 0x8243FAC0
void EntityPropsBanjolandSecurityCamera_HandleMessage(Object* object, void* message);           // 0x8243FCF0
// 0 when it's in the state already.
int32_t EntityPropsBanjolandSecurityCamera_SetState(Entity* entity, int32_t state); // 0x8243FF18
