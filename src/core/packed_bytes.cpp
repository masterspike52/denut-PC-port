#include "core/packed_bytes.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstring>
#include <thread>
#include <utility>

namespace
{
// A step: a byte with both lengths, the rest of the first, the new bytes, the rest of the second, and how far back the
// repeated bytes are (0 for the last distance again). Numbers after that first byte have seven bits in each of theirs.
constexpr uint32_t kLengthBits = 4;
constexpr uint32_t kLongLength = (1u << kLengthBits) - 1; // and more, which follows
constexpr uint32_t kShortestRepeat = 5;                   // what's written about one can take as much as four bytes

constexpr uint32_t kFewestHashBits = 12; // about as many hashes as there are bytes, or most of the tries are wasted
constexpr uint32_t kMostHashBits = 24;
constexpr uint32_t kMostTries = 48;
constexpr uint32_t kNowhere = UINT32_MAX;

constexpr uint32_t kBlocksMagic = 0x314B4C42; // "BLK1"
constexpr uint32_t kBlockBytes = 4u << 20;
constexpr uint32_t kMostThreads = 8;

struct BlocksHeader
{
    uint32_t magic;
    uint32_t blockCount; // whose sizes follow, then the blocks
    uint64_t size;
};

uint64_t EightBytes(const uint8_t* at)
{
    uint64_t bytes;
    std::memcpy(&bytes, at, sizeof(bytes));
    return bytes;
}

uint32_t HashAt(const uint8_t* at, uint32_t hashBits)
{
    constexpr uint64_t kSpread = 0x9E3779B185EBCA87;
    constexpr uint32_t kUnusedBits = 64 - 8 * kShortestRepeat;
    return static_cast<uint32_t>(((EightBytes(at) << kUnusedBits) * kSpread) >> (64 - hashBits));
}

void AddNumber(std::vector<uint8_t>* out, uint32_t number)
{
    for (; number >= 0x80; number >>= 7)
        out->push_back(static_cast<uint8_t>(number | 0x80));
    out->push_back(static_cast<uint8_t>(number));
}

// Finds what's been there before, by the places whose first bytes have the same hash.
class Repeats
{
public:
    explicit Repeats(std::span<const uint8_t> bytes)
        : m_bytes(bytes),
          m_hashBits(std::clamp(static_cast<uint32_t>(std::bit_width(bytes.size())), kFewestHashBits, kMostHashBits)),
          m_last(size_t{1} << m_hashBits, kNowhere), m_before(bytes.size(), kNowhere)
    {
    }

    bool CanStartAt(size_t at) const { return at + sizeof(uint64_t) <= m_bytes.size(); }

    void Add(size_t at)
    {
        if (!CanStartAt(at))
            return;
        uint32_t& last = m_last[HashAt(&m_bytes[at], m_hashBits)];
        m_before[at] = std::exchange(last, static_cast<uint32_t>(at));
    }

    uint32_t LengthOf(size_t at, size_t from) const
    {
        size_t length = 0;
        for (; CanStartAt(at + length); length += sizeof(uint64_t))
        {
            const uint64_t different = EightBytes(&m_bytes[at + length]) ^ EightBytes(&m_bytes[from + length]);
            if (different)
                return static_cast<uint32_t>(length + static_cast<size_t>(std::countr_zero(different)) / 8);
        }
        while (at + length < m_bytes.size() && m_bytes[at + length] == m_bytes[from + length])
            ++length;
        return static_cast<uint32_t>(length);
    }

