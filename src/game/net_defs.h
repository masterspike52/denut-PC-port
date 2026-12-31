#pragma once

#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>

#include "core/caff.h"
#include "core/memory.h"
#include "game/multiplayer.h"
#include "game/net_vectors.h"

// The bytes of a byte array value: up to four in its word, more at its address.
const uint8_t* NetDefValueBytes(const NetFieldValue* value);
// Writes the value's first bits: a flag for all zero, then each whole byte as a flag for zero or its 8 bits, and the
// bits left over likewise unless there's only one.
void NetDefBits_Write(BitStream* stream, const NetFieldValue* value, uint32_t bits);
// Reads them back into the value, made a byte array. Without a value it skips them, though not as they were written.
void NetDefBits_Read(BitStream* stream, NetFieldValue* value, uint32_t bits);
// "NetDefBits_c<bytes> - {0x...}", two hex digits a byte.
std::string NetDefBits_ToString(const NetFieldValue* value, uint32_t bytes);
// "<name><part,part,...,> - {<inner>}", with the empty template slots up to 15 printed as nothing.
std::string NetDefPacked_ToString(const char* name, std::initializer_list<uint32_t> parts, const std::string& inner);

// A field of Bits bits kept as a byte array that starts all zero. Each instance has its own Xbox functions, listed
// where net_defs.cpp instantiates it.
template <uint32_t Bits>
class NetDefBits_c : public NetFieldDesc
{
public:
    static constexpr uint32_t kBytes = (Bits + 7) / 8;

    explicit NetDefBits_c(int32_t ownerKind) : NetFieldDesc(ownerKind)
    {
        defaultValue.kind = 7;
        defaultValue.byteCount = kBytes;
        defaultValue.contents = 0;
        if (kBytes > 4)
        {
            void* const bytes = Mem_Alloc(kBytes);
            std::memset(bytes, 0, kBytes);
            defaultValue.contents = Caff_Address(bytes);
        }
    }
    ~NetDefBits_c() override {}
    void WriteValue(MultiplayerSession*, BitStream* stream, const NetFieldValue* value) override
    {
        NetDefBits_Write(stream, value, Bits);
    }
    void ReadValue(MultiplayerSession*, BitStream* stream, NetFieldValue* value) override
    {
        NetDefBits_Read(stream, value, Bits);
    }
    std::string FormatValue(int32_t, const NetFieldValue* value) override
    {
        return NetDefBits_ToString(value, kBytes);
    }
};

// Bit fields of the given widths packed in one byte array, sent from the owner to all.
template <uint32_t... Parts>
class NetDefPackedBitsOneToAll_c : public NetDefBits_c<(Parts + ...)>
{
public:
    NetDefPackedBitsOneToAll_c() : NetDefBits_c<(Parts + ...)>(1) {}
    std::string FormatValue(int32_t html, const NetFieldValue* value) override
    {
        return NetDefPacked_ToString("NetDefPackedBitsOneToAll_c<", {Parts...},
                                     NetDefBits_c<(Parts + ...)>::FormatValue(html, value));
    }
};

// Its twin for a field each machine sends its own value of.
template <uint32_t... Parts>
class NetDefPackedBitsAllToArray_c : public NetDefBits_c<(Parts + ...)>
{
public:
    NetDefPackedBitsAllToArray_c() : NetDefBits_c<(Parts + ...)>(2) {}
    std::string FormatValue(int32_t html, const NetFieldValue* value) override
    {
        return NetDefPacked_ToString("NetDefPackedBitsAllToArray_c<", {Parts...},
                                     NetDefBits_c<(Parts + ...)>::FormatValue(html, value));
    }
};

// vtable 0x821166C8, 88 bytes on the Xbox: a position in 32nds, each axis as a sign bit, set from 0 up, and 15 bits.
class NetDefQuantisedVector3OneToAll_c : public NetDefPackedBitsOneToAll_c<1, 15, 1, 15, 1, 15>
{
public:
    std::string FormatValue(int32_t html, const NetFieldValue* value) override; // 0x8235D2D0
};

