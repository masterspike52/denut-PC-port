#include "game/net_defs.h"

#include <iomanip>
#include <sstream>

#include "core/bit_stream.h"
#include "game/entity_math.h"
#include "game/net_message.h"

void* NetFieldDesc::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetFieldDesc::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82361DE0 is the deleting form: the destructor and Mem_Free.
// 0x8267B0B0
NetFieldDesc::~NetFieldDesc()
{
    NetFieldValue_Destroy(&defaultValue);
}

void* NetFieldBlockDesc::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void NetFieldBlockDesc::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x82699C20 is the deleting form: the destructor and Mem_Free.
// 0x82699C78
NetFieldBlockDesc::~NetFieldBlockDesc()
{
    if (fields)
    {
        Mem_Free(fields);
        fields = nullptr;
    }
}

// 0x8267B128
void NetDef_AddToBlock(NetFieldDesc* desc, NetFieldBlockDesc* descs, const std::string& name)
{
    desc->leftOutOfCreate = 0;
    desc->unk54 = 0;
    desc->isAdded = 0;
    desc->name = name;
    NetFieldBlockDesc_AddField(descs, desc);
    desc->isAdded = 1;
}

// 0x82699D00. The array grows by a quarter plus 8.
void NetFieldBlockDesc_AddField(NetFieldBlockDesc* descs, NetFieldDesc* desc)
{
    if (descs->fieldCount >= descs->capacity)
    {
        const uint32_t room = (descs->capacity >> 2) + descs->capacity + 8;
        auto* const grown = static_cast<NetFieldDesc**>(Mem_Alloc(room * static_cast<uint32_t>(sizeof(NetFieldDesc*))));
        uint32_t i = 0;
        for (; i < descs->capacity; ++i)
            grown[i] = descs->fields[i];
        for (; i < room; ++i)
            grown[i] = nullptr;
        if (descs->fields)
            Mem_Free(descs->fields);
        descs->fields = grown;
        descs->capacity = room;
    }
    const uint32_t index = descs->fieldCount++;
    if (index < descs->capacity)
    {
        descs->fields[index] = desc;
        desc->blockDescs = descs;
    }
    desc->index = index;
    desc->scopeKind = descs->scopeKind;
}

// 0x8267B198
void NetDef_ChainTo(NetFieldDesc* desc, NetFieldDesc* parent)
{
    NetFieldDesc* last = parent;
    while (last->next)
        last = last->next;
    const bool fixed = last->hasFixedPeriod || desc->hasFixedPeriod;
    uint32_t period = desc->period;
    if (last->hasFixedPeriod && (!period || period >= last->period))
        period = last->period;
    last->next = desc;
    desc->parent = last;
    if (fixed)
    {
        NetFieldDesc* root = desc;
        while (root->parent)
            root = root->parent;
        for (; root; root = root->next)
        {
            root->period = period;
            root->hasFixedPeriod = 1;
        }
    }
}

void NetDef_SetRange(NetDefU8_c* desc, uint8_t value, uint8_t least, uint8_t most)
{
    SetValueByte(&desc->defaultValue, value);
    desc->minByte = least;
    desc->maxByte = most;
    desc->minWord = NetDefBitCount(static_cast<uint32_t>(most - least));
}

void NetDef_SetRange(NetDefU32_c* desc, uint32_t value, uint32_t least, uint32_t most)
{
    desc->defaultValue.contents = value;
    desc->minByte = 0;
    desc->minWord = least;
    desc->maxWord = most;
    desc->bitCount = NetDefBitCount(most - least);
}

void NetDef_SetRange(NetDefS32_c* desc, int32_t value, int32_t least, int32_t most)
{
    desc->defaultValue.contents = static_cast<uint32_t>(value);
    desc->minByte = 0;
    desc->minWord = static_cast<uint32_t>(least);
    desc->maxWord = static_cast<uint32_t>(most);
    desc->bitCount = NetDefBitCount(static_cast<uint32_t>(most) - static_cast<uint32_t>(least));
}

