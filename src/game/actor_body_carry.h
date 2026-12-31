#pragma once

#include <cstdint>

struct BanjoactorBodyParams;
struct Entity;
struct ActorBody;
struct BuddyCarryAnimSet;

// Makes the body's buddy, the animations it carries things with, when its params have model values for them.
void banjoactorBody_CreateCarryAnimSet(ActorBody* body, const BanjoactorBodyParams* params); // 0x823CC0A0

// Play the animation the set starts, goes on and ends with, by its playedSet; the last goes on with a carry of the
// kind.
void banjoactorBody_StartBuddyAnim(ActorBody* body, BuddyCarryAnimSet* set); // 0x823CC658
void banjoactorBody_LoopBuddyAnim(ActorBody* body, BuddyCarryAnimSet* set);         // 0x823CC880
int32_t banjoactorBody_EndBuddyAnim(ActorBody* body, BuddyCarryAnimSet* set);      // 0x823CC948
void banjoactorBody_LoopBuddyCarryAnim(ActorBody* body, int32_t kind);               // 0x823CCA30

// Its entity's onModelValue: a change to one of the set's model values stops the set.
void banjoactorBody_OnModelValue(Entity* entity, uint8_t index, uint8_t value, bool unk); // 0x823CC9D0

// Counts what keeps the set going and steps it.
void banjoactorBody_UpdateBuddy(ActorBody* body); // 0x822283D8
