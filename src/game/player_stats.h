#pragma once

#include <cstdint>

#include "game/entity.h"

// The stats' bounds, from stat 1 (0x82100658): a minimum, then a maximum.
extern const float kPlayerStatBounds[31][2];

float Common_util_823D09D0(const Entity* entity, uint8_t stat);                    // 0x823D09D0
void Common_util_82279920(EntityAC8* mind, float value);                           // 0x82279920
void entityMindPlayer_util_823CEDC8(EntityAC8* mind, uint32_t kind, int32_t level); // 0x823CEDC8