void NetDef_SetNoKey(NetDefNetObjID_c* desc)
{
    const uint32_t packed = PackedKey(kNoNetObjKey);
    uint8_t bytes[sizeof(packed)];
    std::memcpy(bytes, &packed, sizeof(packed));
    NetFieldValue_SetBytes(&desc->defaultValue, bytes);
}

const uint8_t* NetDefValueBytes(const NetFieldValue* value)
{
    if (value->byteCount > 4)
        return Caff_Pointer(value->contents);
    return reinterpret_cast<const uint8_t*>(&value->contents);
}

void NetDefBits_Write(BitStream* stream, const NetFieldValue* value, uint32_t bits)
{
    const uint8_t* const bytes = NetDefValueBytes(value);
    const uint32_t whole = bits / 8;
    const uint32_t rest = bits % 8;
    const uint32_t count = whole + (rest ? 1 : 0);
    bool zero = true;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (bytes[i])
        {
            zero = false;
            break;
        }
    }
    BitStream_WriteBits(stream, zero, 1);
    if (zero)
        return;
    for (uint32_t i = 0; i < whole; ++i)
    {
        BitStream_WriteBits(stream, bytes[i] == 0, 1);
        if (bytes[i])
            BitStream_WriteBits(stream, bytes[i], 8);
    }
    if (rest == 1)
    {
        BitStream_WriteBits(stream, bytes[whole], 1);
    }
    else if (rest)
    {
        BitStream_WriteBits(stream, bytes[whole] == 0, 1);
        if (bytes[whole])
            BitStream_WriteBits(stream, bytes[whole], static_cast<int32_t>(rest));
    }
}

// The skip reads a byte's 8 bits after a set flag, which marks a zero byte that has none, and reads the last bits
// without their flag, as the Xbox does.
void NetDefBits_Read(BitStream* stream, NetFieldValue* value, uint32_t bits)
{
    const uint32_t whole = bits / 8;
    const uint32_t rest = bits % 8;
    const uint32_t count = whole + (rest ? 1 : 0);
    if (!value)
    {
        for (uint32_t i = 0; i < whole; ++i)
        {
            if (BitStream_ReadBitsOrZero(stream, 1))
                BitStream_ReadBitsOrZero(stream, 8);
        }
        if (rest)
            BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(rest));
        return;
    }
    value->kind = 7;
    value->byteCount = count;
    value->contents = 0;
    if (count > 4)
    {
        void* const array = Mem_Alloc(count);
        std::memset(array, 0, count);
        value->contents = Caff_Address(array);
    }
    uint8_t bytes[64] = {};
    if (!BitStream_ReadBool(stream))
    {
        for (uint32_t i = 0; i < whole; ++i)
            bytes[i] = BitStream_ReadBool(stream) ? 0 : static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, 8));
        if (rest == 1)
            bytes[whole] = static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, 1));
        else if (rest)
            bytes[whole] = BitStream_ReadBool(stream)
                               ? 0
                               : static_cast<uint8_t>(BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(rest)));
    }
    NetFieldValue_SetBytes(value, bytes);
}

std::string NetDefBits_ToString(const NetFieldValue* value, uint32_t bytes)
{
    const uint8_t* const data = NetDefValueBytes(value);
    std::ostringstream text;
    text << "NetDefBits_c<" << static_cast<unsigned long>(bytes) << "> - {0x";
    for (uint32_t i = 0; i < bytes; ++i)
        text << std::setw(2) << std::setfill('0') << std::hex << static_cast<long>(data[i]);
    text << "}";
    return text.str();
}

std::string NetDefPacked_ToString(const char* name, std::initializer_list<uint32_t> parts, const std::string& inner)
{
    std::ostringstream text;
    text << name;
    for (const uint32_t part : parts)
        text << static_cast<unsigned long>(part) << ",";
    text << "> - {" << inner << "}";
    return text.str();
}

