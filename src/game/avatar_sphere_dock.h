#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/model_instance.h"
#include "game/objects.h"

// Where one of the game globes belongs: it draws the ball it's for in, sets its flag and then shows it. Its fields
// are its entity's sphereDock (game/entity.h).

struct EntityAvatarSphereDockParams : AvatarParams
{
    AssetId ballParams;      // 0x1C0, its ball's params, whose model it shows once it has it
    char ballTypeName[0x40]; // 0x1C4, the ball's object type
    char gameFlagName[0x40]; // 0x204, the game flag it sets
    AssetId cutscene;        // 0x244, its cutscene
    AssetId doneScript;      // 0x248, the level script it starts once done
    AssetId doneShape;       // 0x24C, the Havok shape it has then
    AssetId carrierShape;    // 0x250, the Havok shape of the body that carries what's on it
    AssetId modelTexture;    // 0x254, a texture for its model
};
static_assert(offsetof(EntityAvatarSphereDockParams, gameFlagName) == 0x204);
static_assert(sizeof(EntityAvatarSphereDockParams) == 0x258);

const ObjectClass* EntityAvatarSphereDock_GetClass();                               // 0x8222D230
void EntityAvatarSphereDock_GetSize(ObjectSizes* sizes);                            // 0x82429618
int32_t EntityAvatarSphereDock_Init(Object* object, const ObjCreateParams* params); // 0x82429630
void EntityAvatarSphereDock_Destroy(Object* object);                                // 0x824299D8
void EntityAvatarSphereDock_Step(Entity* entity, GameWorld* world);                // 0x82429A40
void EntityAvatarSphereDock_HandleMessage(Object* object, void* message);           // 0x82429D48
void EntityAvatarSphereDock_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x8242A1D0
WorldDrawEntry* EntityAvatarSphereDock_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                           WorldDrawList* list); // 0x8242A738

void EntityAvatarSphereDock_SetState(Entity* entity, uint32_t state);    // 0x8242A838
void EntityAvatarSphereDock_CreateModelInstance(Entity* entity);         // 0x8242AAC8, the ball's
void EntityAvatarSphereDock_FindGlobePlace(Entity* entity);               // 0x8242AD98, finds where the ball goes
// Takes the body out of the action, and the action out of its world with its last; 1 if it had the body.
int32_t HavokArrayAction_RemoveBody(HavokArrayAction* action, void* body); // 0x823A94F0
