#include "game/net_block_list.h"

#include <bit>
#include <sstream>

#include "core/bit_stream.h"
#include "core/memory.h"
#include "game/huffman.h"
#include "game/network_enum.h"

// 0x82CF2418, the static initialiser that sets it: the bits a NetEnum value takes, enough for 6.
const int32_t kBlockNetEnumBits = std::bit_width(6u); // 0x82E292CC

namespace
{
constexpr int32_t kColourBits = 4;
constexpr int32_t kCountBits = 8;
constexpr int32_t kSmallBits = 5; // an orientation or a coordinate
constexpr uint32_t kColours = 16;

uint32_t BitPosition(const BitStream* stream)
{
    return 8 * stream->byteOffset + stream->bitOffset;
}
} // namespace

void* VehicleBlockList::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void VehicleBlockList::operator delete(void* block)
{
    if (block)
        Mem_Free(block);
}

VehicleBlockList::VehicleBlockList()
{
    referenceCount = 1;
}

// 0x825F51A0. The blocks' keys are marked dead before they're freed.
VehicleBlockList::~VehicleBlockList()
{
    for (VehicleBlockListEntry& entry : blocks)
        entry.netObjKey.lifeMarker = 0x21;
}

// 0x825F4780. The commonest colour goes first; each block's y and z count on from the one before, and x from -1.
void VehicleBlockList::Write(void* party, BitStream* stream)
{
    const uint32_t start = BitPosition(stream);
    uint32_t counts[kColours] = {};
    for (const VehicleBlockListEntry& entry : blocks)
        ++counts[entry.colour];
    uint32_t colour = 0;
    uint32_t most = 0;
    for (uint32_t i = 0; i < kColours; ++i)
    {
        if (counts[i] > most)
        {
            most = counts[i];
            colour = i;
        }
    }
    BitStream_WriteBits(stream, colour, kColourBits);
    BitStream_WriteBits(stream, static_cast<uint32_t>(blocks.size()), kCountBits);

    uint32_t y = 1;
    uint32_t z = 0;
    uint32_t x = 0;
    for (const VehicleBlockListEntry& entry : blocks)
    {
        const bool common = entry.colour == colour;
        BitStream_WriteBits(stream, common, 1);
        if (!common)
            BitStream_WriteBits(stream, entry.colour, kColourBits);
        const bool upright = entry.orientation == 0;
        BitStream_WriteBits(stream, upright, 1);
        if (!upright)
            BitStream_WriteBits(stream, entry.orientation, kSmallBits);

        HuffmanTree* const tree = g_networkEnumHuffman;
        const HuffmanNodeBase* const leaf = tree->leaves.at(entry.networkEnumIndex);
        HuffmanTree_WriteCodeBits(tree, leaf, stream, tree->escapeLeaf == leaf);

        const bool sameY = y == entry.y;
        BitStream_WriteBits(stream, sameY, 1);
        if (!sameY)
        {
            const bool nextY = y + 1 == entry.y;
            BitStream_WriteBits(stream, nextY, 1);
            if (!nextY)
                BitStream_WriteBits(stream, entry.y, kSmallBits);
        }
        y = entry.y;
        if (!sameY)
            z = 0;
        const bool sameZ = z == entry.z;
        BitStream_WriteBits(stream, sameZ, 1);
        if (!sameZ)
        {
            const bool nextZ = z + 1 == entry.z;
            BitStream_WriteBits(stream, nextZ, 1);
            if (!nextZ)
                BitStream_WriteBits(stream, entry.z, kSmallBits);
            z = entry.z;
        }
        if (!sameZ || !sameY)
            x = 0xFFFFFFFF;
        const bool nextX = x + 1 == entry.x;
        BitStream_WriteBits(stream, nextX, 1);
        if (!nextX)
            BitStream_WriteBits(stream, entry.x, kSmallBits);
        x = entry.x;

        if (entry.isSpecial)
        {
            const bool none = entry.netEnum == 0;
            BitStream_WriteBits(stream, none, 1);
            if (!none)
                BitStream_WriteBits(stream, entry.netEnum, kBlockNetEnumBits);
        }
        if (entry.hasNetObj)
            NetObjID_WriteBits(&entry.netObjKey, static_cast<MultiplayerSession*>(party), stream);
    }
    bitCount = BitPosition(stream) - start;
}

