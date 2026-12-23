#pragma once

#include <cstdint>

#include "game/objects.h"

struct ActorState;
struct EntityAC8;
struct StateButtons;
struct WorldPad;

// Whether a press of the record's buttons, or on the ground of one up to 0.15 seconds ago, counts; uses it up.
bool entityStateLedgeGrab_util(const ActorState* state, const WorldPad* pad, const StateButtons* record); // 0x8253FF58
void entityStateTightRope_Slot5_helper(EntityAC8* body); // 0x823CC588, has its buddy go on with a carry it started

const ObjectClass* EntityStateLedgeGrab_GetClass(); // 0x82469B00
const ObjectClass* EntityStateSit_GetClass();       // 0x821BAED0
const ObjectClass* EntityStateTightRope_GetClass(); // 0x824763C8
