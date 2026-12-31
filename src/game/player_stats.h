#pragma once

#include <cstdint>

#include "game/entity.h"

// The stats' bounds, from stat 1 (0x82100658): a minimum, then a maximum.
extern const float kPlayerStatBounds[31][2];

float Entity_GetStat(const Entity* entity, uint8_t stat);                    // 0x823D09D0
void actorBody_SetFullHealth(ActorBody* body, float value);                           // 0x82279920
void actorBody_SetGymLevel(ActorBody* actorBody, uint32_t kind, int32_t level); // 0x823CEDC8
