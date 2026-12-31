#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// Six places in its model that fill as their jiggies are won: first with one object, then with a second one in its
// stead. Its fields are its entity's jiggyFrame (game/entity.h).

constexpr int32_t kObjMsgBanjoJiggyFrameAward = 232;            // objMsgId_Banjo_JiggyFrame_Award
constexpr int32_t kObjMsgBanjoJiggyFrameAwardBasedOnFlag = 233; // objMsgId_Banjo_JiggyFrame_AwardBasedOnFlag

struct WorldMessageJiggyFrameAward : WorldMessage
{
    uint32_t place;   // 0x04, the place
    int32_t isSecond; // 0x08, set for the second object
    int32_t isShown;  // 0x0C, set to show it happen
};
struct WorldMessageJiggyFrameAwardFlag : WorldMessage
{
    uint32_t gameFlag; // 0x04, the game flag of a place's first or second object
    int32_t isShown;   // 0x08, set to show it happen
};

struct EntityAvatarJiggyFrameParams : AvatarParams
{
    AssetId partModels[2][6];       // 0x1C0, the first and second objects' models
    int32_t usesModelNodes;         // 0x1F0, set, the places are its model's nodes
    float placePositions[6][3];     // 0x1F4, the places when they aren't
    char partFlagNames[2][6][0x40]; // 0x23C, the objects' game flags
    uint32_t unk53C;                // 0x53C
    float unk540[3];                // 0x540
    float unk54C;                   // 0x54C
    float unk550;                   // 0x550
    float squareSpread;             // 0x554, how the squares spread as an object appears
    float squareTime;               // 0x558, and how long each takes
    float unk55C;                   // 0x55C
    uint32_t firstAppearCue;        // 0x560, the cues
    uint32_t secondAppearCue;       // 0x564
    uint32_t firstPlacedCue;        // 0x568
    uint32_t secondPlacedCue;       // 0x56C
    AssetId animation;              // 0x570, the objects' animation
    AssetId animationEvents;        // 0x574, and its events
};
static_assert(offsetof(EntityAvatarJiggyFrameParams, unk53C) == 0x53C);
static_assert(sizeof(EntityAvatarJiggyFrameParams) == 0x578);

const ObjectClass* EntityAvatarJiggyFrame_GetClass();                               // 0x824060C0
void EntityAvatarJiggyFrame_GetSize(ObjectSizes* sizes);                            // 0x824060A8
int32_t EntityAvatarJiggyFrame_Init(Object* object, const ObjCreateParams* params); // 0x82406150
void EntityAvatarJiggyFrame_Destroy(Object* object);                                // 0x82406780
void EntityAvatarJiggyFrame_Step(Entity* entity, GameWorld* world);                // 0x824067D8
void EntityAvatarJiggyFrame_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82406AD0
void EntityAvatarJiggyFrame_HandleMessage(Object* object, void* message);           // 0x82406B40

// Brings a place on to a later state: 1 to 5 for its first object, 6 to 10 for its second.
void EntityAvatarJiggyFrame_SetPlaceState(Entity* entity, int32_t place, int32_t state);       // 0x82406D00
void EntityAvatarJiggyFrame_CreatePlaceObject(Entity* entity, int32_t place, int32_t part); // 0x82407120, makes the object
void EntityAvatarJiggyFrame_PlayCue(Entity* entity, const uint32_t* cue); // 0x82407508
// Fills the places the first player has the flags of, showing it happen or not.
void EntityAvatarJiggyFrame_SyncSlotsFromPlayerFlags(Entity* entity, bool shown); // 0x82407590
void EntityAvatarJiggyFrame_ShowObjectLocator(Entity* entity, Entity* made, bool shown); // 0x82407688
void EntityAvatarJiggyFrame_PlayObjectAnimation(Entity* entity, Entity* made);      // 0x82407700
// The dialogs for the first place, all six first objects and all six second ones, once each.
void EntityAvatarJiggyFrame_PlayCarparkCompletionDialog(Entity* entity); // 0x824077B0
