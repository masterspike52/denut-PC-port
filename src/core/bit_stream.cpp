#include "core/bit_stream.h"

#include <cmath>
#include <cstring>

#include "game/entity_math.h"

namespace
{
constexpr uint32_t kUnitVectorCells = 0x40000; // 512 rows; row r holds 2r + 1 cells
constexpr double kTwoOverPi = 0.6366197546520227; // dbl_82109B98, less precise than 2 / pi
} // namespace

// 0x821EB580
bool BitStream_WriteBits(BitStream* stream, uint32_t value, int32_t count)
{
    const uint32_t end = stream->bitOffset + count;
    if (((end + 7) >> 3) + stream->byteOffset > stream->size)
        return false;
    if (stream->bitOffset && end >= 8)
    {
        const uint32_t fill = 8 - stream->bitOffset;
        const uint32_t mask = (1u << fill) - 1;
        count -= fill;
        uint8_t& byte = stream->bytes[stream->byteOffset];
        byte &= ~static_cast<uint8_t>(mask << stream->bitOffset);
        byte |= static_cast<uint8_t>((mask & value) << stream->bitOffset);
        value >>= fill;
        stream->bitOffset = 0;
        ++stream->byteOffset;
    }
    if (count >= 8)
    {
        uint32_t bytes = static_cast<uint32_t>(count) >> 3;
        count &= 7;
        do
        {
            stream->bytes[stream->byteOffset++] = static_cast<uint8_t>(value);
            value >>= 8;
        } while (--bytes);
    }
    if (count > 0)
    {
        const uint32_t mask = (1u << count) - 1;
        uint8_t& byte = stream->bytes[stream->byteOffset];
        byte &= ~static_cast<uint8_t>(mask << stream->bitOffset);
        byte |= static_cast<uint8_t>((mask & value) << stream->bitOffset);
        stream->bitOffset += count;
    }
    return true;
}

// 0x82259310
uint32_t BitStream_ReadBits(BitStream* stream, int32_t count)
{
    uint32_t result = 0;
    uint32_t shift = 0;
    if (stream->bitOffset && stream->bitOffset + count >= 8)
    {
        shift = 8 - stream->bitOffset;
        count -= shift;
        result = stream->bytes[stream->byteOffset++] >> stream->bitOffset;
        stream->bitOffset = 0;
    }
    if (count >= 8)
    {
        uint32_t bytes = static_cast<uint32_t>(count) >> 3;
        count &= 7;
        do
        {
            result |= static_cast<uint32_t>(stream->bytes[stream->byteOffset++]) << shift;
            shift += 8;
        } while (--bytes);
    }
    if (count > 0)
    {
        const uint32_t mask = ~(~0u << count);
        result |= ((stream->bytes[stream->byteOffset] >> stream->bitOffset) & mask) << shift;
        stream->bitOffset += count;
    }
    return result;
}

// 0x82259278
uint64_t BitStream_ReadBitsChecked(BitStream* stream, int32_t count)
{
    const int32_t left = static_cast<int32_t>(8 * stream->size - 8 * stream->byteOffset - stream->bitOffset);
    if (left < count)
        return 0;
    uint64_t high = 0;
    if (count > 32)
    {
        high = static_cast<uint64_t>(BitStream_ReadBits(stream, count - 32)) << 32;
        count = 32;
    }
    return high | BitStream_ReadBits(stream, count);
}

