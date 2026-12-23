#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "game/entity.h"
#include "game/state_common.h"

// What an actorBody does with the events in its entity's animations; most of it is footsteps, dust and callouts.

// Handles an objMsgId_Avatar_AnimationEvent by its event's type; always 0.
int32_t actorBody_HandleMessage_helper_82262FF0(EntityAC8* body,
                                                const actor_state::StateAnimationEventMessage* message); // 0x82262FF0
// Type 0xD: sets the flag it names, and clears it at its end.
void actorBody_HandleMessage_helper_82278F50(EntityAC8* body, const actor_state::StateAnimationEventMessage* message,
                                             const AnimMixEvent* event); // 0x82278F50
// Type 0x12: its eventParticles or underwaterEventParticles on model node 5, for as long as the event lasts.
void actorBody_HandleMessage_helper_82279000(EntityAC8* body, const actor_state::StateAnimationEventMessage* message,
                                             const AnimMixEvent* event); // 0x82279000
// Types 9 and 10: a push of distance (40 for 0) at the angle from the way it faces.
void actorBody_HandleMessage_helper_82279228(EntityAC8* body, int32_t distance, float angle); // 0x82279228
void actorBody_HandleMessage_helper_822794F0(EntityAC8* body); // 0x822794F0, types 0xE and 0xF: its surface's callout
void actorBody_PlayFootstepFx(EntityAC8* body, const AnimMixEvent* event); // 0x82262CC0, type 6
void UsesStr_dust(EntityAC8* body, const AnimMixEvent* event);             // 0x82279300, type 0x24
void UsesStr_dust_helper(EntityAC8* body, ParticleSpawnParams* params, const char* name); // 0x822795A8

// A surface's name, "none" for 0; null for one there isn't.
const char* SurfaceType_GetName(uint8_t surface); // 0x823ADB40
// The particles named by what is kicked up, the surface and an object tag, else the surface's default.
bool FxEmitter_FindKickedUp(AssetId* out, const char* name, const char* tag, const char* suffix,
                            uint8_t surface);                    // 0x823A8F20
bool FxEmitter_FindFootstepSplash(AssetId* out, const char* tag); // 0x823A9018, likewise those of a step in water
