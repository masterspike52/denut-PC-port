#pragma once

#include <cstdint>

#include "game/objects.h"

struct ActorState;
struct ActorBody;
struct StateButtons;
struct WorldPad;

// Whether the record's buttons are pressed, or were up to 0.15 seconds ago while it takes input; uses the press up.
bool actorState_TakeButtonPress(const ActorState* state, const WorldPad* pad, const StateButtons* record); // 0x8253FF58
void banjoactorBody_SwitchBuddyToCarry(ActorBody* body); // 0x823CC588, has its buddy go on with a carry it started

const ObjectClass* EntityStateLedgeGrab_GetClass(); // 0x82469B00
const ObjectClass* EntityStateSit_GetClass();       // 0x821BAED0
const ObjectClass* EntityStateTightRope_GetClass(); // 0x824763C8
