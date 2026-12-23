#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

// Type 2, the props: avatars that take damage, stick to attach points and break into others. The classes deriving
// from it keep their fields after its Entity_AC0Props (game/entity.h).

struct WorldMessagePropDestroyed : WorldMessage // objMsgId_Scene_PropDestroyed, 16 bytes on the Xbox
{
    Entity* prop;     // 0x04, the prop
    GameWorld* world; // 0x08, its world
    int32_t unk0C;    // 0x0C, its params' 0x1D3
};
struct WorldMessageAttachPointTags : WorldMessage // objMsgId_Banjo_Avatar_GetAttachPointTags, 12 bytes on the Xbox
{
    uint32_t attachTag;     // 0x04, the prop's own tag
    int32_t attachDistance; // 0x08, and how near it has to be
};

struct PropsParams : AvatarParams
{
    uint8_t unk1C0;        // 0x1C0, set, its noCarryCount is raised
    uint8_t unk1C1;        // 0x1C1, set, its 0x1B7 is
    uint8_t canBeSuckedUp; // 0x1C2, set, it can be sucked up
    uint8_t unk1C3[4];
    uint8_t hasTargetBox;         // 0x1C7, set, it has a grid box
    int32_t targetBoxFlags;       // 0x1C8, that box's flags
    int32_t allegiance;           // 0x1CC, and kind, 0 for its own
    uint8_t takesDamage;          // 0x1D0, set, it takes damage and attaches
    uint8_t unk1D1;               // 0x1D1
    uint8_t reddensWhenDamaged;   // 0x1D2, set, it reddens as it's damaged
    uint8_t unk1D3;               // 0x1D3, what objMsgId_Scene_PropDestroyed says of it
    uint8_t startsAttached;       // 0x1D4, set, it starts attached
    uint8_t impulseDetaches;      // 0x1D5, set, an impulse over detachImpulse knocks it off
    uint8_t damageDetaches;       // 0x1D6, set, damage over detachDamage does
    uint8_t totalDamageDetaches;  // 0x1D7, set, damage adding up to over detachTotalDamage does
    float detachImpulse;          // 0x1D8
    float detachDamage;           // 0x1DC
    float detachTotalDamage;      // 0x1E0
    float totalDamageDecay;       // 0x1E4, how much of what has added up goes each step
    float minDamage;              // 0x1E8, the least damage that counts
    float strength;               // 0x1EC, how much it takes
    char damageColumnName[0x40];  // 0x1F0, its column in the world's 0xEA0 table; "default_props" without one
    char destroyingRowName[0x40]; // 0x230, the kind of contact there that destroys it at once
    float destroyedStayTime;      // 0x270, how long it stays once destroyed
    uint8_t leftObjectCount;      // 0x274, how many objects it then leaves
    uint8_t leftObjectKind;       // 0x275, their kind: 0 an object, 1 one the world lists and 2 a vehicle block
    uint8_t leftBlockGroup;       // 0x276, the level's loose blocks it leaves
    uint8_t unk277;
    AssetId leftObjectAsset;      // 0x278, those objects' params
    AssetId leftObjectExtraAsset; // 0x27C
    float drag[3];                // 0x280, its drag, the most speed that counts for it, and its drag in water
    uint32_t ownPointTag;         // 0x28C, the tag of the attach point it makes
    uint32_t attachTag;           // 0x290, and its own
    float attachDistance;         // 0x294, how near one has to be
    float lifetime;               // 0x298, how long it lasts, 0 for good
    uint8_t unk29C[4];
    uint8_t setsModelValues;      // 0x2A0, set for the two model values that follow
    uint8_t firstModelValueSlot;  // 0x2A1
    uint8_t firstModelValue;      // 0x2A2
    uint8_t secondModelValueSlot; // 0x2A3
    uint8_t secondModelValue;     // 0x2A4
    uint8_t locatorChallengeKind; // 0x2A5, the kind of challenge that shows its "propLocator"
    uint8_t unk2A6[2];
    uint32_t locatorChallengeBits; // 0x2A8, those challenges' bits
};
static_assert(sizeof(PropsParams) == 0x2AC);

const ObjectClass* Props_GetClass();                               // 0x8236F570
void props_InitClass(AvatarClass* objectClass);                    // 0x8236F5B8
void props_GetSize(ObjectSizes* sizes);                            // 0x8236F558
int32_t props_Init(Object* object, const ObjCreateParams* params); // 0x8236FC30
void props_HandleMessage(Object* object, void* message);           // 0x8236FF30
MultiplayerObject* props_Slot4(struct MultiplayerSession* party);  // 0x8236F638
void props_Slot5(Entity* entity, GameWorld* world);                // 0x82237038
void props_Slot6(Entity* entity, GameWorld* world);                // 0x821DD660

// Makes the attach point of one that has a tag for it, and holds it where it is when it starts attached.
void props_HandleMessage_helper(Entity* entity); // 0x8236F6B0
void props_HandleMessage_helper_8236F8D8(Entity* entity, uint32_t point); // 0x8236F8D8, attaches it to the point
void props_shared(Entity* entity, GameWorld* world);                      // 0x8236FEB8, makes its grid box
void Common_util_823703C0(Entity* entity);        // 0x823703C0, slows its body, by more in water
int32_t Common_util_helper_82370550(Entity* entity); // 0x82370550, whether it's in water
void Common_util_821DD6A0(Entity* entity); // 0x821DD6A0, frees its body once destroyed, or puts it on its point
// Holds its body still once it's attached and frees it once it's not; whether either happened.
bool Common_util_helper(Entity* entity); // 0x821BD428

// The damage its new contacts do, one for each that touched it over the threshold; hardest gets their most impulse.
float EntityPropsCPUChip_util(Entity* entity, int32_t column, float threshold, float* hardest); // 0x822430F8
void UsesStr_dialog_componentsincrate(Entity* entity); // 0x82242C20, its damage, and what it leaves once destroyed
void UsesStr_dialog_componentsincrate_helper(Entity* entity, int32_t attached); // 0x8236F7D8
void UsesStr_dialog_componentsincrate_helper_8236F9D8(Entity* entity); // 0x8236F9D8, leaves one of its objects
