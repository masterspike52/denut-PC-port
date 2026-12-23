#include "install/lzx.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>

namespace install
{
namespace
{
constexpr uint32_t kLiterals = 256;
constexpr uint32_t kMaxSlots = 50;
constexpr uint32_t kMainSymbols = kLiterals + 8 * kMaxSlots;
constexpr uint32_t kLengthSymbols = 249;
constexpr uint32_t kPretreeSymbols = 20;
constexpr uint32_t kAlignedSymbols = 8;
constexpr uint32_t kLengthHeaders = 7; // a match header's length of 7 continues in the length tree
constexpr uint32_t kMinMatch = 2;
constexpr uint32_t kMaxCodeBits = 16;
constexpr uint32_t kFastBits = 11;
constexpr uint32_t kMinWindowBits = 15;
constexpr uint32_t kMaxWindowBits = 21;
constexpr uint32_t kMaxTranslatedFrames = 0x8000;

constexpr uint32_t kBlockVerbatim = 1;
constexpr uint32_t kBlockAligned = 2;
constexpr uint32_t kBlockUncompressed = 3;

constexpr uint32_t kSlotCounts[kMaxWindowBits - kMinWindowBits + 1] = {30, 32, 34, 36, 38, 42, 50};

struct SlotTable
{
    std::array<uint32_t, kMaxSlots> base;
    std::array<uint8_t, kMaxSlots> extra;
};

constexpr SlotTable MakeSlots()
{
    SlotTable slots = {};
    uint32_t base = 0;
    for (uint32_t i = 0; i < kMaxSlots; ++i)
    {
        slots.extra[i] = static_cast<uint8_t>(i < 4 ? 0 : std::min(i / 2 - 1, 17u));
        slots.base[i] = base;
        base += 1u << slots.extra[i];
    }
    return slots;
}
constexpr SlotTable kSlots = MakeSlots();

// Little-endian 16-bit words, read from their top bit down. Reads past the end give zeros.
class BitReader
{
public:
    void Start(std::span<const uint8_t> data_, size_t at_)
    {
        data = data_;
        at = at_;
        buffer = 0;
        count = 0;
    }

    uint32_t Peek16()
    {
        while (count < 16)
        {
            uint32_t word = 0;
            if (at + 1 < data.size())
                word = data[at] | data[at + 1] << 8;
            else if (at < data.size())
                word = data[at];
            at += 2;
            buffer = buffer << 16 | word;
            count += 16;
        }
        return static_cast<uint32_t>(buffer >> (count - 16)) & 0xFFFF;
    }

    void Skip(uint32_t bits) { count -= bits; }

    uint32_t Get(uint32_t bits)
    {
        if (!bits)
            return 0;
        const uint32_t value = Peek16() >> (16 - bits);
        Skip(bits);
        return value;
    }

    // Where the bytes of an uncompressed block start: the next word, or the one after it when at a word's start.
    size_t NextWord()
    {
        Peek16();
        return at - (count / 16) * 2 + (count % 16 ? 0 : 2);
    }

    bool Overrun() const { return at - (count / 16) * 2 > data.size() + 1; }

private:
    std::span<const uint8_t> data;
    size_t at = 0;
    uint64_t buffer = 0;
    uint32_t count = 0;
};

template <uint32_t Symbols>
class HuffmanTable
{
public:
    bool Build(const uint8_t* lengths, uint32_t count)
    {
        std::array<uint32_t, kMaxCodeBits + 2> starts = {};
        for (uint32_t i = 0; i < count; ++i)
            ++starts[lengths[i] + 1];
        used = count - starts[1];
        starts[1] = 0;
        for (uint32_t bits = 1; bits <= kMaxCodeBits; ++bits)
            starts[bits + 1] += starts[bits];

        std::array<uint32_t, kMaxCodeBits + 2> next = starts;
        for (uint32_t i = 0; i < count; ++i)
        {
            if (lengths[i])
                sorted[next[lengths[i]]++] = static_cast<uint16_t>(i);
        }

        fast.fill(0);
        uint32_t code = 0; // left-justified in 16 bits
        for (uint32_t bits = 1; bits <= kMaxCodeBits; ++bits)
        {
            const uint32_t step = 1u << (kMaxCodeBits - bits);
            first[bits] = code;
            index[bits] = starts[bits];
            for (uint32_t i = starts[bits]; i < starts[bits + 1]; ++i)
            {
                if (code + step > 1u << kMaxCodeBits)
                    return false;
                if (bits <= kFastBits)
                {
                    const auto entry = static_cast<uint16_t>(sorted[i] << 4 | bits);
                    std::fill_n(fast.begin() + (code >> (kMaxCodeBits - kFastBits)), 1u << (kFastBits - bits), entry);
                }
                code += step;
            }
            limit[bits] = code;
        }
        return !used || code == 1u << kMaxCodeBits;
    }

