#pragma once

struct Entity;
struct ObjectClass;

const ObjectClass* EntityStateDive_GetClass();        // 0x824570B0
const ObjectClass* EntityStateIntoWater_GetClass();   // 0x824643E0
const ObjectClass* EntityStateSwim_GetClass();        // 0x82474010
const ObjectClass* EntityStateSwimStill_GetClass();   // 0x824747D8
const ObjectClass* EntityStateSwimSurface_GetClass(); // 0x824751C0
const ObjectClass* EntityStateTreadWater_GetClass();  // 0x82477650

// Adds a ripple decal round an entity near the player now and then: a large slow one while it's still. always, at once.
void entityStateTreadWater_util(Entity* entity, bool still, bool always); // 0x82541660
