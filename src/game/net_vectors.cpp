#include "game/net_vectors.h"

#include <cmath>
#include <cstring>

#include "core/bit_stream.h"
#include "game/entity_math.h"
#include "game/model_instance.h"

namespace
{
constexpr double kTwoOverPi = 0.6366197546520227; // dbl_82109B98, a float's worth
constexpr double kHalfPi = 1.5707963705062866;    // dbl_82109E68

// The rows of a triangle whose row r holds 2r + 1 cells, as each function's own static computes them.
uint64_t DirectionRows(uint32_t cells)
{
    return static_cast<uint64_t>(std::sqrt(static_cast<float>(static_cast<double>(cells))));
}

// A stream over the three bytes a packed vector is built in.
BitStream ScratchStream(uint8_t* bytes)
{
    BitStream stream{};
    stream.bytes = bytes;
    stream.size = 3;
    stream.buffer = bytes;
    stream.bufferSize = 3;
    return stream;
}

// Three sign bits, then the cell in the given bits.
void WriteDirection(const float* v, BitStream* stream, uint64_t rows, int32_t bits)
{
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
    const double flat = std::sqrt(static_cast<double>(x) * x + static_cast<double>(z) * z);
    const double pitch = std::atan2(static_cast<double>(y), flat);
    const uint64_t index = UnitVector_AnglesToIndex(rows, yaw * kTwoOverPi, pitch * kTwoOverPi);
    if (((stream->bitOffset + bits + 7) >> 3) + stream->byteOffset <= stream->size)
        BitStream_WriteBits(stream, static_cast<uint32_t>(index), bits);
}

void ReadDirection(BitStream* stream, float* v, uint64_t rows, int32_t bits)
{
    const bool negativeX = BitStream_ReadBool(stream);
    const bool negativeY = BitStream_ReadBool(stream);
    const bool negativeZ = BitStream_ReadBool(stream);
    const auto index = static_cast<uint32_t>(BitStream_ReadBitsChecked(stream, bits));
    const uint64_t row = static_cast<uint64_t>(std::sqrt(static_cast<float>(static_cast<double>(index))));
    const double column = static_cast<double>(index - row * row);
    const double yaw = (column + 0.5) / static_cast<double>(2 * row + 1) * kHalfPi;
    const double pitch = (static_cast<double>(row) + 0.5) / static_cast<double>(rows);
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

// The exponent less bias in exponentBits, then the mantissa's top 3 bits; denormal at 0, saturating at the top.
void EncodeMagnitude(uint8_t* out, double magnitude, uint32_t exponentBits, int64_t bias)
{
    const int64_t most = (1ll << exponentBits) - 1;
    uint64_t bits = 0;
    std::memcpy(&bits, &magnitude, sizeof(bits));
    const uint64_t mantissa = bits & ((1ull << 52) - 1);
    const int64_t exponent = static_cast<int64_t>((bits >> 52) & 0x7FF);
    uint64_t top = 0;
    if ((bits >> 63) || !exponent)
    {
        BitBuffer_WriteBitsAt(out, 0, 0, exponentBits);
    }
    else if (const int64_t biased = exponent - bias; biased > 0)
    {
        if (biased > most)
        {
            BitBuffer_WriteBitsAt(out, static_cast<uint64_t>(most), 0, exponentBits);
            top = 7;
        }
        else
        {
            BitBuffer_WriteBitsAt(out, static_cast<uint64_t>(biased), 0, exponentBits);
            top = mantissa >> 49;
        }
    }
    else
    {
        const uint64_t shift = static_cast<uint64_t>(-biased);
        BitBuffer_WriteBitsAt(out, 0, 0, exponentBits);
        if (shift < 63)
            top = ((mantissa | (1ull << 52)) >> (shift + 1)) >> 49;
    }
    BitBuffer_WriteBitsAt(out, top, exponentBits, 3);
}

using WriteDirectionFn = void (*)(const float* v, BitStream* stream);
using ReadDirectionFn = void (*)(BitStream* stream, float* v);
using EncodeMagnitudeFn = void (*)(uint8_t* out, double magnitude);

uint32_t Pack(const float* v, WriteDirectionFn writeDirection, EncodeMagnitudeFn encode, uint32_t exponentBits)
{
    const float length = Math_Sqrt_wrapper_829FBB18(v);
    if (Float_NearlyEqual(length, 0.0f, 0.1f))
        return 0;
    const float scale = 1.0f / length;
    float direction[3] = {v[0] * scale, v[1] * scale, v[2] * scale};
    for (float& part : direction)
    {
        if (part == 0.0f)
            part = 0.0f;
    }
    uint8_t bytes[3] = {};
    BitStream stream = ScratchStream(bytes);
    writeDirection(direction, &stream);
    uint8_t magnitude[2] = {};
    encode(magnitude, length);
    const uint64_t high = 8 * BitBuffer_ReadBitsAt(magnitude, 0, exponentBits);
    const uint64_t low = BitBuffer_ReadBitsAt(magnitude, exponentBits, 3);
    if (((stream.bitOffset + exponentBits + 10) >> 3) + stream.byteOffset <= stream.size)
        BitStream_WriteBits(&stream, static_cast<uint32_t>(high | low), static_cast<int32_t>(exponentBits + 3));
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    return static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, 22));
}

