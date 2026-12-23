#pragma once

#include <cstdint>

// 24 bytes on the Xbox. Bits fill each byte from the low end.
struct BitStream
{
    uint32_t bitOffset;  // 0x00, the bit within the current byte
    uint32_t byteOffset; // 0x04, the current byte
    uint8_t* bytes;      // 0x08, the data
    uint32_t size;       // 0x0C, its size in bytes
    uint8_t* buffer;     // 0x10, the data again
    uint32_t bufferSize; // 0x14, its size again
};

// False, writing nothing, when the bits don't fit.
bool BitStream_WriteBits(BitStream* stream, uint32_t value, int32_t count); // 0x821EB580
uint32_t BitStream_ReadBits(BitStream* stream, int32_t count);              // 0x82259310
// Inlined: the bits, or 0 when fewer are left.
inline uint32_t BitStream_ReadBitsOrZero(BitStream* stream, int32_t count)
{
    const auto left = static_cast<int32_t>(8 * stream->size - 8 * stream->byteOffset - stream->bitOffset);
    return left < count ? 0 : BitStream_ReadBits(stream, count);
}
// 0 when fewer bits are left; over 32 bits, the first count - 32 are the high word.
uint64_t BitStream_ReadBitsChecked(BitStream* stream, int32_t count); // 0x82259278
// Three sign bits, then 18 bits: the row of a 512-row triangle by pitch, squared, plus the column by yaw.
void BitStream_WriteCompressedUnitVector_82531B00(const float* v, BitStream* stream); // 0x82531B00
void BitStream_WriteCompressedUnitVector(const float* v, BitStream* stream);          // 0x8239F130
void BitStream_ReadCompressedUnitVector_82526188(BitStream* stream, float* v);       // 0x82526188
void BitStream_ReadCompressedUnitVector(BitStream* stream, float* v);                // 0x8239F370
bool BitStream_ReadBool(BitStream* stream); // 0x822B7EB0, false when no bit is left
// A cell of a triangle of rows rows, row r holding 2r + 1: the row by pitch and the column by yaw, both in quarter
// turns from 0 to 1.
uint64_t UnitVector_AnglesToIndex(uint64_t rows, double yaw, double pitch); // 0x822B7D80
// Count bits from the bit offset, each byte's high bit first.
uint64_t BitBuffer_ReadBitsAt(const uint8_t* buffer, uint64_t bit, uint64_t count);          // 0x822B6B40
void BitBuffer_WriteBitsAt(uint8_t* buffer, uint64_t value, uint64_t bit, uint64_t count); // 0x822B6CB8
// Reads nothing when fewer bits are left.
void BitStream_ReadBytes(BitStream* stream, void* out, int32_t count);         // 0x824CEE80
bool BitStream_WriteBytes(BitStream* stream, const void* data, int32_t count); // 0x824CF178, false when they don't fit
// Copies the bytes in only at a byte boundary, and only when they fit.
bool MultiplayerPrompts_util_826C4A08(BitStream* stream, const void* data, int32_t count); // 0x826C4A08
// Each byte as a set bit when it's zero, else a clear bit and its 8 bits; writing stops at the first that doesn't fit.
bool BitStream_WriteZeroFlaggedBytes(BitStream* stream, const void* data, uint32_t count); // 0x826B61F0
void BitStream_ReadZeroFlaggedBytes(BitStream* stream, void* out, uint32_t count);         // 0x826B60C0