// The instances' Xbox functions; each destructor is shared with the packed classes over it.
template NetDefBits_c<5>::~NetDefBits_c();                                                 // 0x8235FDA0
template void NetDefBits_c<5>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235FF80
template void NetDefBits_c<5>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x82360030
template std::string NetDefBits_c<5>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BCDA0
template std::string NetDefPackedBitsOneToAll_c<3, 1, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x8235FDF8
template NetDefBits_c<193>::~NetDefBits_c();                                                 // 0x82360120
template void NetDefBits_c<193>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x82360300
template void NetDefBits_c<193>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x823603D0
template std::string NetDefBits_c<193>::FormatValue(int32_t, const NetFieldValue*);                  // 0x823605C0
template std::string NetDefPackedBitsOneToAll_c<1, 64, 128>::FormatValue(int32_t, const NetFieldValue*); // 0x82360178
template NetDefBits_c<64>::~NetDefBits_c();                                                 // 0x82360D70
template void NetDefBits_c<64>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x82360DC8
template void NetDefBits_c<64>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x82360E88
template std::string NetDefBits_c<64>::FormatValue(int32_t, const NetFieldValue*);                  // 0x82360FF8
template NetDefBits_c<128>::~NetDefBits_c();                                                 // 0x823610E8
template void NetDefBits_c<128>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x82361140
template void NetDefBits_c<128>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x82361200
template std::string NetDefBits_c<128>::FormatValue(int32_t, const NetFieldValue*);                  // 0x82361378
template NetDefBits_c<32>::~NetDefBits_c();                                                 // 0x82361610, NetDefNetObjID_c's too
template void NetDefBits_c<32>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x823618E0
template void NetDefBits_c<32>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x823619A0
template std::string NetDefBits_c<32>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235CF38
template NetDefBits_c<511>::~NetDefBits_c();                                                 // 0x824C1248
template void NetDefBits_c<511>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824C12A0
template void NetDefBits_c<511>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824C1398
template std::string NetDefBits_c<511>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824C15A0
// 0x824C1070
template std::string NetDefPackedBitsOneToAll_c<288, 64, 128, 1, 1, 4, 1, 10, 8, 1, 3, 1, 1>::FormatValue(
    int32_t, const NetFieldValue*);
