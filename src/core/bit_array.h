#pragma once

#include <cstdint>

// Bits are numbered from the most significant bit of each byte.
void Presence_Set(uint8_t* bits, uint32_t index);         // 0x8220B348
bool Presence_Test(const uint8_t* bits, uint32_t index);  // 0x82223E68
void Presence_Clear(uint8_t* bits, uint32_t index);       // 0x8220B5C8