// 0x82531B00. Yaw (z over x) picks the column and pitch (y over the xz length) the row, in the positive octant.
void BitStream_WriteCompressedUnitVector_82531B00(const float* v, BitStream* stream)
{
    static const uint64_t s_unitVectorWriteRows = // 0x82E2B918
        static_cast<uint64_t>(std::sqrt(static_cast<float>(static_cast<double>(kUnitVectorCells))));

    float x = v[0];
    float y = v[1];
    float z = v[2];
    bool negative = false;
    if (x < 0.0f)
    {
        x = Math_Fabs(x);
        negative = true;
    }
    BitStream_WriteBits(stream, negative, 1);
    negative = false;
    if (y < 0.0f)
    {
        y = -y;
        negative = true;
    }
    BitStream_WriteBits(stream, negative, 1);
    negative = false;
    if (z < 0.0f)
    {
        z = -z;
        negative = true;
    }
    BitStream_WriteBits(stream, negative, 1);

    double yaw = 0.0;
    if (!Float_IsNearZero(z) || !Float_IsNearZero(x))
        yaw = std::atan2(static_cast<double>(z), static_cast<double>(x));
    yaw *= kTwoOverPi;
    const double flat = std::sqrt(static_cast<double>(z) * z + static_cast<double>(x) * x);
    const double pitch = std::atan2(static_cast<double>(y), flat) * kTwoOverPi;

    const uint64_t rows = s_unitVectorWriteRows;
    uint64_t row = static_cast<uint64_t>((1.0 - pitch) * static_cast<double>(rows));
    if (row > rows - 1)
        row = rows - 1;
    const uint64_t cells = 2 * row + 1;
    uint64_t column = static_cast<uint64_t>(static_cast<double>(cells) * yaw);
    if (column > cells - 1)
        column = cells - 1;
    if (((stream->bitOffset + 25) >> 3) + stream->byteOffset <= stream->size)
        BitStream_WriteBits(stream, static_cast<uint32_t>(row * row + column), 18);
}

// 0x8239F130. Another copy of 82531B00, with its own static holding the same value.
void BitStream_WriteCompressedUnitVector(const float* v, BitStream* stream)
{
    BitStream_WriteCompressedUnitVector_82531B00(v, stream);
}

// 0x822B7EB0
bool BitStream_ReadBool(BitStream* stream)
{
    const int32_t left = static_cast<int32_t>(8 * stream->size - 8 * stream->byteOffset - stream->bitOffset);
    return left != 0 && BitStream_ReadBits(stream, 1) != 0;
}

// 0x822B7D80. The Xbox converts with fctidz, so a negative product clamps to the last row or column.
uint64_t UnitVector_AnglesToIndex(uint64_t rows, double yaw, double pitch)
{
    uint64_t row = static_cast<uint64_t>(static_cast<int64_t>((1.0 - pitch) * static_cast<double>(rows)));
    if (row > rows - 1)
        row = rows - 1;
    const uint64_t cells = 2 * row + 1;
    uint64_t column = static_cast<uint64_t>(static_cast<int64_t>(static_cast<double>(cells) * yaw));
    if (column > cells - 1)
        column = cells - 1;
    return row * row + column;
}

// 0x822B6B40
// 0x822B6BF8, with a count of 3
uint64_t BitBuffer_ReadBitsAt(const uint8_t* buffer, uint64_t bit, uint64_t count)
{
    uint32_t byte = static_cast<uint32_t>(bit >> 3);
    uint64_t offset = bit & 7;
    uint64_t value = 0;
    while (count)
    {
        if (offset)
        {
            const uint64_t take = 8 - offset > count ? count : 8 - offset;
            const uint64_t shift = 8 - take - offset;
            count -= take;
            value = (buffer[byte++] & (((1ull << take) - 1) << shift)) >> shift;
            offset = 0;
        }
        else if (count >= 8)
        {
            value = (value << 8) | buffer[byte++];
            count -= 8;
        }
        else
        {
            const uint64_t shift = 8 - count;
            value = (value << count) | ((buffer[byte] & (((1ull << count) - 1) << shift)) >> shift);
            count = 0;
        }
    }
    return value;
}

// 0x822B6CB8
// 0x822B6D90, with a count of 3
void BitBuffer_WriteBitsAt(uint8_t* buffer, uint64_t value, uint64_t bit, uint64_t count)
{
    uint32_t byte = static_cast<uint32_t>(bit >> 3);
    uint64_t offset = bit & 7;
    while (count)
    {
        if (offset)
        {
            const uint64_t take = 8 - offset > count ? count : 8 - offset;
            const uint64_t shift = 8 - take - offset;
            count -= take;
            const uint64_t mask = ((1ull << take) - 1) << shift;
            buffer[byte] = static_cast<uint8_t>((((value >> count) << shift) & mask) | (buffer[byte] & ~mask));
            ++byte;
            offset = 0;
        }
        else if (count >= 8)
        {
            count -= 8;
            buffer[byte++] = static_cast<uint8_t>(value >> count);
        }
        else
        {
            const uint64_t shift = 8 - count;
            const uint64_t mask = ((1ull << count) - 1) << shift;
            buffer[byte] = static_cast<uint8_t>(((value << shift) & mask) | (buffer[byte] & ~mask));
            count = 0;
        }
    }
}