template NetDefBits_c<7>::~NetDefBits_c();                                                 // 0x824BFAE0
template void NetDefBits_c<7>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BD018
template void NetDefBits_c<7>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BD0C8
template std::string NetDefBits_c<7>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BCDA0
template std::string NetDefPackedBitsOneToAll_c<6, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x824BCE98
template NetDefBits_c<6>::~NetDefBits_c();                                                 // 0x824BB160
template void NetDefBits_c<6>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BCC00
template void NetDefBits_c<6>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BCCB0
template std::string NetDefBits_c<6>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BCDA0
template std::string NetDefPackedBitsOneToAll_c<4, 1, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x824BCA78
template NetDefBits_c<39>::~NetDefBits_c();                                                 // 0x824BFE18
template void NetDefBits_c<39>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BEBD0
template void NetDefBits_c<39>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BECC8
template std::string NetDefBits_c<39>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BEEC8
template std::string NetDefPackedBitsOneToAll_c<1, 6, 16, 16>::FormatValue(int32_t, const NetFieldValue*); // 0x824BEA40
template NetDefBits_c<491>::~NetDefBits_c();                                                 // 0x8235A2B0
template void NetDefBits_c<491>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235C160
template void NetDefBits_c<491>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235C258
template std::string NetDefBits_c<491>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235C460
template NetDefBits_c<17>::~NetDefBits_c();                                                 // 0x824B4C40
template void NetDefBits_c<17>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824B4560
template void NetDefBits_c<17>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824B4630
template std::string NetDefBits_c<17>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235CA08
template std::string NetDefPackedBitsOneToAll_c<1, 16>::FormatValue(int32_t, const NetFieldValue*); // 0x824B43E0
template NetDefBits_c<19>::~NetDefBits_c();                                                 // 0x8235ED80
template void NetDefBits_c<19>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235C738
template void NetDefBits_c<19>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235C830
template std::string NetDefBits_c<19>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235CA08
template std::string NetDefPackedBitsOneToAll_c<1, 1, 1, 16>::FormatValue(int32_t, const NetFieldValue*); // 0x8235C5A8
template NetDefBits_c<30>::~NetDefBits_c();                                                 // 0x8235E700
template void NetDefBits_c<30>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235CC68
template void NetDefBits_c<30>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235CD60
template std::string NetDefBits_c<30>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235CF38
template std::string NetDefPackedBitsOneToAll_c<30>::FormatValue(int32_t, const NetFieldValue*); // 0x8235CAF8
template NetDefBits_c<10>::~NetDefBits_c();                                                 // 0x824BAD60
template void NetDefBits_c<10>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BD3F0
template void NetDefBits_c<10>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BD4D8
template std::string NetDefBits_c<10>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BD688
template std::string NetDefPackedBitsOneToAll_c<2, 8>::FormatValue(int32_t, const NetFieldValue*); // 0x824BD270
template NetDefBits_c<73>::~NetDefBits_c();                                                 // 0x824BFE70
template void NetDefBits_c<73>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BF258
template void NetDefBits_c<73>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BF328
template std::string NetDefBits_c<73>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BDCE0
template std::string NetDefPackedBitsOneToAll_c<16, 16, 16, 24, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x824BF0C0
template NetDefBits_c<48>::~NetDefBits_c();                                                 // 0x824BFEC8
template void NetDefBits_c<48>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235D4A0
template void NetDefBits_c<48>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235D560
template std::string NetDefBits_c<48>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235D6D8
template std::string NetDefPackedBitsOneToAll_c<16, 16, 16>::FormatValue(int32_t, const NetFieldValue*); // 0x824BF510
template std::string NetDefPackedBitsOneToAll_c<5, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x824BF698
// 0x8235D248, inlining the position's
template NetDefPackedBitsOneToAll_c<1, 15, 1, 15, 1, 15>::NetDefPackedBitsOneToAll_c();
// 0x8235D300
template std::string NetDefPackedBitsOneToAll_c<1, 15, 1, 15, 1, 15>::FormatValue(int32_t, const NetFieldValue*);
template NetDefBits_c<25>::~NetDefBits_c();                                                 // 0x8235E938
template void NetDefBits_c<25>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235D960
template void NetDefBits_c<25>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235DA30
template std::string NetDefBits_c<25>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235CF38
template NetDefBits_c<22>::~NetDefBits_c();                                                 // 0x8235E990
template void NetDefBits_c<22>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235DEA8
template void NetDefBits_c<22>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235DFA0
template std::string NetDefBits_c<22>::FormatValue(int32_t, const NetFieldValue*);                  // 0x8235CA08
template std::string NetDefPackedBitsOneToAll_c<22>::FormatValue(int32_t, const NetFieldValue*); // 0x8235DD38
// 0x8235DBF0
template std::string NetAxisFloatMagnitudeVector3_c<NetVec3Mag7_Unpack>::FormatValue(int32_t, const NetFieldValue*);
// 0x8235E178
template std::string NetAxisFloatMagnitudeVector3_c<NetVec3Mag6_Unpack>::FormatValue(int32_t, const NetFieldValue*);
template NetDefBits_c<4>::~NetDefBits_c();                                                 // 0x8235E9E8
template void NetDefBits_c<4>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x8235E450
template void NetDefBits_c<4>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x8235E500
template std::string NetDefBits_c<4>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BCDA0
template std::string NetDefPackedBitsOneToAll_c<1, 1, 1, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x8235E2C0
template NetDefPackedBitsOneToAll_c<1, 16>::NetDefPackedBitsOneToAll_c();                        // 0x824B4388
template NetDefBits_c<78>::~NetDefBits_c();                                                 // 0x824BFB90
template void NetDefBits_c<78>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BD9E8
template void NetDefBits_c<78>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BDAE0
template std::string NetDefBits_c<78>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BDCE0
template NetDefPackedBitsOneToAll_c<1, 3, 16, 16, 16, 24, 1, 1>::NetDefPackedBitsOneToAll_c(); // 0x824BD7B0
// 0x824BD838
template std::string NetDefPackedBitsOneToAll_c<1, 3, 16, 16, 16, 24, 1, 1>::FormatValue(int32_t, const NetFieldValue*);
template NetDefBits_c<35>::~NetDefBits_c();                                                 // 0x824BFBE8
template void NetDefBits_c<35>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BDF50
template void NetDefBits_c<35>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BE048
template std::string NetDefBits_c<35>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BEEC8
template std::string NetDefPackedBitsOneToAll_c<5, 30>::FormatValue(int32_t, const NetFieldValue*); // 0x824BDDD0
template std::string NetDefPackedBitsOneToAll_c<1, 5, 3, 1>::FormatValue(int32_t, const NetFieldValue*);   // 0x824BE248
template std::string NetDefPackedBitsAllToArray_c<1, 5, 3, 1>::FormatValue(int32_t, const NetFieldValue*); // 0x824BE3D8
template NetDefBits_c<9>::~NetDefBits_c();                                                 // 0x824BFC40
template void NetDefBits_c<9>::WriteValue(MultiplayerSession*, BitStream*, const NetFieldValue*); // 0x824BE6F0
template void NetDefBits_c<9>::ReadValue(MultiplayerSession*, BitStream*, NetFieldValue*);       // 0x824BE7B0
template std::string NetDefBits_c<9>::FormatValue(int32_t, const NetFieldValue*);                  // 0x824BD688
template std::string NetDefPackedBitsOneToAll_c<1, 5, 3>::FormatValue(int32_t, const NetFieldValue*); // 0x824BE568
template std::string NetDefPackedBitsOneToAll_c<3, 2, 2>::FormatValue(int32_t, const NetFieldValue*); // 0x824BF838

