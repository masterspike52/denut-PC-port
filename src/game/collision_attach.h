#pragma once

#include <cstdint>

#include "game/collision_info.h"
#include "game/entity.h"

// An element of an entity's bodyListeners: another body its contacts come from. 8 bytes on the Xbox.
struct EntityBodyListener
{
    void* body;                      // 0x00, the body
    CollisionInfoListener* listener; // 0x04, the listener on it
};

// Puts a collision listener on the body, its contacts to go to the entity, and takes it off again.
void avatar_AddBodyContactListener(Entity* entity, void* body, Entity* other); // 0x822A0480
void avatar_RemoveBodyContactListener(Entity* entity, void* body);             // 0x822A0508

// Stops the effects and sets how many impact and scrape slots a body of its size uses, up to the maximums.
void CollisionEffects_SetSlotCountsByBodySize(CollisionEffects* effects, GameWorld* world, void* body, int32_t maxImpacts,
                                   int32_t maxScrapes); // 0x822A2988
// Puts the info's own listener on the body unless noListener is set, then readies its sounds and effects.
void CollisionInfo_AttachToBody(CollisionInfo* info, void* body, GameWorld* world, int32_t maxImpacts,
                                int32_t maxScrapes, int32_t soundSlots, int32_t noListener,
                                int32_t listenerFlags); // 0x822A0E38