// 0x824CEE80
void BitStream_ReadBytes(BitStream* stream, void* out, int32_t count)
{
    const int64_t left = 8LL * stream->size - 8LL * stream->byteOffset - stream->bitOffset;
    if (left < 8LL * count)
        return;
    auto* const bytes = static_cast<uint8_t*>(out);
    for (int32_t i = 0; i < count; ++i)
        bytes[i] = static_cast<uint8_t>(BitStream_ReadBits(stream, 8));
}

// 0x824CF178. A byte-aligned stream copies the bytes; otherwise each goes in as 8 bits.
bool BitStream_WriteBytes(BitStream* stream, const void* data, int32_t count)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    if (!stream->bitOffset)
    {
        if (stream->byteOffset + count > stream->size)
            return false;
        std::memcpy(stream->bytes + stream->byteOffset, bytes, count);
        stream->byteOffset += count;
        return true;
    }
    if (((stream->bitOffset + 7) >> 3) + stream->byteOffset + count > stream->size)
        return false;
    for (int32_t i = 0; i < count; ++i)
        BitStream_WriteBits(stream, bytes[i], 8);
    return true;
}

// 0x826C4A08
bool MultiplayerPrompts_util_826C4A08(BitStream* stream, const void* data, int32_t count)
{
    if (stream->bitOffset)
        return false;
    if (stream->byteOffset + count > stream->size)
        return false;
    std::memcpy(stream->bytes + stream->byteOffset, data, count);
    stream->byteOffset += count;
    return true;
}

// 0x826B61F0
bool BitStream_WriteZeroFlaggedBytes(BitStream* stream, const void* data, uint32_t count)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    bool written = true;
    for (uint32_t i = 0; i < count; ++i)
    {
        const bool zero = bytes[i] == 0;
        written = written && BitStream_WriteBits(stream, zero, 1);
        if (!zero)
            written = written && BitStream_WriteBits(stream, bytes[i], 8);
    }
    return written;
}

// 0x826B60C0
void BitStream_ReadZeroFlaggedBytes(BitStream* stream, void* out, uint32_t count)
{
    auto* const bytes = static_cast<uint8_t*>(out);
    for (uint32_t i = 0; i < count; ++i)
        bytes[i] = BitStream_ReadBitsOrZero(stream, 1) ? 0 : static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, 8));
}

// 0x82526188. The inverse of 82531B00, taking each cell's centre; Math_Sin and Math_Cos are the CRT's.
void BitStream_ReadCompressedUnitVector_82526188(BitStream* stream, float* v)
{
    constexpr double kHalfPi = 1.5707963705062866; // dbl_82109E68
    static const uint64_t s_unitVectorReadRows =   // 0x82E2AB38
        static_cast<uint64_t>(std::sqrt(static_cast<float>(static_cast<double>(kUnitVectorCells))));

    const bool negativeX = BitStream_ReadBool(stream);
    const bool negativeY = BitStream_ReadBool(stream);
    const bool negativeZ = BitStream_ReadBool(stream);
    const auto index = static_cast<uint32_t>(BitStream_ReadBitsChecked(stream, 18));
    const uint64_t row = static_cast<uint64_t>(std::sqrt(static_cast<float>(static_cast<double>(index))));
    const double column = static_cast<double>(index - row * row);
    const double yaw = (column + 0.5) / static_cast<double>(2 * row + 1) * kHalfPi;
    const double pitch = (static_cast<double>(row) + 0.5) / static_cast<double>(s_unitVectorReadRows);
    const float y = std::sin(static_cast<float>((1.0 - pitch) * kHalfPi));
    v[1] = y;
    const double flat = std::sqrt(1.0 - static_cast<double>(y * y));
    const float yawF = static_cast<float>(yaw);
    v[0] = static_cast<float>(std::cos(yawF) * flat);
    v[2] = static_cast<float>(std::sin(yawF) * flat);
    if (negativeX)
        v[0] = -v[0];
    if (negativeY)
        v[1] = -v[1];
    if (negativeZ)
        v[2] = -v[2];
}

// 0x8239F370. Another copy of 82526188, with its own statics holding the same values.
void BitStream_ReadCompressedUnitVector(BitStream* stream, float* v)
{
    BitStream_ReadCompressedUnitVector_82526188(stream, v);
}
