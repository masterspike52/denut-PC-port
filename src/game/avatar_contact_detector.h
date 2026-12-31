#pragma once

#include <cstdint>

#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

// The contact detector: tells the challenge what touches it, and which contacts count is its params' choice.
struct EntityAvatarContactDetectorParams : AvatarParams
{
    float inactiveDelay;       // 0x1C0, how long without a contact makes it inactive, 0 for never
    float reportInterval;      // 0x1C4, the least time between two objMsgId_Banjo_Challenge_ContactedObject, 0 for none
    uint32_t contactKind;      // 0x1C8, which contacts count, 0 to 5
    char driverTagName[0x40];  // 0x1CC, the object tag a contact's driver needs
    int32_t unk20C;            // 0x20C
    int32_t snapsToLevelShape; // 0x210, set, it goes to the level shape it's put down in
    uint32_t contactCue;       // 0x214, the cue a contact plays
    float cueInterval;         // 0x218, the least time between two of it
    float cueImpulse;          // 0x21C, the impulse that plays it
};
static_assert(sizeof(EntityAvatarContactDetectorParams) == 0x220);

const ObjectClass* EntityAvatarContactDetector_GetClass();                               // 0x823FF668
void EntityAvatarContactDetector_GetSize(ObjectSizes* sizes);                            // 0x823FF650
int32_t EntityAvatarContactDetector_Init(Object* object, const ObjCreateParams* params); // 0x823FF708
void EntityAvatarContactDetector_Step(Entity* entity, GameWorld* world);                // 0x823FF7B0
void EntityAvatarContactDetector_StepAfterPhysics(Entity* entity, GameWorld* world);                // 0x823FFB08
void EntityAvatarContactDetector_HandleMessage(Object* object, void* message);           // 0x823FFB58
int32_t EntityAvatarContactDetector_CheckContacts(Entity* entity); // 0x823FFC90, whether one of its contacts counts