namespace
{
// A stream over bytes copied out of a value.
BitStream ValueStream(uint8_t* bytes, uint32_t size)
{
    BitStream stream{};
    stream.bytes = bytes;
    stream.size = size;
    stream.buffer = bytes;
    stream.bufferSize = size;
    return stream;
}
} // namespace

// 0x8235EF08
// 0x8235D2D0, the slot, which passes on to it
std::string NetDefQuantisedVector3OneToAll_c::FormatValue(int32_t html, const NetFieldValue* value)
{
    uint8_t bytes[kBytes];
    std::memcpy(bytes, NetDefValueBytes(value), sizeof(bytes));
    BitStream stream = ValueStream(bytes, sizeof(bytes));
    float v[3];
    for (float& axis : v)
    {
        const auto sign = static_cast<int32_t>(BitStream_ReadBitsOrZero(&stream, 1));
        const auto magnitude = static_cast<int32_t>(BitStream_ReadBitsOrZero(&stream, 15));
        axis = static_cast<float>((2 * sign - 1) * magnitude) * 0.03125f;
    }
    std::ostringstream text;
    text << "NetDefQuantisedVector3OneToAll_c - {" << v[0] << ", " << v[1] << ", " << v[2] << "}, {"
         << NetDefPackedBitsOneToAll_c<1, 15, 1, 15, 1, 15>::FormatValue(html, value) << "}";
    return text.str();
}

// 0x8235D7C8
std::string NetDefUnitQuat2OneToAll_c::FormatValue(int32_t html, const NetFieldValue* value)
{
    uint8_t bytes[kBytes];
    std::memcpy(bytes, NetDefValueBytes(value), sizeof(bytes));
    BitStream stream = ValueStream(bytes, sizeof(bytes));
    const double step = static_cast<double>(BitStream_ReadBitsChecked(&stream, 8));
    const double angle = (step + 0.5) * 0.00390625 * 3.141592741012573;
    float axis[4];
    NetQuat_ReadAxis(&stream, axis);
    Vec4 q;
    Quaternion_FromAxisAngle(axis, static_cast<float>(angle), &q);
    std::ostringstream text;
    text << "NetDefUnitQuat2OneToAll_c - {" << q.x << ", " << q.y << ", " << q.z << ", " << q.w << "}, {"
         << NetDefBits_c<25>::FormatValue(html, value) << "}";
    return text.str();
}