    bool Decode(BitReader& reader, uint32_t* symbol) const
    {
        const uint32_t code = reader.Peek16();
        if (const uint16_t entry = fast[code >> (kMaxCodeBits - kFastBits)])
        {
            reader.Skip(entry & 15);
            *symbol = entry >> 4;
            return true;
        }
        for (uint32_t bits = kFastBits + 1; bits <= kMaxCodeBits; ++bits)
        {
            if (code < limit[bits])
            {
                reader.Skip(bits);
                *symbol = sorted[index[bits] + ((code - first[bits]) >> (kMaxCodeBits - bits))];
                return true;
            }
        }
        return false;
    }

private:
    std::array<uint16_t, 1 << kFastBits> fast;
    std::array<uint16_t, Symbols> sorted;
    std::array<uint32_t, kMaxCodeBits + 1> first;
    std::array<uint32_t, kMaxCodeBits + 1> limit;
    std::array<uint32_t, kMaxCodeBits + 1> index;
    uint32_t used = 0;
};

class Decoder
{
public:
    Decoder(uint32_t windowBits, uint8_t* out_)
        : out(out_), window(1u << windowBits), slotCount(kSlotCounts[windowBits - kMinWindowBits])
    {
    }

    // One frame: its data, up to the byte `end` of the output.
    bool Frame(std::span<const uint8_t> frame, uint32_t end)
    {
        data = frame;
        copyAt = 0;
        reader.Start(data, 0);
        while (at < end)
        {
            if (!blockLeft && !BeginBlock())
                return false;
            const uint32_t count = std::min(blockLeft, end - at);
            const bool ok = blockType == kBlockUncompressed ? CopyBytes(count) : Symbols(at + count);
            if (!ok)
                return false;
            blockLeft -= count;
        }
        return blockType == kBlockUncompressed || !reader.Overrun();
    }

    uint32_t TranslatedSize() const { return translatedSize; }

private:
    bool BeginBlock()
    {
        if (blockType == kBlockUncompressed)
            reader.Start(data, copyAt);
        if (!started)
        {
            started = true;
            if (reader.Get(1))
            {
                const uint32_t high = reader.Get(16);
                translatedSize = high << 16 | reader.Get(16);
            }
        }

        blockType = reader.Get(3);
        const uint32_t high = reader.Get(16);
        blockLeft = high << 8 | reader.Get(8);
        if (!blockLeft)
            return false;

        if (blockType == kBlockUncompressed)
        {
            copyAt = reader.NextWord();
            if (copyAt + sizeof(recent) > data.size())
                return false;
            std::memcpy(recent, data.data() + copyAt, sizeof(recent)); // little endian, as here
            copyAt += sizeof(recent);
            return true;
        }
        if (blockType != kBlockVerbatim && blockType != kBlockAligned)
            return false;

        if (blockType == kBlockAligned)
        {
            uint8_t lengths[kAlignedSymbols];
            for (uint8_t& length : lengths)
                length = static_cast<uint8_t>(reader.Get(3));
            if (!alignedTree.Build(lengths, kAlignedSymbols))
                return false;
        }
        return Lengths(mainLengths, 0, kLiterals) &&
               Lengths(mainLengths, kLiterals, kLiterals + 8 * slotCount) &&
               mainTree.Build(mainLengths, kLiterals + 8 * slotCount) &&
               Lengths(lengthLengths, 0, kLengthSymbols) && lengthTree.Build(lengthLengths, kLengthSymbols);
    }

    // The code lengths from first to last, stored as differences from the block before's through a tree of their own.
    bool Lengths(uint8_t* lengths, uint32_t from, uint32_t last)
    {
        uint8_t pretreeLengths[kPretreeSymbols];
        for (uint8_t& length : pretreeLengths)
            length = static_cast<uint8_t>(reader.Get(4));
        if (!pretree.Build(pretreeLengths, kPretreeSymbols))
            return false;

        while (from < last)
        {
            uint32_t symbol = 0;
            if (!pretree.Decode(reader, &symbol))
                return false;
            uint32_t run = 1;
            uint32_t value = 0;
            if (symbol == 17)
            {
                run = 4 + reader.Get(4);
            }
            else if (symbol == 18)
            {
                run = 20 + reader.Get(5);
            }
            else
            {
                if (symbol == 19)
                {
                    run = 4 + reader.Get(1);
                    if (!pretree.Decode(reader, &symbol) || symbol > 16)
                        return false;
                }
                value = (lengths[from] + 17 - symbol) % 17;
            }
            run = std::min(run, last - from);
            std::fill_n(lengths + from, run, static_cast<uint8_t>(value));
            from += run;
        }
        return true;
    }

    bool CopyBytes(uint32_t count)
    {
        if (count > data.size() - copyAt)
            return false;
        std::memcpy(out + at, data.data() + copyAt, count);
        copyAt += count;
        at += count;
        return true;
    }