// 0x825F4C60. The inverse; which blocks send a NetEnum value or a key comes from their network enum.
void VehicleBlockList::Read(void* party, BitStream* stream)
{
    const uint32_t start = BitPosition(stream);
    blocks.clear();
    const uint32_t colour = BitStream_ReadBitsOrZero(stream, kColourBits);
    const uint32_t count = BitStream_ReadBitsOrZero(stream, kCountBits);
    blocks.reserve(count); // 0x825F5248

    uint32_t y = 1;
    uint32_t z = 0;
    uint32_t x = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const uint32_t first = BitPosition(stream);
        VehicleBlockListEntry entry;
        entry.colour = BitStream_ReadBool(stream) ? colour : BitStream_ReadBitsOrZero(stream, kColourBits);
        entry.orientation = BitStream_ReadBool(stream) ? 0 : BitStream_ReadBitsOrZero(stream, kSmallBits);

        HuffmanTree* const tree = g_networkEnumHuffman;
        const uint32_t symbol = static_cast<HuffmanLeaf*>(HuffmanTree_DecodeSymbol(tree, tree->root, stream))->symbol;
        static_cast<void>(tree->leaves.at(symbol));
        entry.networkEnumIndex = symbol;

        const bool sameY = BitStream_ReadBool(stream);
        y = sameY ? y : (BitStream_ReadBool(stream) ? y + 1 : BitStream_ReadBitsOrZero(stream, kSmallBits));
        entry.y = y;
        if (!sameY)
            z = 0;
        const bool sameZ = BitStream_ReadBool(stream);
        if (!sameZ)
            z = BitStream_ReadBool(stream) ? z + 1 : BitStream_ReadBitsOrZero(stream, kSmallBits);
        entry.z = z;
        if (!sameZ || !sameY)
            x = 0xFFFFFFFF;
        x = BitStream_ReadBool(stream) ? x + 1 : BitStream_ReadBitsOrZero(stream, kSmallBits);
        entry.x = x;

        entry.isSpecial = g_networkEnumSpecialBlocks[symbol];
        entry.netEnum = entry.isSpecial && !BitStream_ReadBool(stream) ? BitStream_ReadBitsOrZero(stream, kBlockNetEnumBits) : 0;
        entry.hasNetObj = g_networkEnumHasNetObj[symbol];
        if (entry.hasNetObj)
            NetObjID_ReadBits(&entry.netObjKey, static_cast<MultiplayerSession*>(party), stream);
        entry.bitCount = BitPosition(stream) - first;
        blocks.push_back(entry); // 0x825F54A8
    }
    bitCount = BitPosition(stream) - start;
}

// 0x826BAC58
int32_t VehicleBlockList::GetType()
{
    return 7;
}

// 0x825F43B8. The NetEnum column repeats the index, as on the Xbox; with no blocks there are no bits per block.
std::string VehicleBlockList::FormatText(int32_t html)
{
    std::ostringstream text;
    text << "<table bgcolor='CCCCCC' font='sans-serif' class='textblack' border=1 nowrap=true><tr>"
         << "<td>Name</td>" << "<td>Bits</td>" << "<td>NetEnum</td>" << "<td>Colour</td>" << "<td>Orientation</td>"
         << "<td>x</td>" << "<td>y</td>" << "<td>z</td>" << "<td>Adv</td>" << "</tr>\n";
    for (const VehicleBlockListEntry& entry : blocks)
    {
        const std::string key = entry.hasNetObj ? NetObjID_ToString(&entry.netObjKey, (html & 0xFF) != 0) : "&nbsp;";
        const char* const special = entry.isSpecial ? "Special" : "&nbsp;";
        text << "<tr>" << "<td>" << static_cast<unsigned long>(entry.networkEnumIndex) << "</td><td>"
             << static_cast<unsigned long>(entry.bitCount) << "</td>" << "<td>" << static_cast<unsigned long>(entry.networkEnumIndex)
             << "</td><td>" << static_cast<unsigned long>(entry.colour) << "</td><td>"
             << static_cast<unsigned long>(entry.orientation) << "</td><td>" << static_cast<unsigned long>(entry.x)
             << "</td><td>" << static_cast<unsigned long>(entry.y) << "</td><td>"
             << static_cast<unsigned long>(entry.z) << "</td><td>" << special << key << "</td></tr>\n";
    }
    const auto count = static_cast<uint32_t>(blocks.size());
    text << "<tr><td>Num Bits</td><td colspan=8>" << static_cast<unsigned long>(bitCount) << "</td></tr>"
         << "<tr><td>Num Blocks</td><td colspan=8>" << static_cast<unsigned long>(count) << "</td></tr>"
         << "<tr><td>Bits Per Block</td><td colspan=8>" << static_cast<unsigned long>(count ? bitCount / count : 0)
         << "</td></tr></table>";
    return text.str();
}

// 0x825F4318
void VehicleBlockList::Destroy(int32_t flags)
{
    if (flags & 1)
        delete this;
    else
        this->~VehicleBlockList();
}

// 0x824B70E8
VehicleBlockList* VehicleBlockList_Create()
{
    return new VehicleBlockList;
}
