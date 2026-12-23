#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/objects.h"
#include "game/worlds.h"

struct Entity;
struct TargetBox; // 0x823A0968
struct WorldPad;

// What an actor's slot 13 takes.
struct ActorSlot13Arg
{
    Entity* entity; // 0x00
    int32_t unk04;  // 0x04, set, the answer is 0
};

// The class table of an actor, type 5, and of every class deriving from it.
struct ActorClass : AvatarClass
{
    int32_t (*unk34)(Entity* entity, const ActorSlot13Arg* arg); // 0x34
    TargetBox* (*getTarget)(Entity* entity);                     // 0x38, its strategy's target, or null
};

struct ActorParams : AvatarParams
{
    int32_t actorKind;       // 0x1C0, its entityKind
    int32_t navigationPlace; // 0x1C4
    int32_t unk1C8;          // 0x1C8
    int32_t unk1CC;          // 0x1CC
    AssetId strategyAsset;   // 0x1D0, its strategy
    AssetId mindAsset;       // 0x1D4, its mind
    AssetId bodyAsset;       // 0x1D8, its body
    uint32_t unk1DC;         // 0x1DC
    uint16_t droneIdleKind;  // 0x1E0, its droneKind
    uint16_t actorFlags;     // 0x1E2
    uint8_t modelValues[6]; // 0x1E4, its model's values 5 to 10, 0 leaving one alone
    uint8_t unk1EA[2];
    int32_t navigationBoundsKind;   // 0x1EC, with navigationBoundsMargin how its navigation's queries are bounded
    int32_t navigationBoundsMargin; // 0x1F0
};
static_assert(sizeof(ActorParams) == 0x1F4);

// The table of an actor's class.
inline const ActorClass* Actor_Class(const Entity* entity)
{
    return static_cast<const ActorClass*>(Entity_Class(entity));
}

const ActorClass* Actor_GetClass();                                // 0x8227CCF8
void actor_InitClass(ActorClass* objectClass);                     // 0x8227CD50
void actor_GetSize(ObjectSizes* sizes);                            // 0x8227CCE0
int32_t actor_Init(Object* object, const ObjCreateParams* params); // 0x8227D190
void actor_Destroy(Object* object);                                // 0x8227D490
void actor_HandleMessage(Object* object, void* message);           // 0x82224FB8
MultiplayerObject* actor_Slot4(struct MultiplayerSession* party);  // 0x8227CDE8
void actor_Slot5(Entity* entity, GameWorld* world);                // 0x8221A3B0
void actor_Slot6(Entity* entity, GameWorld* world);                // 0x82216278

// The pad it's driven by: 0 none, 1 a scene's, 2 an actor's, 3 its player's.
void actor_SetSceneMode(Entity* entity, int32_t mode); // 0x82282158
void actor_Slot5_helper_82282038(Entity* entity);      // 0x82282038, a step of its pad
// Gives it the asset's mind or strategy in place of the one it has; null or 0 leaves it without.
void banjoactor_util_8227D5F0(Entity* entity, const AssetId* mind); // 0x8227D5F0
void banjoactor_util_8227D720(Entity* entity, const AssetId* strategy,
                              GameWorld* world); // 0x8227D720
void actor_HandleMessage_helper(Entity* entity, GameWorld* world);       // 0x8227D8A8, joins the world's lists
void actor_HandleMessage_helper_8227D980(Entity* entity, void* message); // 0x8227D980, tells its three parts
void actor_HandleMessage_helper_8227DA10(Entity* entity);                // 0x8227DA10, finds its shapes

// A level's pads past the scene's own, which stand on the world only while there are any.
void MultiplayerScene_AddPad(MultiplayerPads** scene, WorldPad* pad);    // 0x823941B0
void MultiplayerScene_RemovePad(MultiplayerPads** scene, WorldPad* pad); // 0x82394270
