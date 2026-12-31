#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// The gates no level owns: the air gate a vehicle flies through and the timed gate a player opens.

struct WorldMessageGateFadeOut : WorldMessage // objMsgId_Banjo_Avatar_Gate_FadeOut, 8 bytes on the Xbox
{
    uint32_t playerSlot; // 0x04, the player slot
};

// One of an air gate's trails, 48 bytes on the Xbox.
struct AirGateTrail
{
    Vec4 positions[2]; // 0x00, where it is, per player slot
    float startOffset; // 0x20, where it starts: how far along the edge of a rectangle, or an angle
    uint8_t unk24[0xC];
};

struct EntityAvatarAirGateParams : AvatarParams
{
    int32_t trailCount;         // 0x1C0, how many trails
    int32_t isRectangle;        // 0x1C4, set for a rectangle
    float radius;               // 0x1C8, the radius or half width
    float halfHeight;           // 0x1CC, the half height
    float trailSize;            // 0x1D0, a trail's size, in thirtieths of the radius
    float trailSpeed;           // 0x1D4, how fast the trails go, in radians
    AssetId middlePicture;      // 0x1D8, the picture in its middle
    AssetId middleTexture;      // 0x1DC, the plain middle's texture
    AssetId firstTrailTexture;  // 0x1E0, the trails' two
    AssetId secondTrailTexture; // 0x1E4
};
static_assert(sizeof(EntityAvatarAirGateParams) == 0x1E8);

const ObjectClass* EntityAvatarAirGate_GetClass();                               // 0x823F1678
void EntityAvatarAirGate_GetSize(ObjectSizes* sizes);                            // 0x823F1660
int32_t EntityAvatarAirGate_Init(Object* object, const ObjCreateParams* params); // 0x823F1718
void EntityAvatarAirGate_Destroy(Object* object);                                // 0x823F19A8
void EntityAvatarAirGate_Step(Entity* entity, GameWorld* world);                // 0x823F19B0
WorldDrawEntry* EntityAvatarAirGate_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                        WorldDrawList* list); // 0x823F1A98
void EntityAvatarAirGate_HandleMessage(Object* object, void* message);            // 0x823F1D60
void EntityAvatarAirGate_MoveTrails(Entity* entity, int32_t slot, float time);        // 0x823F1E48, places its trails
void EntityAvatarAirGate_SetState(Entity* entity, int32_t state, int32_t slot); // 0x823F20F0

struct EntityAvatarTimedGateParams : AvatarParams
{
    uint8_t levelShape; // 0x1C0, the level shape a player has to be in, 0 for none
    uint8_t unk1C1[3];
    AssetId cutscene;               // 0x1C4
    float waterDownTime;          // 0x1C8, how long the water stays down
    int32_t waterId;              // 0x1CC, the level's water its bolt head lets out
    float waterDrop;              // 0x1D0, how far down that goes
    float waterDropTime;          // 0x1D4, and how long it takes
    float gateRise;               // 0x1D8, how far up the gate goes
    char openFlagName[0x40];      // 0x1DC, the name of the flag that opens it
    char startOpenFlagName[0x40]; // 0x21C, the name of the flag that has it open from the start
    AssetId openScript;           // 0x25C, the script as it opens
    AssetId waterDropScript;      // 0x260, as the water goes
    AssetId waterBackScript;      // 0x264, and once it's back
    AssetId shutDialog;           // 0x268, what a player it stays shut to is told
};
static_assert(sizeof(EntityAvatarTimedGateParams) == 0x26C);

const ObjectClass* EntityAvatarTimedGate_GetClass();                               // 0x82232978
void EntityAvatarTimedGate_GetSize(ObjectSizes* sizes);                            // 0x8242E758
int32_t EntityAvatarTimedGate_Init(Object* object, const ObjCreateParams* params); // 0x8242E770
void EntityAvatarTimedGate_Step(Entity* entity, GameWorld* world);                // 0x8242E878
void EntityAvatarTimedGate_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242E960
void EntityAvatarTimedGate_HandleMessage(Object* object, void* message);           // 0x8242EB90