std::string NetAxisFloatMagnitudeVector3_ToString(const float* v, const std::string& inner)
{
    std::ostringstream text;
    text << "NetAxisFloatMagnitudeVector3_c - {" << v[0] << ", " << v[1] << ", " << v[2] << "}, {" << inner << "}";
    return text.str();
}

uint32_t NetAxisFloatMagnitudeVector3_Bits(const NetFieldValue* value)
{
    uint8_t bytes[3];
    std::memcpy(bytes, NetDefValueBytes(value), sizeof(bytes));
    BitStream stream = ValueStream(bytes, sizeof(bytes));
    return BitStream_ReadBits(&stream, 22);
}

void SetValueByte(NetFieldValue* value, uint8_t byte)
{
    *reinterpret_cast<uint8_t*>(&value->contents) = byte;
}

// 0x82361CD0
NetDefBool_c::NetDefBool_c(int32_t ownerKind) : NetFieldDesc(ownerKind)
{
    defaultValue.kind = 0;
    SetValueByte(&defaultValue, 0);
}

// 0x82361C78
NetDefBool_c::~NetDefBool_c() = default;

// 0x8269AC40
void NetDefBool_c::WriteValue(MultiplayerSession*, BitStream* stream, const NetFieldValue* value)
{
    BitStream_WriteBits(stream, *NetDefValueBytes(value) != 0, 1);
}

// 0x8269AC58
void NetDefBool_c::ReadValue(MultiplayerSession*, BitStream* stream, NetFieldValue* value)
{
    const bool bit = BitStream_ReadBool(stream);
    if (value)
    {
        value->kind = 0;
        SetValueByte(value, bit ? 1 : 0);
    }
}

// 0x8269ACA0
std::string NetDefBool_c::FormatValue(int32_t, const NetFieldValue* value)
{
    std::ostringstream text;
    text << "NetDefBool_c - {" << (*NetDefValueBytes(value) != 0) << "}";
    return text.str();
}

// 0x82361D78
NetDefU8_c::NetDefU8_c() : NetFieldDesc(1)
{
    minByte = 0;
    maxByte = 0xFF;
    minWord = 8;
    defaultValue.kind = 2;
    SetValueByte(&defaultValue, 0);
}

// 0x82361D20
NetDefU8_c::~NetDefU8_c() = default;

// 0x8269AB00
void NetDefU8_c::WriteValue(MultiplayerSession*, BitStream* stream, const NetFieldValue* value)
{
    BitStream_WriteBits(stream, static_cast<uint8_t>(*NetDefValueBytes(value) - minByte), static_cast<int32_t>(minWord));
}

// 0x8269AB20
void NetDefU8_c::ReadValue(MultiplayerSession*, BitStream* stream, NetFieldValue* value)
{
    const uint32_t bits = BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(minWord));
    if (value)
    {
        value->kind = 2;
        SetValueByte(value, static_cast<uint8_t>(minByte + bits));
    }
}

// 0x8269ABA8
std::string NetDefU8_c::FormatValue(int32_t, const NetFieldValue* value)
{
    std::ostringstream text;
    text << "NetDefU8_c - {" << static_cast<long>(*NetDefValueBytes(value)) << "}";
    return text.str();
}

// 0x82361FC0
NetDefU32_c::NetDefU32_c(int32_t ownerKind) : NetFieldDesc(ownerKind)
{
    minByte = 0;
    minWord = 0;
    maxWord = 0xFFFFFFFF;
    defaultValue.kind = 4;
    defaultValue.contents = 0;
}

// 0x823615B8
NetDefU32_c::~NetDefU32_c() = default;

// 0x8269A8D8
void NetDefU32_c::WriteValue(MultiplayerSession*, BitStream* stream, const NetFieldValue* value)
{
    const uint32_t word = value->contents;
    if (minByte)
    {
        const uint32_t bits = NetDefBitCount(word);
        BitStream_WriteBits(stream, bits - 1, 5);
        BitStream_WriteBits(stream, word, static_cast<int32_t>(bits));
    }
    else
    {
        BitStream_WriteBits(stream, word - minWord, static_cast<int32_t>(bitCount));
    }
}