    // The longest one. A distance that's the last one's again takes less to write, so that's the first to look at.
    uint32_t Find(size_t at, uint32_t lastDistance, uint32_t* distance) const
    {
        uint32_t longest = 0;
        if (lastDistance && lastDistance <= at)
        {
            longest = LengthOf(at, at - lastDistance);
            *distance = lastDistance;
        }
        uint32_t from = m_last[HashAt(&m_bytes[at], m_hashBits)];
        for (uint32_t tries = 0; from != kNowhere && tries < kMostTries; ++tries, from = m_before[from])
        {
            if (at + longest < m_bytes.size() && m_bytes[from + longest] != m_bytes[at + longest])
                continue;
            const uint32_t length = LengthOf(at, from);
            if (length <= longest + (*distance == lastDistance ? 2 : 0))
                continue;
            longest = length;
            *distance = static_cast<uint32_t>(at - from);
        }
        return longest;
    }

private:
    std::span<const uint8_t> m_bytes;
    uint32_t m_hashBits;
    std::vector<uint32_t> m_last;   // by the hash
    std::vector<uint32_t> m_before; // the one with the same hash before each
};

// Reads what PackBytes wrote; nothing past the end is touched, which also ends it.
struct Reader
{
    const uint8_t* at;
    const uint8_t* end;
    bool isGood = true;

    uint32_t Byte()
    {
        isGood &= at < end;
        return isGood ? *at++ : 0;
    }

    uint32_t Number()
    {
        uint32_t number = 0;
        for (uint32_t shift = 0; shift < 32; shift += 7)
        {
            const uint32_t byte = Byte();
            number |= (byte & 0x7F) << shift;
            if (!(byte & 0x80))
                return number;
        }
        isGood = false;
        return 0;
    }

    uint32_t Length(uint32_t start) { return start == kLongLength ? start + Number() : start; }
};

size_t BytesOfBlock(uint64_t size, uint32_t block)
{
    return static_cast<size_t>(std::min<uint64_t>(size - uint64_t{block} * kBlockBytes, kBlockBytes));
}

// Has several threads do each of them, the caller among them.
template <typename Work>
void ForEachBlock(uint32_t count, const Work& work)
{
    std::atomic<uint32_t> next{0};
    const auto take = [&]
    {
        for (uint32_t block; (block = next++) < count;)
            work(block);
    };
    const uint32_t threads = std::min({count, kMostThreads, std::max(std::thread::hardware_concurrency(), 1u)});
    std::vector<std::thread> others;
    for (uint32_t i = 1; i < threads; ++i)
        others.emplace_back(take);
    take();
    for (std::thread& other : others)
        other.join();
}
} // namespace

std::vector<uint8_t> PackBytes(std::span<const uint8_t> bytes)
{
    std::vector<uint8_t> out;
    Repeats repeats(bytes);
    uint32_t lastDistance = 0;
    size_t from = 0; // of the new bytes
    const auto addStep = [&](size_t at, uint32_t length, uint32_t distance)
    {
        const auto news = static_cast<uint32_t>(at - from);
        const uint32_t repeated = length ? length - kShortestRepeat : 0;
        out.push_back(static_cast<uint8_t>(std::min(news, kLongLength) << kLengthBits | std::min(repeated, kLongLength)));
        if (news >= kLongLength)
            AddNumber(&out, news - kLongLength);
        out.insert(out.end(), bytes.begin() + static_cast<ptrdiff_t>(from), bytes.begin() + static_cast<ptrdiff_t>(at));
        if (!length)
            return;
        if (repeated >= kLongLength)
            AddNumber(&out, repeated - kLongLength);
        AddNumber(&out, distance == lastDistance ? 0 : distance);
        lastDistance = distance;
    };
    for (size_t at = 0; at < bytes.size();)
    {
        uint32_t distance = 0;
        const uint32_t length = repeats.CanStartAt(at) ? repeats.Find(at, lastDistance, &distance) : 0;
        if (length < kShortestRepeat)
        {
            repeats.Add(at++);
            continue;
        }
        addStep(at, length, distance);
        for (const size_t end = at + length; at < end; ++at)
            repeats.Add(at);
        from = at;
    }
    if (from < bytes.size())
        addStep(bytes.size(), 0, 0);
    return out;
}

