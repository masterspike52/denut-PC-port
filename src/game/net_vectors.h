#pragma once

#include <cstdint>

struct BitStream;

// A direction as three sign bits, then 12 bits naming a cell of a 64-row triangle over the positive octant.
void NetVec3Mag7_WriteDirection(const float* v, BitStream* stream); // 0x822B7290
// The inverse, taking the cell's centre.
void NetVec3Mag7_ReadDirection(BitStream* stream, float* v); // 0x822B7958
// A magnitude as 7 bits from the buffer's high bit: a 4-bit exponent, 1 for 2^-6, and the mantissa's top 3 bits;
// denormal below 2^-6, 480 for 2^9 or more, and 0 for zero or a negative.
void NetVec3Mag7_EncodeMagnitude(uint8_t* out, double magnitude); // 0x822B6970
// A vector as 22 bits, its direction first and then its magnitude; 0 when it's within 0.1 of zero length.
uint32_t NetVec3Mag7_Pack(const float* v);            // 0x822B65A0
void NetVec3Mag7_Unpack(uint32_t packed, float* out); // 0x822B7030

// The Mag7 set with a finer direction and less range: 13 bits for a cell of a 90-row triangle, then a 3-bit
// exponent, 1 for 2^-2, and 3 bits of mantissa.
void NetVec3Mag6_WriteDirection(const float* v, BitStream* stream); // 0x822B7468
void NetVec3Mag6_ReadDirection(BitStream* stream, float* v);        // 0x822B7B10
void NetVec3Mag6_EncodeMagnitude(uint8_t* out, double magnitude);   // 0x822B6A60
uint32_t NetVec3Mag6_Pack(const float* v);                          // 0x822B6710
void NetVec3Mag6_Unpack(uint32_t packed, float* out);               // 0x822B7168

// A rotation's axis as three sign bits and 14 bits for a cell of a 128-row triangle.
void NetQuat_WriteAxis(const float* v, BitStream* stream); // 0x822B7780
void NetQuat_ReadAxis(BitStream* stream, float* v);        // 0x822B6E78
