#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/actor_body.h"

struct WorldMessageHitByActor;

// The params of a banjoactorBody, type 38, which the entityBody classes' own follow.
struct BanjoactorBodyParams : ActorBodyParams
{
    int32_t hidingModelValue;       // 0x29C, the model values that hide what it holds things with
    int32_t secondHidingModelValue; // 0x2A0
    char startAnimName[0x40];       // 0x2A4, the names of the animations it carries things with
    char waterStartAnimName[0x40];  // 0x2E4
    char holdAnimName[0x40];        // 0x324
    char endAnimName[0x40];         // 0x364
    char waterEndAnimName[0x40];    // 0x3A4
    int32_t leapsWithoutTurning;    // 0x3E4, goes to EntityAC8::leapsWithoutTurning
    int32_t canBeSuckedUp;          // 0x3E8, set, it can be sucked up
    AssetId rideAsset;              // 0x3EC, the vehicle it rides, 0 for none
};
static_assert(sizeof(BanjoactorBodyParams) == 0x3F0);

const ObjectClass* BanjoactorBody_GetClass(); // 0x823CCAC8
// The actorBody's table with the banjoactorBody's own steps, which the entityBody classes start from.
void banjoactorBody_InitClass(ActorBodyClass* table); // 0x823CCB20

void banjoactorBody_GetSize(ObjectSizes* sizes);                            // 0x82436D48
int32_t banjoactorBody_Init(Object* object, const ObjCreateParams* params); // 0x823CDF88
void banjoactorBody_Destroy(Object* object);                                // 0x823CE0A8
void banjoactorBody_HandleMessage(Object* object, void* message);           // 0x82226750
void banjoactorBody_Slot5(Object* object, Entity* entity, GameWorld* world, WorldPad* pad); // 0x82227CC0
// Also keeps where it last stood, for its state 51.
void banjoactorBody_Slot6(Object* object, Entity* entity, GameWorld* world); // 0x8220FFA0
void banjoactorBody_Slot9(Object* object, Entity* entity, GameWorld* world); // 0x82206908
// In the water 141 or 130, over a drop 43, each when it has it; else the actorBody's.
int32_t banjoactorBody_Slot10(Object* object); // 0x823CE570
int32_t banjoactorBody_Slot11(Object* object); // 0x823CE6D8, 43 likewise, else the actorBody's
int32_t banjoactorBody_Slot17(Object* object); // 0x823CE758, its mover's when its entity's own body is its, else 89

// Has it slide while it stands on something too steep or slippery.
void banjoactorBody_Slot5_helper(EntityAC8* body); // 0x82227F18
// Hurts it while it's in the water it can't stand, or on ground of kind 12, burning with callout 64.
void banjoactorBody_Slot5_helper_822280D8(EntityAC8* body); // 0x822280D8
// Whether it's the local player's and can be hurt that way.
bool banjoactorBody_Slot5_helper_823CCBC0(const EntityAC8* body, const Entity* entity); // 0x823CCBC0
void banjoactorBody_util_823CCC80(EntityAC8* body, WorldMessageHitByActor* message);    // 0x823CCC80, takes the hit
// Lets go of what it holds and changes to the state, with the animation of a hit from the angle at the bone.
void banjoactorBody_util_823CDC18(EntityAC8* body, int32_t state, float angle, int16_t bone); // 0x823CDC18
void banjoactorBody_HandleMessage_helper(EntityAC8* body, const Entity* entity); // 0x823CE0E8, takes its stats
// Finds the water's surface from its middle to 10 under it, into its contacts[0]; 100 when there's none.
float banjoactorBody_HandleMessage_helper_823CE1C8(EntityAC8* body, GameWorld* world); // 0x823CE1C8
void banjoactorBody_util_823CE2D8(EntityAC8* body, uint32_t state); // 0x823CE2D8, sets its pickUpPhase
void banjoactorBody_util_823CE3B8(EntityAC8* body); // 0x823CE3B8, asks for its pickUpEntity over the network
// Whether it can sit in the seat's place: a seat of way 4 or 16 needs the state, others its seatPlaceKind.
bool banjoactorBody_util_823D11D0(const Entity* entity, const struct Entity_C40* seat, int32_t place); // 0x823D11D0