void Unpack(uint32_t packed, float* out, ReadDirectionFn readDirection, uint32_t exponentBits, uint64_t bias)
{
    uint8_t bytes[3] = {};
    BitStream stream = ScratchStream(bytes);
    BitStream_WriteBits(&stream, packed, 22);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    float direction[4];
    readDirection(&stream, direction);
    const uint64_t encoded = BitStream_ReadBitsChecked(&stream, static_cast<int32_t>(exponentBits + 3));
    uint8_t magnitude[1] = {};
    BitBuffer_WriteBitsAt(magnitude, encoded >> 3, 0, exponentBits);
    BitBuffer_WriteBitsAt(magnitude, encoded & 7, exponentBits, 3);
    const uint64_t exponent = BitBuffer_ReadBitsAt(magnitude, 0, exponentBits);
    const uint64_t top = BitBuffer_ReadBitsAt(magnitude, exponentBits, 3);
    double length = 0.0;
    if (exponent)
    {
        const uint64_t bits = ((exponent + bias) << 52) | (top << 49);
        std::memcpy(&length, &bits, sizeof(length));
    }
    else if (top)
    {
        uint64_t fraction = top << 49;
        uint64_t biased = bias + 1;
        while (!(fraction & ~((1ull << 52) - 1)))
        {
            fraction <<= 1;
            --biased;
        }
        const uint64_t bits = (biased << 52) | (fraction & ((1ull << 52) - 1));
        std::memcpy(&length, &bits, sizeof(length));
    }
    Vector3_Scale(direction, out, static_cast<float>(length));
}
} // namespace

// 0x822B7290
void NetVec3Mag7_WriteDirection(const float* v, BitStream* stream)
{
    static const uint64_t s_mag7WriteRows = DirectionRows(0x1000); // 0x82E2CB28
    WriteDirection(v, stream, s_mag7WriteRows, 12);
}

// 0x822B7958
void NetVec3Mag7_ReadDirection(BitStream* stream, float* v)
{
    static const uint64_t s_mag7ReadRows = DirectionRows(0x1000); // 0x82E2DDF8
    ReadDirection(stream, v, s_mag7ReadRows, 12);
}

// 0x822B6970
void NetVec3Mag7_EncodeMagnitude(uint8_t* out, double magnitude)
{
    EncodeMagnitude(out, magnitude, 4, 0x3F8);
}

// 0x822B65A0
uint32_t NetVec3Mag7_Pack(const float* v)
{
    return Pack(v, NetVec3Mag7_WriteDirection, NetVec3Mag7_EncodeMagnitude, 4);
}

// 0x822B7030
void NetVec3Mag7_Unpack(uint32_t packed, float* out)
{
    Unpack(packed, out, NetVec3Mag7_ReadDirection, 4, 0x3F8);
}

// 0x822B7468
void NetVec3Mag6_WriteDirection(const float* v, BitStream* stream)
{
    static const uint64_t rows = DirectionRows(0x2000);
    WriteDirection(v, stream, rows, 13);
}

// 0x822B7B10
void NetVec3Mag6_ReadDirection(BitStream* stream, float* v)
{
    static const uint64_t s_mag6ReadRows = DirectionRows(0x2000); // 0x82E2DDE0
    ReadDirection(stream, v, s_mag6ReadRows, 13);
}

// 0x822B6A60
void NetVec3Mag6_EncodeMagnitude(uint8_t* out, double magnitude)
{
    EncodeMagnitude(out, magnitude, 3, 0x3FC);
}

// 0x822B6710
uint32_t NetVec3Mag6_Pack(const float* v)
{
    return Pack(v, NetVec3Mag6_WriteDirection, NetVec3Mag6_EncodeMagnitude, 3);
}

// 0x822B7168
void NetVec3Mag6_Unpack(uint32_t packed, float* out)
{
    Unpack(packed, out, NetVec3Mag6_ReadDirection, 3, 0x3FC);
}

// 0x822B7780
void NetQuat_WriteAxis(const float* v, BitStream* stream)
{
    static const uint64_t s_quatAxisWriteRows = DirectionRows(0x4000); // 0x82E2CAF8
    WriteDirection(v, stream, s_quatAxisWriteRows, 14);
}

// 0x822B6E78
// 0x8235FA18, the net field's copy of it
void NetQuat_ReadAxis(BitStream* stream, float* v)
{
    static const uint64_t s_quatAxisReadRows = DirectionRows(0x4000); // 0x82E2DE10
    ReadDirection(stream, v, s_quatAxisReadRows, 14);
}