// vtable 0x82116774, 88 bytes on the Xbox: a rotation, 8 bits for the angle's 256ths of a half turn and then the
// axis as NetQuat_WriteAxis writes it.
class NetDefUnitQuat2OneToAll_c : public NetDefBits_c<25>
{
public:
    NetDefUnitQuat2OneToAll_c() : NetDefBits_c<25>(1) {}
    std::string FormatValue(int32_t html, const NetFieldValue* value) override; // 0x8235D7C8
};

// "NetAxisFloatMagnitudeVector3_c - {x, y, z}, {<inner>}"
std::string NetAxisFloatMagnitudeVector3_ToString(const float* v, const std::string& inner);
// The 22 bits of a packed vector field's value.
uint32_t NetAxisFloatMagnitudeVector3_Bits(const NetFieldValue* value);

// 88 bytes on the Xbox: a vector packed in 22 bits, which Unpack reads.
template <void (*Unpack)(uint32_t packed, float* out)>
class NetAxisFloatMagnitudeVector3_c : public NetDefPackedBitsOneToAll_c<22>
{
public:
    std::string FormatValue(int32_t html, const NetFieldValue* value) override
    {
        float v[3];
        Unpack(NetAxisFloatMagnitudeVector3_Bits(value), v);
        return NetAxisFloatMagnitudeVector3_ToString(v, NetDefPackedBitsOneToAll_c<22>::FormatValue(html, value));
    }
};
using NetDefVec3Mag7 = NetAxisFloatMagnitudeVector3_c<NetVec3Mag7_Unpack>; // vtable 0x82116824
using NetDefVec3Mag6 = NetAxisFloatMagnitudeVector3_c<NetVec3Mag6_Unpack>; // vtable 0x82116880

// vtable 0x82116B40, 88 bytes on the Xbox: a bool field, sent as one bit, false to start.
class NetDefBool_c : public NetFieldDesc
{
public:
    explicit NetDefBool_c(int32_t ownerKind = 1); // 0x82361CD0 with 1; others inline it
    ~NetDefBool_c() override; // 0x82361C78 deletes
    void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) override; // 0x8269AC40
    void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) override;       // 0x8269AC58
    std::string FormatValue(int32_t unk, const NetFieldValue* value) override;                           // 0x8269ACA0
};

// vtable 0x82116B70, 96 bytes on the Xbox: a byte field from minByte to maxByte, sent less minByte in minWord bits.
class NetDefU8_c : public NetFieldDesc
{
public:
    NetDefU8_c(); // 0x82361D78, the whole byte range in 8 bits
    ~NetDefU8_c() override; // 0x82361D20 deletes
    void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) override; // 0x8269AB00
    void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) override;       // 0x8269AB20
    std::string FormatValue(int32_t unk, const NetFieldValue* value) override;                           // 0x8269ABA8
};

// vtable 0x82116B60, 104 bytes on the Xbox: a word field from minWord to maxWord. With minByte set it's sent in as
// few bits as it needs, else less minWord in bitCount bits.
class NetDefU32_c : public NetFieldDesc
{
public:
    explicit NetDefU32_c(int32_t ownerKind = 1); // 0x82361FC0 with 1, the whole range in 32 bits; others inline it
    ~NetDefU32_c() override; // 0x823615B8 deletes
    void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) override; // 0x8269A8D8
    void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) override;       // 0x8269A978
    std::string FormatValue(int32_t unk, const NetFieldValue* value) override;                           // 0x8269AA68

    uint32_t bitCount = 32; // 0x64, the bits while minByte is 0
};

// vtable 0x82116B50, 104 bytes on the Xbox: NetDefU32_c's signed twin, its variable size sign-extended.
class NetDefS32_c : public NetFieldDesc
{
public:
    NetDefS32_c(); // inline on the Xbox, the whole range in 32 bits
    ~NetDefS32_c() override; // 0x82361C20 deletes
    void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) override; // 0x8269AD38
    void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) override;       // 0x8269ADF8
    std::string FormatValue(int32_t unk, const NetFieldValue* value) override;                           // 0x8269AF10

    uint32_t bitCount = 32; // 0x64
};