bool UnpackBytes(std::span<const uint8_t> packed, std::span<uint8_t> out)
{
    Reader reader{packed.data(), packed.data() + packed.size()};
    uint8_t* to = out.data();
    uint8_t* const end = to + out.size();
    size_t distance = 0;
    while (to < end)
    {
        const uint32_t step = reader.Byte();
        const uint32_t news = reader.Length(step >> kLengthBits);
        if (!reader.isGood || news > static_cast<size_t>(reader.end - reader.at) || news > static_cast<size_t>(end - to))
            return false;
        std::memcpy(to, reader.at, news);
        to += news;
        reader.at += news;
        if (to == end)
            break;
        const size_t length = size_t{reader.Length(step & kLongLength)} + kShortestRepeat;
        if (const uint32_t next = reader.Number())
            distance = next;
        if (!reader.isGood || !distance || distance > static_cast<size_t>(to - out.data()) ||
            length > static_cast<size_t>(end - to))
            return false;
        // What repeats itself is only there up to here, which is twice as much after each round.
        const uint8_t* const repeated = to - distance;
        for (size_t left = length; left;)
        {
            const size_t bytes = std::min(left, static_cast<size_t>(to - repeated));
            std::memcpy(to, repeated, bytes);
            to += bytes;
            left -= bytes;
        }
    }
    return reader.isGood && reader.at == reader.end;
}

std::vector<uint8_t> PackedBlocks::Pack(std::span<const uint8_t> bytes)
{
    const auto count = static_cast<uint32_t>((bytes.size() + kBlockBytes - 1) / kBlockBytes);
    std::vector<std::vector<uint8_t>> blocks(count);
    ForEachBlock(count, [&](uint32_t block)
                 { blocks[block] = PackBytes(bytes.subspan(size_t{block} * kBlockBytes, BytesOfBlock(bytes.size(), block))); });

    const BlocksHeader header = {kBlocksMagic, count, bytes.size()};
    std::vector<uint32_t> sizes;
    for (const std::vector<uint8_t>& block : blocks)
        sizes.push_back(static_cast<uint32_t>(block.size()));
    std::vector<uint8_t> out(sizeof(header) + count * sizeof(uint32_t));
    std::memcpy(out.data(), &header, sizeof(header));
    if (count)
        std::memcpy(out.data() + sizeof(header), sizes.data(), count * sizeof(uint32_t));
    for (const std::vector<uint8_t>& block : blocks)
        out.insert(out.end(), block.begin(), block.end());
    return out;
}

PackedBlocks::PackedBlocks(std::span<const uint8_t> packed)
{
    BlocksHeader header{};
    if (packed.size() < sizeof(header))
        return;
    std::memcpy(&header, packed.data(), sizeof(header));
    const std::span<const uint8_t> rest = packed.subspan(sizeof(header));
    if (header.magic != kBlocksMagic || header.blockCount > rest.size() / sizeof(uint32_t) ||
        header.blockCount != (header.size + kBlockBytes - 1) / kBlockBytes)
        return;
    std::span<const uint8_t> left = rest.subspan(header.blockCount * sizeof(uint32_t));
    for (uint32_t i = 0; i < header.blockCount; ++i)
    {
        uint32_t size;
        std::memcpy(&size, &rest[i * sizeof(size)], sizeof(size));
        if (size > left.size())
        {
            m_blocks.clear();
            return;
        }
        m_blocks.push_back(left.first(size));
        left = left.subspan(size);
    }
    m_size = header.size;
}

bool PackedBlocks::UnpackBlock(uint32_t block, std::span<uint8_t> out) const
{
    return block < m_blocks.size() && out.size() == m_size &&
           UnpackBytes(m_blocks[block], out.subspan(size_t{block} * kBlockBytes, BytesOfBlock(m_size, block)));
}

bool PackedBlocks::Unpack(std::span<uint8_t> out) const
{
    std::atomic<bool> isGood{out.size() == m_size};
    if (isGood)
        ForEachBlock(BlockCount(), [&](uint32_t block)
                     {
                         if (!UnpackBlock(block, out))
                             isGood = false;
                     });
    return isGood;
}
