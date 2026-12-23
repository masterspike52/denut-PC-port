#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/model_instance.h"
#include "game/objects.h"

// The way into another level, open once the player has its flag and enough jiggies. Its fields are its entity's
// portal (game/entity.h).

struct EntityAvatarPortalParams : AvatarParams
{
    AssetId level;                 // 0x1C0, the level it leads to
    AssetId openingCutscene;       // 0x1C4, the cutscene it opens in
    char gameFlagName[0x40];       // 0x1C8, the game flag it needs
    uint32_t requiredJiggies;      // 0x208, and how many jiggies
    uint32_t unk20C;               // 0x20C
    char indicatorName[0x40];      // 0x210, its indicator
    float phantomSize[3];          // 0x250, how wide, high and deep the phantom over it is
    int32_t isFrontOnly;           // 0x25C, set if it's only entered from the front
    float digitHeight;             // 0x260, the digits' height
    AssetId fullContainerDialog;   // 0x264, the dialog for a vehicle with a full container
    AssetId openedDialog;          // 0x268, the dialog after the cutscene
    uint32_t openingAndActCues[7]; // 0x26C, its opening cue, then one for each act
};
static_assert(offsetof(EntityAvatarPortalParams, phantomSize) == 0x250);
static_assert(sizeof(EntityAvatarPortalParams) == 0x288);

const ObjectClass* EntityAvatarPortal_GetClass();                               // 0x8240D0F8
void EntityAvatarPortal_GetSize(ObjectSizes* sizes);                            // 0x8240D0E0
int32_t EntityAvatarPortal_Init(Object* object, const ObjCreateParams* params); // 0x8240D198
void EntityAvatarPortal_Slot5(Entity* entity, GameWorld* world);                // 0x8240D758
WorldDrawEntry* EntityAvatarPortal_Slot12(Entity* entity, void* const* localPlayers,
                                                       WorldDrawList* list); // 0x8240DD10
void EntityAvatarPortal_HandleMessage(Object* object, void* message);        // 0x8240DED8
void EntityAvatarPortal_Slot6(Entity* entity, GameWorld* world);             // 0x8240E2B0

// Finds the level's world and act, and with them the picture and the indicator; always gives 1.
int32_t UsesStr_activating_helper(Entity* entity, const EntityAvatarPortalParams* params); // 0x8240D558
// Pulls the player and its ride into the portal, then loads the level.
void UsesStr_dlc_enterdlc1doordialogue_helper(Entity* entity, Entity* player); // 0x8240E478
void UsesStr_dlc_enterdlc1doordialogue_callback(void* entity);                 // 0x8221B718, with the player in
void EntityAvatarPortal_ShowEnterPrompt(Entity* entity, Entity* player);       // 0x8240E580
void EntityAvatarPortal_HideEnterPrompt(Entity* entity, Entity* player);       // 0x8240E6E0
int32_t EntityAvatarPortal_TryActivate(Entity* entity);                        // 0x8240E750, 1 if it went on a state
void EntityAvatarPortal_SetState(Entity* entity, uint32_t state);              // 0x8240E860
void EntityAvatarPortal_CreateTriggerPhantom(Entity* entity);                  // 0x8240E950
void UsesStr_dlc_enterdlc1doordialogue_helper_8240EAF8(Entity* entity);        // 0x8240EAF8, places the digits
// The step of the picture's emitters: their U offset is the float at the context.
void Matrix_Translation_flt_82000C20_8240F8C0(const RenderGraphEmitterDesc* desc, RenderGraphEffects* effects,
                                              RenderGraphEmitter* emitter, float dt, void* context); // 0x8240F8C0
void UsesStr_file81(Entity* entity);                           // 0x8240F8E0, gives the emitters that step
int32_t EntityAvatarPortal_util_8240F9F8(Entity* entity);      // 0x8240F9F8, adds the indicator; 1 if it did
void EntityAvatarPortal_util_8240FA80(Entity* entity);         // 0x8240FA80, and the one for the first portal
void EntityAvatarPortal_GetClass_callback_helper_8240FB50(Entity* entity); // 0x8240FB50, asks for the cutscene