// 0x8269A978
void NetDefU32_c::ReadValue(MultiplayerSession*, BitStream* stream, NetFieldValue* value)
{
    uint32_t word;
    if (minByte)
    {
        const uint32_t size = BitStream_ReadBitsOrZero(stream, 5);
        word = BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(size + 1));
    }
    else
    {
        word = minWord + BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(bitCount));
    }
    if (value)
    {
        value->kind = 4;
        value->contents = word;
    }
}

// 0x8269AA68
std::string NetDefU32_c::FormatValue(int32_t, const NetFieldValue* value)
{
    std::ostringstream text;
    text << "NetDefU32_c - {" << static_cast<unsigned long>(value->contents) << "}";
    return text.str();
}

NetDefS32_c::NetDefS32_c() : NetFieldDesc(1)
{
    minByte = 0;
    minWord = 0x80000000;
    maxWord = 0x7FFFFFFF;
    defaultValue.kind = 3;
    defaultValue.contents = 0;
}

// 0x82361C20
NetDefS32_c::~NetDefS32_c() = default;

// 0x8269AD38. The size counts the magnitude less one, from the sign bit up.
void NetDefS32_c::WriteValue(MultiplayerSession*, BitStream* stream, const NetFieldValue* value)
{
    const uint32_t word = value->contents;
    if (!minByte)
    {
        BitStream_WriteBits(stream, word - minWord, static_cast<int32_t>(bitCount));
        return;
    }
    const auto number = static_cast<int32_t>(word);
    uint32_t magnitude;
    if (word == 0x80000000)
        magnitude = 0x80000000;
    else
        magnitude = number >= 0 ? word + 1 : 0u - word;
    uint32_t bits = 1;
    for (uint32_t rest = magnitude - 1; rest; rest >>= 1)
        ++bits;
    BitStream_WriteBits(stream, bits - 1, 5);
    BitStream_WriteBits(stream, word, static_cast<int32_t>(bits));
}

// 0x8269ADF8
void NetDefS32_c::ReadValue(MultiplayerSession*, BitStream* stream, NetFieldValue* value)
{
    uint32_t word;
    if (minByte)
    {
        const uint32_t bits = BitStream_ReadBitsOrZero(stream, 5) + 1;
        word = BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(bits));
        if (bits < 32 && (word & (1u << (bits - 1))))
            word |= 0xFFFFFFFFu << bits;
    }
    else
    {
        word = minWord + BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(bitCount));
    }
    if (value)
    {
        value->kind = 3;
        value->contents = word;
    }
}

// 0x8269AF10
std::string NetDefS32_c::FormatValue(int32_t, const NetFieldValue* value)
{
    std::ostringstream text;
    text << "NetDefS32_c - {" << static_cast<long>(static_cast<int32_t>(value->contents)) << "}";
    return text.str();
}

// 0x82361B48. The Xbox drops the empty object twice.
NetDefVariable_c::NetDefVariable_c() : NetFieldDesc(1)
{
    defaultValue.kind = 8;
    RefPtr_AssignRaw(&defaultValue.contents, nullptr);
}

// 0x82361AF0
NetDefVariable_c::~NetDefVariable_c() = default;

// 0x8269AFA8
void NetDefVariable_c::WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value)
{
    auto* const object = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(value->contents));
    BitStream_WriteBits(stream, static_cast<uint32_t>(object->GetType()), static_cast<int32_t>(g_currentNetworkSettings->countedTypeBits));
    object->Write(party, stream);
}

// 0x8269B010. Without a value the Xbox frees the object without its destructor; this deletes it.
void NetDefVariable_c::ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value)
{
    const auto type = static_cast<int32_t>(BitStream_ReadBitsOrZero(stream, static_cast<int32_t>(g_currentNetworkSettings->countedTypeBits)));
    NetFieldCounted* const object = g_currentNetworkSettings->MakeCountedValue(type);
    object->Read(party, stream);
    if (!value)
    {
        object->Destroy(1);
        return;
    }
    value->kind = 8;
    auto* const old = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(value->contents));
    if (old && --old->referenceCount == 0)
        old->Destroy(1);
    value->contents = 0;
    RefPtr_AssignRaw(&value->contents, object);
    if (--object->referenceCount == 0)
        object->Destroy(1);
}