    bool Symbols(uint32_t end)
    {
        while (at < end)
        {
            uint32_t symbol = 0;
            if (!mainTree.Decode(reader, &symbol))
                return false;
            if (symbol < kLiterals)
            {
                out[at++] = static_cast<uint8_t>(symbol);
                continue;
            }

            symbol -= kLiterals;
            uint32_t length = symbol & 7;
            if (length == kLengthHeaders)
            {
                uint32_t more = 0;
                if (!lengthTree.Decode(reader, &more))
                    return false;
                length += more;
            }
            length += kMinMatch;

            uint32_t distance = 0;
            if (!Distance(symbol >> 3, &distance))
                return false;
            if (!distance || distance > at || distance > window || length > end - at)
                return false;
            const uint8_t* source = out + at - distance;
            for (uint32_t i = 0; i < length; ++i) // the two may overlap
                out[at + i] = source[i];
            at += length;
        }
        return true;
    }

    bool Distance(uint32_t slot, uint32_t* distance)
    {
        if (slot < 3) // one of the last three distances, which changes places with the newest
        {
            *distance = recent[slot];
            recent[slot] = recent[0];
            recent[0] = *distance;
            return true;
        }

        uint32_t extra = kSlots.extra[slot];
        uint32_t offset = kSlots.base[slot];
        if (blockType == kBlockAligned && extra >= 3)
        {
            offset += LongBits(extra - 3) << 3;
            uint32_t low = 0;
            if (!alignedTree.Decode(reader, &low))
                return false;
            offset += low;
        }
        else
        {
            offset += LongBits(extra);
        }
        *distance = offset - 2;
        recent[2] = recent[1];
        recent[1] = recent[0];
        recent[0] = *distance;
        return true;
    }

    uint32_t LongBits(uint32_t bits)
    {
        if (bits <= 16)
            return reader.Get(bits);
        const uint32_t high = reader.Get(bits - 16);
        return high << 16 | reader.Get(16);
    }

    uint8_t* out;
    uint32_t window;
    uint32_t slotCount;
    uint32_t at = 0;
    std::span<const uint8_t> data; // the frame's
    size_t copyAt = 0;             // an uncompressed block's place in it
    BitReader reader;
    bool started = false;
    uint32_t translatedSize = 0;
    uint32_t blockType = 0;
    uint32_t blockLeft = 0;
    uint32_t recent[3] = {1, 1, 1};
    uint8_t mainLengths[kMainSymbols] = {};
    uint8_t lengthLengths[kLengthSymbols] = {};
    HuffmanTable<kMainSymbols> mainTree;
    HuffmanTable<kLengthSymbols> lengthTree;
    HuffmanTable<kPretreeSymbols> pretree;
    HuffmanTable<kAlignedSymbols> alignedTree;
};

// Undoes the packer's change of x86 call targets, which it makes in any data that has the byte 0xE8.
void TranslateCalls(uint8_t* data, uint32_t start, uint32_t count, uint32_t translatedSize)
{
    if (count <= 10)
        return;
    for (uint32_t i = 0; i < count - 10; ++i)
    {
        if (data[start + i] != 0xE8)
            continue;
        uint32_t target = 0;
        std::memcpy(&target, data + start + i + 1, sizeof(target));
        const uint32_t position = start + i;
        if (target < translatedSize)
            target -= position;
        else if (0u - target <= position)
            target += translatedSize;
        std::memcpy(data + start + i + 1, &target, sizeof(target));
        i += 4;
    }
}
} // namespace

bool LzxUnpack(std::span<const uint8_t> data, uint32_t windowBits, uint32_t size, std::vector<uint8_t>& out)
{
    if (windowBits < kMinWindowBits || windowBits > kMaxWindowBits)
        return false;
    const size_t base = out.size();
    out.resize(base + size);
    const auto decoder = std::make_unique<Decoder>(windowBits, out.data() + base);

    for (uint32_t done = 0; done < size;)
    {
        if (data.size() < 2)
            return false;
        const uint32_t packed = static_cast<uint32_t>(data[0]) << 8 | data[1];
        data = data.subspan(2);
        if (!packed || packed > data.size())
            return false;
        done += std::min(kLzxFrameBytes, size - done);
        if (!decoder->Frame(data.first(packed), done))
            return false;
        data = data.subspan(packed);
    }

    // Matches refer to the bytes before this, so it waits until every frame is unpacked.
    if (const uint32_t translated = decoder->TranslatedSize())
    {
        const uint32_t frames = std::min((size + kLzxFrameBytes - 1) / kLzxFrameBytes, kMaxTranslatedFrames);
        for (uint32_t frame = 0; frame < frames; ++frame)
        {
            const uint32_t start = frame * kLzxFrameBytes;
            TranslateCalls(out.data() + base, start, std::min(kLzxFrameBytes, size - start), translated);
        }
    }
    return true;
}
} // namespace install
