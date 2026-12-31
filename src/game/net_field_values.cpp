#include <algorithm>
#include <cstdint>

#include "core/bit_stream.h"
#include "game/entity_math.h"
#include "game/multiplayer.h"
#include "game/net_vectors.h"

// What the packed net fields hold, read and written. Each write goes to the field's peers as its byte set does.

namespace
{
constexpr int32_t kVectorBits = 22;
constexpr double kPi = 3.141592741012573;
constexpr double kTwoPi = 6.283185482025146;
constexpr double kOneOverPi = 0.3183098773260113;
constexpr int64_t kAngleSteps = 256; // in half a turn
constexpr int32_t kAngleBits = 8;
constexpr int32_t kTripleWidths[3] = {3, 2, 2}; // unk_82160D54

BitStream StreamOf(uint8_t* bytes, uint32_t size)
{
    return BitStream{0, 0, bytes, size, bytes, size};
}

uint32_t ReadVectorBits(NetField* field)
{
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream = StreamOf(bytes, 3);
    return BitStream_ReadBits(&stream, kVectorBits);
}
} // namespace

// 0x822B4430. Bit widths from unk_82110B54 and the greatest values from unk_82110B90; zero gets a set sign bit.
void NetField_WritePosition(NetField* field, const float* v)
{
    constexpr float kUnitsPerMetre = 32.0f;
    constexpr uint32_t kMost = 32767;
    uint8_t bytes[6] = {};
    BitStream stream = StreamOf(bytes, sizeof(bytes));
    for (int i = 0; i < 3; ++i)
    {
        const float scaled = v[i] * kUnitsPerMetre;
        const auto magnitude = static_cast<uint32_t>(static_cast<int64_t>(Math_Fabs(scaled)));
        const bool positive = scaled >= 0.0f || magnitude == 0;
        BitStream_WriteBits(&stream, positive ? 1u : 0u, 1);
        BitStream_WriteBits(&stream, std::min(magnitude, kMost), 15);
    }
    NetField_SetBytes6(field, bytes);
}

// 0x822B45B0. The angle is the middle of its step.
void NetField_ReadRotation(NetField* field, Vec4* out)
{
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream = StreamOf(bytes, 4);
    const auto step = static_cast<double>(BitStream_ReadBitsChecked(&stream, kAngleBits));
    const double angle = (step + 0.5) * 0.00390625 * kPi;
    float axis[4];
    NetQuat_ReadAxis(&stream, axis);
    Quaternion_FromAxisAngle(axis, static_cast<float>(angle), out);
}

// 0x822B46A0. A turn past a half goes the other way about the opposite axis. The last 7 bits stay as they were.
void NetField_WriteRotation(NetField* field, const Vec4* q)
{
    constexpr int32_t kRotationBits = 25;
    float axis[4];
    double angle = Quaternion_ToAxisAngle(q, axis);
    if (angle < 0.0)
        angle += kTwoPi;
    if (angle >= kPi)
    {
        angle = kTwoPi - angle;
        for (int i = 0; i < 3; ++i)
            axis[i] = -axis[i];
    }
    int64_t step = static_cast<int64_t>(angle * kOneOverPi * static_cast<double>(kAngleSteps));
    if (step == kAngleSteps)
        step = kAngleSteps - 1;
    uint8_t packed[4] = {};
    BitStream packedStream = StreamOf(packed, sizeof(packed));
    BitStream_WriteBits(&packedStream, static_cast<uint32_t>(step), kAngleBits);
    NetQuat_WriteAxis(axis, &packedStream);
    BitStream reader = StreamOf(packed, sizeof(packed));
    const auto bits = static_cast<uint32_t>(BitStream_ReadBitsChecked(&reader, kRotationBits));

    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream = StreamOf(bytes, 4);
    BitStream_WriteBits(&stream, bits, kRotationBits);
    NetField_SetBytes4(field, bytes);
}

// 0x822B47F0
void NetField_ReadVec3Mag7(NetField* field, float* out)
{
    NetVec3Mag7_Unpack(ReadVectorBits(field), out);
}

// 0x822B4888. The last 2 bits stay as they were.
void NetField_WriteVec3Mag7(NetField* field, const float* v)
{
    const uint32_t packed = NetVec3Mag7_Pack(v);
    uint8_t bytes[16];
    field->CopyLocalBytes(bytes);
    BitStream stream = StreamOf(bytes, 3);
    BitStream_WriteBits(&stream, packed, kVectorBits);
    NetField_SetBytes3(field, bytes);
}

// 0x822B4920
void NetField_ReadVec3Mag6(NetField* field, float* out)
{
    NetVec3Mag6_Unpack(ReadVectorBits(field), out);
}

// 0x825F40D0
void NetField_WriteQuantizedTriple(NetField* field, float a, float b, float c)
{
    const uint32_t values[3] = {
        static_cast<uint32_t>(static_cast<int64_t>((a - -1.0f) * 0.5f * 6.0f)),
        static_cast<uint32_t>(static_cast<int64_t>(b * 3.0f)),
        static_cast<uint32_t>(static_cast<int64_t>(c * 3.0f)),
    };
    uint8_t byte = 0;
    BitStream stream = StreamOf(&byte, 1);
    for (int i = 0; i < 3; ++i)
        BitStream_WriteBits(&stream, values[i], kTripleWidths[i]);
    NetField_SetPackedByte(field, &byte);
}

// 0x825F41E0
void NetField_ReadQuantizedTriple(NetField* field, float* a, float* b, float* c)
{
    uint8_t bytes[8];
    field->CopyLocalBytes(bytes);
    BitStream stream = StreamOf(bytes, 1);
    uint32_t values[3];
    for (int i = 0; i < 3; ++i)
        values[i] = BitStream_ReadBitsOrZero(&stream, kTripleWidths[i]);
    *a = static_cast<float>(values[0]) * 2.0f * 0.16666667f - 1.0f;
    *b = static_cast<float>(values[1]) * 0.33333334f;
    *c = static_cast<float>(values[2]) * 0.33333334f;
}

// 0x8268F8C8. As the scalar sets do, within the description's signed range, though it never sends a field whole.
void NetField_SetIntInRange(NetField* field, int32_t value)
{
    const NetFieldDesc* const desc = field->desc;
    if (value < static_cast<int32_t>(desc->minWord) || value > static_cast<int32_t>(desc->maxWord))
        return;
    NetFieldOwner* const owner = field->owner;
    if (!owner)
        return;
    uint32_t* stored = nullptr;
    if (owner->AsPeers() || owner->AsDirect())
        stored = &field->current.contents;
    else if (NetFieldReceived* const pending = owner->AsReceived())
        stored = &pending->peerValues.contents[field->party->localMachine->peerSlot];
    if (!stored || static_cast<uint32_t>(value) == *stored)
        return;
    field->OnLocalChanging();
    *stored = static_cast<uint32_t>(value);
    field->OnLocalChanged();
    if (!field->desc->bypassesDirtyList)
        MultiplayerSession_AddDirtyField(field->party, field);
}
