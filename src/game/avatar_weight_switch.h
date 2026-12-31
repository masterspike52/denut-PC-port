#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// A platform on a spring that works a switch while there's weight enough on it. Its fields are its entity's
// weightSwitch (game/entity.h).

struct EntityAvatarWeightSwitchParams : AvatarParams
{
    int32_t requiredWeight;   // 0x1C0, the weight it takes
    uint8_t switchId;         // 0x1C4, the switch it works
    uint8_t modelValueSlot;   // 0x1C5, the model value it sets, and what to
    uint8_t modelValue;       // 0x1C6
    uint8_t staysDown;        // 0x1C7, set, it stays down
    float unk1C8;             // 0x1C8
    float unk1CC;             // 0x1CC
    float unk1D0;             // 0x1D0
    float unk1D4;             // 0x1D4
    float minDownTime;        // 0x1D8, how long it takes before it can come up
    float unk1DC;             // 0x1DC
    float startHeight;        // 0x1E0, how far above its place it starts
    float travelDown;         // 0x1E4, and how far below it goes
    float springDamping;      // 0x1E8, its spring's damping
    AssetId placedAsset;      // 0x1EC, what it makes where it is
    AssetId badge;            // 0x1F0, its badge
    char indicatorName[0x40]; // 0x1F4, its hud indicator, by name
};
static_assert(sizeof(EntityAvatarWeightSwitchParams) == 0x234);

const ObjectClass* EntityAvatarWeightSwitch_GetClass();                               // 0x8242FB70
void EntityAvatarWeightSwitch_GetSize(ObjectSizes* sizes);                            // 0x8242FB58
int32_t EntityAvatarWeightSwitch_Init(Object* object, const ObjCreateParams* params); // 0x8242FC00
void EntityAvatarWeightSwitch_Destroy(Object* object);                                // 0x8242FDB0
void EntityAvatarWeightSwitch_Step(Entity* entity, GameWorld* world);                // 0x8242FE80
void EntityAvatarWeightSwitch_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x82430088
void EntityAvatarWeightSwitch_HandleMessage(Object* object, void* message);           // 0x82430228
void EntityAvatarWeightSwitch_OnButtonPressed(Entity* entity);                        // 0x82430938
// Puts the phantom's box over where the switch was put.
void EntityAvatarWeightSwitch_PlacePhantom(Entity* entity); // 0x82430A28
