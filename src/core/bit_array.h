#pragma once

#include <cstdint>

// Bits are numbered from the most significant bit of each byte.
void BitArray_Set(uint8_t* bits, uint32_t index);         // 0x8220B348
bool BitArray_Test(const uint8_t* bits, uint32_t index);  // 0x82223E68
void BitArray_Clear(uint8_t* bits, uint32_t index);       // 0x8220B5C8