// vtable 0x82116B90, 88 bytes on the Xbox: a counted object field, sent as its type then itself, none to start.
class NetDefVariable_c : public NetFieldDesc
{
public:
    NetDefVariable_c(); // 0x82361B48
    ~NetDefVariable_c() override; // 0x82361AF0 deletes
    void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) override; // 0x8269AFA8
    void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) override;       // 0x8269B010
    std::string FormatValue(int32_t html, const NetFieldValue* value) override;                          // 0x8269B138
};

// vtable 0x82116C2C, 88 bytes on the Xbox: a net object's key, packed in four bytes as NetObjID_FromPacked reads it.
class NetDefNetObjID_c : public NetDefBits_c<32>
{
public:
    NetDefNetObjID_c() : NetDefBits_c<32>(1) {} // 0x82361668
    void WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value) override; // 0x823616C0
    void ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value) override;       // 0x82361738
    std::string FormatValue(int32_t html, const NetFieldValue* value) override;                          // 0x82361800
};

// Inlined in the descriptions' AddFields: the value's byte, its first in the word.
void SetValueByte(NetFieldValue* value, uint8_t byte);

// The least bits that hold the value, as the descriptions' AddFields count them for minWord.
inline uint32_t NetDefBitCount(uint32_t value)
{
    uint32_t bits = 0;
    do
    {
        value >>= 1;
        ++bits;
    } while (value);
    return bits;
}

// Inlined in the descriptions' AddFields: a field's default and the range it's sent in.
void NetDef_SetRange(NetDefU8_c* desc, uint8_t value, uint8_t least, uint8_t most);
void NetDef_SetRange(NetDefU32_c* desc, uint32_t value, uint32_t least, uint32_t most);
void NetDef_SetRange(NetDefS32_c* desc, int32_t value, int32_t least, int32_t most);
// Likewise: no net object to start.
void NetDef_SetNoKey(NetDefNetObjID_c* desc);

// Adds the description to the end of the parent's chain of siblings, sent together. When either has a fixed
// period, the whole chain takes the lesser.
void NetDef_ChainTo(NetFieldDesc* desc, NetFieldDesc* parent); // 0x8267B198

// vtable 0x8211657C, 52 bytes on the Xbox: a net object class's descriptions, of scope kind 1. Without fields of its
// own it's the Stats party's "Global".
struct LiveNetFieldDescs : NetFieldBlockDesc
{
    LiveNetFieldDescs() { scopeKind = 1; } // 0x82362900
    ~LiveNetFieldDescs() override; // 0x8235A220 deletes
    void AddFields() override {}         // 0x824E3AD0
};

// vtable 0x82116D8C, 764 bytes on the Xbox: the Stats party's "Player" fields, made into PlayerNetFields.
struct PlayerNetFieldDescs : LiveNetFieldDescs
{
    PlayerNetFieldDescs(); // 0x82361468
    ~PlayerNetFieldDescs() override; // 0x82360C48; 0x82360D18 deletes
    void AddFields() override;             // 0x82692D68

    NetDefBits_c<64> xuid{1};       // 0x34, "XUID"
    NetDefBits_c<128> gamerTag{1};  // 0x8C, "Gamer Tag"
    NetDefU8_c userIndex;           // 0xE4, "User index", 0 to 4
    NetDefBool_c hasHeadset;        // 0x144, "Has headset"
    NetDefBool_c usesPrivateSlot;   // 0x19C, "Private Slot"
    NetDefBool_c isAi;              // 0x1F4, "Is AI"
    NetDefBool_c hasValidGamercard; // 0x24C, "Has Valid Gamercard"
    NetDefBool_c isGuest;           // 0x2A4, "Is Guest"
};

// vtable 0x82116AE8, 228 bytes on the Xbox: the base party's machine fields, "Migration state" (3, 1 and 1 bits)
// and "Migration new session" (a flag, an XnKid and an XnKey).
struct MachineNetFieldDescs : NetFieldBlockDesc
{
    MachineNetFieldDescs(); // 0x823606B0
    ~MachineNetFieldDescs() override;
    void AddFields() override; // 0x8235FD18

    NetDefPackedBitsOneToAll_c<3, 1, 1> migrationState;         // 0x34
    NetDefPackedBitsOneToAll_c<1, 64, 128> migrationNewSession; // 0x8C
};
