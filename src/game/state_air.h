#pragma once

#include <cstdint>

struct ActorState;
struct ActorBody;
struct ObjectClass;

const ObjectClass* EntityStateFall_GetClass();          // 0x8245EF40
const ObjectClass* EntityStateFlip_GetClass();          // 0x8245F698
const ObjectClass* EntityStateFly_GetClass();           // 0x824600A0
const ObjectClass* EntityStateFlyStill_GetClass();      // 0x82461708
const ObjectClass* EntityStateJump_GetClass();          // 0x82464A08
const ObjectClass* EntityStateJumpAtVehicle_GetClass(); // 0x82465C30
const ObjectClass* EntityStateJumpSlam_GetClass();      // 0x82466570
const ObjectClass* EntityStateTakeOff_GetClass();       // 0x82475A58
const ObjectClass* EntityStateWhirlwind_GetClass();     // 0x82479F68

void actorBody_SetAvoidsObstacles(ActorBody* body, int32_t on); // 0x82279B98, has its body steer round what's ahead, or not
// Changes to next with the tightrope it touches in the body's tightrope.
bool actorState_ChangeOnTouchingTightrope(ActorState* state, const int32_t* next, int32_t jumped); // 0x82249BB0
