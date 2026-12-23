#pragma once

#include "game/state_common.h"

// The states that play an animation through and go on to standing or treading water.
const ObjectClass* EntityStateAnim2Stand_GetClass();      // 0x822301A0
const ObjectClass* EntityStateAnim2TreadWater_GetClass(); // 0x82452468

// Changes to the state once it's off the floor over a drop; keepGoing holds its steering back for 0.3 seconds when the
// stick is pushed.
bool entityStateAnim2Stand_util(ActorState* state, const int32_t* next, const WorldPad* pad, int32_t keepGoing,
                                float scale); // 0x821E8C10
