#pragma once

#include <cstdint>

struct Entity;
struct ObjectClass;

const ObjectClass* EntityStateCoast_GetClass();          // 0x8226E218
const ObjectClass* EntityStateDialog_GetClass();         // 0x82455E08
const ObjectClass* EntityStateDie_GetClass();            // 0x82456098
const ObjectClass* EntityStateDisableGadgets_GetClass(); // 0x824567E0
const ObjectClass* EntityStateEat_GetClass();            // 0x8245E820
const ObjectClass* EntityStateHidden_GetClass();         // 0x82462578

// Tells of the entity's death, and takes it out of the world unless it's a player or its body's hitReactions keeps it.
void Common_util_823A3140(Entity* entity); // 0x823A3140
// objMsgId_Scene_ActorDied to the level's script, and objMsgId_Actor_DieDeleteNotification to the entity itself.
void entityStateKnockDown_util_823A31B8(Entity* entity); // 0x823A31B8