// 0x8269B138
std::string NetDefVariable_c::FormatValue(int32_t html, const NetFieldValue* value)
{
    auto* const object = reinterpret_cast<NetFieldCounted*>(Caff_Pointer(value->contents));
    std::ostringstream text;
    text << "NetDefVariable_c - {" << object->FormatText(html) << "}";
    return text.str();
}

namespace
{
NetObjKey ValueKey(const NetFieldValue* value)
{
    uint32_t packed;
    std::memcpy(&packed, NetDefValueBytes(value), sizeof(packed));
    NetObjKey key = kNoNetObjKey;
    NetObjID_FromPacked(&key, packed);
    return key;
}
} // namespace

// 0x823616C0
void NetDefNetObjID_c::WriteValue(MultiplayerSession* party, BitStream* stream, const NetFieldValue* value)
{
    const NetObjKey key = ValueKey(value);
    NetObjID_WriteBits(&key, party, stream);
}

// 0x82361738
void NetDefNetObjID_c::ReadValue(MultiplayerSession* party, BitStream* stream, NetFieldValue* value)
{
    NetObjKey key = kNoNetObjKey;
    NetObjID_ReadBits(&key, party, stream);
    const uint32_t packed = PackedKey(key);
    if (value)
    {
        value->contents = 0;
        value->kind = 7;
        value->byteCount = 4;
        uint8_t bytes[sizeof(packed)];
        std::memcpy(bytes, &packed, sizeof(packed));
        NetFieldValue_SetBytes(value, bytes);
    }
}

// 0x82361800
std::string NetDefNetObjID_c::FormatValue(int32_t html, const NetFieldValue* value)
{
    const NetObjKey key = ValueKey(value);
    return "NetDefNetObjID_c - " + NetObjID_ToString(&key, html != 0);
}

// 0x8235A220
LiveNetFieldDescs::~LiveNetFieldDescs() = default;

// 0x82361468
PlayerNetFieldDescs::PlayerNetFieldDescs() = default;

// 0x82360C48
// 0x82360D18, the deleting destructor
PlayerNetFieldDescs::~PlayerNetFieldDescs() = default;

// 0x82692D68
void PlayerNetFieldDescs::AddFields()
{
    NetDef_AddToBlock(&xuid, this, "XUID");
    NetDef_AddToBlock(&gamerTag, this, "Gamer Tag");
    SetValueByte(&userIndex.defaultValue, 0);
    userIndex.minByte = 0;
    userIndex.maxByte = 4;
    userIndex.minWord = NetDefBitCount(4);
    NetDef_AddToBlock(&userIndex, this, "User index");
    SetValueByte(&hasHeadset.defaultValue, 0);
    NetDef_AddToBlock(&hasHeadset, this, "Has headset");
    SetValueByte(&usesPrivateSlot.defaultValue, 0);
    NetDef_AddToBlock(&usesPrivateSlot, this, "Private Slot");
    SetValueByte(&isAi.defaultValue, 0);
    NetDef_AddToBlock(&isAi, this, "Is AI");
    SetValueByte(&hasValidGamercard.defaultValue, 0);
    NetDef_AddToBlock(&hasValidGamercard, this, "Has Valid Gamercard");
    SetValueByte(&isGuest.defaultValue, 0);
    NetDef_AddToBlock(&isGuest, this, "Is Guest");
}

// 0x823606B0
MachineNetFieldDescs::MachineNetFieldDescs() = default;

// 0x8235FC00
// 0x8235FCC0, the deleting destructor
MachineNetFieldDescs::~MachineNetFieldDescs() = default;

// 0x8235FD18
void MachineNetFieldDescs::AddFields()
{
    NetDef_AddToBlock(&migrationState, this, "Migration state");
    NetDef_AddToBlock(&migrationNewSession, this, "Migration new session");
}
