#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include "core/zlib.h"

// zlib streams (RFC 1950 and 1951), for the replay recordings. The game always has all input and enough output, so each
// stream is done in one call, and nothing is allocated through the stream's own functions.
namespace
{
constexpr int32_t kOk = 0;
constexpr int32_t kStreamEnd = 1;
constexpr int32_t kStreamError = -2;
constexpr int32_t kDataError = -3;
constexpr int32_t kBufferError = -5;

constexpr int kMaxBits = 15;
constexpr int kLengthCodes = 286; // the literals, the end of the block and the lengths
constexpr int kDistanceCodes = 30;
constexpr int kEndOfBlock = 256;
constexpr int kMinMatch = 3;
constexpr int kMaxMatch = 258;
constexpr uint32_t kWindowSize = 0x8000;
constexpr uint32_t kMaxStored = 0xFFFF;

constexpr uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                      31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistanceBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                        193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                        6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr uint8_t kCodeLengthOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

uint32_t Adler32(const uint8_t* data, size_t size)
{
    constexpr uint32_t kModulus = 65521;
    constexpr size_t kRun = 5552; // the most bytes before b can overflow
    uint32_t a = 1;
    uint32_t b = 0;
    while (size)
    {
        const size_t run = std::min(size, kRun);
        for (size_t i = 0; i < run; ++i)
        {
            a += data[i];
            b += a;
        }
        a %= kModulus;
        b %= kModulus;
        data += run;
        size -= run;
    }
    return (b << 16) | a;
}

// --- Inflate

class BitReader
{
public:
    explicit BitReader(std::span<const uint8_t> data_) : data(data_) {}

    uint32_t Take(int count) // past the end it gives zeros and sets failed
    {
        while (held < count)
        {
            if (at < data.size())
                bits |= uint64_t{data[at++]} << held;
            else
                failed = true;
            held += 8;
        }
        const auto value = static_cast<uint32_t>(bits & ((uint64_t{1} << count) - 1));
        bits >>= count;
        held -= count;
        return value;
    }

    void ToByte()
    {
        const int drop = held & 7;
        bits >>= drop;
        held -= drop;
    }

    size_t Position() const { return at - static_cast<size_t>(held / 8); } // on a byte boundary
    void Skip(size_t bytes) // likewise
    {
        at = Position() + bytes;
        bits = 0;
        held = 0;
    }

    bool failed = false;

private:
    std::span<const uint8_t> data;
    size_t at = 0;
    uint64_t bits = 0;
    int held = 0;
};

class Decoder
{
public:
    bool Build(const uint8_t* lengths, int count) // false when the lengths ask for more codes than there are
    {
        counts = {};
        for (int i = 0; i < count; ++i)
            ++counts[lengths[i]];
        counts[0] = 0;
        int left = 1;
        std::array<uint16_t, kMaxBits + 2> offsets = {};
        for (int length = 1; length <= kMaxBits; ++length)
        {
            left = 2 * left - counts[length];
            if (left < 0)
                return false;
            offsets[length + 1] = static_cast<uint16_t>(offsets[length] + counts[length]);
        }
        for (int i = 0; i < count; ++i)
        {
            if (lengths[i])
                symbols[offsets[lengths[i]]++] = static_cast<uint16_t>(i);
        }
        return true;
    }

    int Next(BitReader* in) const // -1 for a code that isn't one
    {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int length = 1; length <= kMaxBits; ++length)
        {
            code |= static_cast<int>(in->Take(1));
            const int count = counts[length];
            if (code - first < count)
                return symbols[index + code - first];
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1;
    }

private:
    std::array<uint16_t, kMaxBits + 1> counts = {};
    std::array<uint16_t, 288> symbols = {};
};

struct Output
{
    uint8_t* data;
    uint32_t size;
    uint32_t used;
};

int32_t InflateCodes(BitReader* in, Output* out, const Decoder& lengths, const Decoder& distances)
{
    for (;;)
    {
        const int symbol = lengths.Next(in);
        if (symbol < 0 || symbol >= kLengthCodes || in->failed)
            return kDataError;
        if (symbol == kEndOfBlock)
            return kOk;
        if (symbol < kEndOfBlock)
        {
            if (out->used == out->size)
                return kBufferError;
            out->data[out->used++] = static_cast<uint8_t>(symbol);
            continue;
        }
        const int lengthCode = symbol - kEndOfBlock - 1;
        const uint32_t length = kLengthBase[lengthCode] + in->Take(kLengthExtra[lengthCode]);
        const int distanceCode = distances.Next(in);
        if (distanceCode < 0 || distanceCode >= kDistanceCodes)
            return kDataError;
        const uint32_t distance = kDistanceBase[distanceCode] + in->Take(kDistanceExtra[distanceCode]);
        if (in->failed || distance > out->used)
            return kDataError;
        if (length > out->size - out->used)
            return kBufferError;
        for (uint32_t i = 0; i < length; ++i, ++out->used) // byte by byte, as the two may overlap
            out->data[out->used] = out->data[out->used - distance];
    }
}

int32_t InflateStored(std::span<const uint8_t> data, BitReader* in, Output* out)
{
    in->ToByte();
    const uint32_t size = in->Take(16);
    const uint32_t check = in->Take(16);
    if (in->failed || size != (~check & 0xFFFF))
        return kDataError;
    const size_t at = in->Position();
    if (size > data.size() - at)
        return kDataError;
    if (size > out->size - out->used)
        return kBufferError;
    std::memcpy(out->data + out->used, data.data() + at, size);
    out->used += size;
    in->Skip(size);
    return kOk;
}

int32_t InflateDynamic(BitReader* in, Output* out)
{
    const int lengthCount = static_cast<int>(in->Take(5)) + 257;
    const int distanceCount = static_cast<int>(in->Take(5)) + 1;
    const int codeLengthCount = static_cast<int>(in->Take(4)) + 4;
    if (lengthCount > kLengthCodes || distanceCount > kDistanceCodes)
        return kDataError;

    std::array<uint8_t, 320> lengths = {};
    for (int i = 0; i < codeLengthCount; ++i)
        lengths[kCodeLengthOrder[i]] = static_cast<uint8_t>(in->Take(3));
    Decoder codeLengths;
    if (!codeLengths.Build(lengths.data(), 19))
        return kDataError;

    lengths = {};
    int filled = 0;
    while (filled < lengthCount + distanceCount)
    {
        const int symbol = codeLengths.Next(in);
        if (symbol < 0 || in->failed)
            return kDataError;
        if (symbol < 16)
        {
            lengths[filled++] = static_cast<uint8_t>(symbol);
            continue;
        }
        if (symbol == 16 && !filled)
            return kDataError;
        const uint8_t value = symbol == 16 ? lengths[filled - 1] : uint8_t{0};
        const int repeat = static_cast<int>(symbol == 16   ? 3 + in->Take(2)
                                            : symbol == 17 ? 3 + in->Take(3)
                                                           : 11 + in->Take(7));
        if (repeat > lengthCount + distanceCount - filled)
            return kDataError;
        std::fill_n(lengths.begin() + filled, repeat, value);
        filled += repeat;
    }

    Decoder lengthCodes;
    Decoder distanceCodes;
    if (!lengthCodes.Build(lengths.data(), lengthCount) || !distanceCodes.Build(lengths.data() + lengthCount, distanceCount))
        return kDataError;
    return InflateCodes(in, out, lengthCodes, distanceCodes);
}

std::array<uint8_t, 288> FixedLengths()
{
    std::array<uint8_t, 288> lengths;
    std::fill(lengths.begin(), lengths.begin() + 144, uint8_t{8});
    std::fill(lengths.begin() + 144, lengths.begin() + 256, uint8_t{9});
    std::fill(lengths.begin() + 256, lengths.begin() + 280, uint8_t{7});
    std::fill(lengths.begin() + 280, lengths.end(), uint8_t{8});
    return lengths;
}

int32_t InflateFixed(BitReader* in, Output* out)
{
    const std::array<uint8_t, 288> lengths = FixedLengths();
    std::array<uint8_t, kDistanceCodes> distanceLengths;
    distanceLengths.fill(5);
    Decoder lengthCodes;
    Decoder distanceCodes;
    lengthCodes.Build(lengths.data(), static_cast<int>(lengths.size()));
    distanceCodes.Build(distanceLengths.data(), kDistanceCodes);
    return InflateCodes(in, out, lengthCodes, distanceCodes);
}

// --- Deflate

class BitWriter
{
public:
    explicit BitWriter(Output* out_) : out(out_) {}

    void Put(uint32_t value, int count)
    {
        bits |= uint64_t{value} << held;
        held += count;
        while (held >= 8)
        {
            PutByte(static_cast<uint8_t>(bits));
            bits >>= 8;
            held -= 8;
        }
    }

    void ToByte()
    {
        if (held)
            Put(0, 8 - held);
    }

    void PutByte(uint8_t value)
    {
        if (out->used < out->size)
            out->data[out->used++] = value;
        else
            full = true;
    }

    int Held() const { return held; }

    bool full = false;

private:
    Output* out;
    uint64_t bits = 0;
    int held = 0;
};

// The shortest code lengths of at most limit bits for the counts, by package-merge.
void MakeLengths(const uint32_t* counts, int count, int limit, uint8_t* lengths)
{
    struct Item
    {
        uint64_t weight;
        int symbol; // or -1 for a package of the two items at child of the level below
        int child;
    };
    std::fill_n(lengths, count, uint8_t{0});
    std::vector<Item> leaves;
    for (int i = 0; i < count; ++i)
    {
        if (counts[i])
            leaves.push_back({counts[i], i, 0});
    }
    if (leaves.empty())
        return;
    if (leaves.size() == 1)
    {
        lengths[leaves[0].symbol] = 1;
        return;
    }
    const auto lighter = [](const Item& a, const Item& b) { return a.weight < b.weight; };
    std::stable_sort(leaves.begin(), leaves.end(), lighter);

    std::vector<std::vector<Item>> levels(static_cast<size_t>(limit));
    levels[0] = leaves;
    for (size_t level = 1; level < levels.size(); ++level)
    {
        const std::vector<Item>& below = levels[level - 1];
        std::vector<Item> packages;
        for (size_t i = 0; i + 1 < below.size(); i += 2)
            packages.push_back({below[i].weight + below[i + 1].weight, -1, static_cast<int>(i)});
        levels[level].resize(leaves.size() + packages.size());
        std::merge(leaves.begin(), leaves.end(), packages.begin(), packages.end(), levels[level].begin(), lighter);
    }

    // The items taken of a level are its first ones, so the packages among them take the first ones of the level below.
    size_t taken = 2 * (leaves.size() - 1);
    for (size_t level = levels.size(); level-- > 0;)
    {
        size_t takenBelow = 0;
        for (size_t i = 0; i < taken; ++i)
        {
            const Item& item = levels[level][i];
            if (item.symbol >= 0)
                ++lengths[item.symbol];
            else
                takenBelow = static_cast<size_t>(item.child) + 2;
        }
        taken = takenBelow;
    }
}

struct Codes
{
    std::array<uint8_t, 288> lengths = {};
    std::array<uint16_t, 288> codes = {};

    void Assign(int count) // from the lengths
    {
        std::array<uint16_t, kMaxBits + 2> next = {};
        for (int i = 0; i < count; ++i)
        {
            if (lengths[i])
                ++next[lengths[i] + 1];
        }
        for (int length = 1; length <= kMaxBits; ++length)
            next[length + 1] = static_cast<uint16_t>((next[length] << 1) + (next[length + 1] << 1));
        for (int i = 0; i < count; ++i)
        {
            if (!lengths[i])
                continue;
            uint32_t code = next[lengths[i]]++;
            uint32_t reversed = 0;
            for (int bit = 0; bit < lengths[i]; ++bit, code >>= 1)
                reversed = (reversed << 1) | (code & 1);
            codes[i] = static_cast<uint16_t>(reversed);
        }
    }

    void Put(BitWriter* out, int symbol) const { out->Put(codes[symbol], lengths[symbol]); }
};

struct Token
{
    uint16_t length; // 1 for a literal
    uint16_t value;  // the literal or the distance
};

int LengthCodeOf(int length)
{
    return static_cast<int>(std::upper_bound(kLengthBase, kLengthBase + 29, length) - kLengthBase) - 1;
}

int DistanceCodeOf(int distance)
{
    return static_cast<int>(std::upper_bound(kDistanceBase, kDistanceBase + 30, distance) - kDistanceBase) - 1;
}

uint64_t BodyBits(const uint32_t* lengthCounts, const uint32_t* distanceCounts, const uint8_t* lengths,
                  const uint8_t* distanceLengths)
{
    uint64_t bits = 0;
    for (int i = 0; i < kLengthCodes; ++i)
        bits += uint64_t{lengthCounts[i]} * (lengths[i] + (i > kEndOfBlock ? kLengthExtra[i - kEndOfBlock - 1] : 0));
    for (int i = 0; i < kDistanceCodes; ++i)
        bits += uint64_t{distanceCounts[i]} * (distanceLengths[i] + kDistanceExtra[i]);
    return bits;
}

struct CodeLengthRun
{
    uint8_t symbol;
    uint8_t extra;
};

std::vector<CodeLengthRun> RunsOf(const std::vector<uint8_t>& lengths)
{
    std::vector<CodeLengthRun> runs;
    for (size_t i = 0; i < lengths.size();)
    {
        const uint8_t value = lengths[i];
        size_t repeat = 1;
        while (i + repeat < lengths.size() && lengths[i + repeat] == value)
            ++repeat;
        i += repeat;
        if (value)
        {
            runs.push_back({value, 0});
            --repeat;
            for (; repeat >= 3; repeat -= std::min<size_t>(repeat, 6))
                runs.push_back({16, static_cast<uint8_t>(std::min<size_t>(repeat, 6) - 3)});
        }
        else
        {
            for (; repeat >= 11; repeat -= std::min<size_t>(repeat, 138))
                runs.push_back({18, static_cast<uint8_t>(std::min<size_t>(repeat, 138) - 11)});
            if (repeat >= 3)
            {
                runs.push_back({17, static_cast<uint8_t>(repeat - 3)});
                repeat = 0;
            }
        }
        runs.insert(runs.end(), repeat, CodeLengthRun{value, 0});
    }
    return runs;
}

int ExtraBitsOfRun(uint8_t symbol)
{
    return symbol == 16 ? 2 : symbol == 17 ? 3 : symbol == 18 ? 7 : 0;
}

void PutTokens(BitWriter* out, const std::vector<Token>& tokens, const Codes& lengths, const Codes& distances)
{
    for (const Token& token : tokens)
    {
        if (token.length == 1)
        {
            lengths.Put(out, token.value);
            continue;
        }
        const int lengthCode = LengthCodeOf(token.length);
        lengths.Put(out, kEndOfBlock + 1 + lengthCode);
        out->Put(static_cast<uint32_t>(token.length - kLengthBase[lengthCode]), kLengthExtra[lengthCode]);
        const int distanceCode = DistanceCodeOf(token.value);
        distances.Put(out, distanceCode);
        out->Put(static_cast<uint32_t>(token.value - kDistanceBase[distanceCode]), kDistanceExtra[distanceCode]);
    }
    lengths.Put(out, kEndOfBlock);
}

void PutStored(BitWriter* out, std::span<const uint8_t> data, bool last)
{
    do
    {
        const size_t size = std::min<size_t>(data.size(), kMaxStored);
        out->Put(last && size == data.size() ? 1 : 0, 3);
        out->ToByte();
        out->Put(static_cast<uint32_t>(size), 16);
        out->Put(static_cast<uint32_t>(~size & 0xFFFF), 16);
        for (const uint8_t value : data.first(size))
            out->PutByte(value);
        data = data.subspan(size);
    } while (!data.empty());
}

// Writes the block in whichever of the three forms is the shortest; data is what the tokens stand for.
void PutBlock(BitWriter* out, const std::vector<Token>& tokens, std::span<const uint8_t> data, bool last)
{
    std::array<uint32_t, kLengthCodes> lengthCounts = {};
    std::array<uint32_t, kDistanceCodes> distanceCounts = {};
    lengthCounts[kEndOfBlock] = 1;
    for (const Token& token : tokens)
    {
        if (token.length == 1)
        {
            ++lengthCounts[token.value];
            continue;
        }
        ++lengthCounts[static_cast<size_t>(kEndOfBlock + 1 + LengthCodeOf(token.length))];
        ++distanceCounts[static_cast<size_t>(DistanceCodeOf(token.value))];
    }

    Codes lengths;
    Codes distances;
    MakeLengths(lengthCounts.data(), kLengthCodes, kMaxBits, lengths.lengths.data());
    MakeLengths(distanceCounts.data(), kDistanceCodes, kMaxBits, distances.lengths.data());
    int lengthCount = kLengthCodes;
    while (lengthCount > 257 && !lengths.lengths[lengthCount - 1])
        --lengthCount;
    int distanceCount = kDistanceCodes;
    while (distanceCount > 1 && !distances.lengths[distanceCount - 1])
        --distanceCount;
    std::vector<uint8_t> all(lengths.lengths.begin(), lengths.lengths.begin() + lengthCount);
    all.insert(all.end(), distances.lengths.begin(), distances.lengths.begin() + distanceCount);
    const std::vector<CodeLengthRun> runs = RunsOf(all);
    std::array<uint32_t, 19> runCounts = {};
    for (const CodeLengthRun& run : runs)
        ++runCounts[run.symbol];
    Codes codeLengths;
    MakeLengths(runCounts.data(), 19, 7, codeLengths.lengths.data());
    int codeLengthCount = 19;
    while (codeLengthCount > 4 && !codeLengths.lengths[kCodeLengthOrder[codeLengthCount - 1]])
        --codeLengthCount;

    uint64_t dynamicBits = 3 + 14 + 3 * static_cast<uint64_t>(codeLengthCount) +
                           BodyBits(lengthCounts.data(), distanceCounts.data(), lengths.lengths.data(),
                                    distances.lengths.data());
    for (const CodeLengthRun& run : runs)
        dynamicBits += static_cast<uint64_t>(codeLengths.lengths[run.symbol] + ExtraBitsOfRun(run.symbol));
    Codes fixedLengths;
    Codes fixedDistances;
    fixedLengths.lengths = FixedLengths();
    std::fill_n(fixedDistances.lengths.begin(), kDistanceCodes, uint8_t{5});
    const uint64_t fixedBits = 3 + BodyBits(lengthCounts.data(), distanceCounts.data(), fixedLengths.lengths.data(),
                                            fixedDistances.lengths.data());
    const uint64_t storedBits = 8 * uint64_t{data.size()} + 42 * (data.size() / kMaxStored + 1);

    if (storedBits <= std::min(dynamicBits, fixedBits))
    {
        PutStored(out, data, last);
        return;
    }
    out->Put(last ? 1 : 0, 1);
    if (fixedBits <= dynamicBits)
    {
        out->Put(1, 2);
        fixedLengths.Assign(288);
        fixedDistances.Assign(kDistanceCodes);
        PutTokens(out, tokens, fixedLengths, fixedDistances);
        return;
    }
    out->Put(2, 2);
    out->Put(static_cast<uint32_t>(lengthCount - 257), 5);
    out->Put(static_cast<uint32_t>(distanceCount - 1), 5);
    out->Put(static_cast<uint32_t>(codeLengthCount - 4), 4);
    for (int i = 0; i < codeLengthCount; ++i)
        out->Put(codeLengths.lengths[kCodeLengthOrder[i]], 3);
    codeLengths.Assign(19);
    for (const CodeLengthRun& run : runs)
    {
        codeLengths.Put(out, run.symbol);
        out->Put(run.extra, ExtraBitsOfRun(run.symbol));
    }
    lengths.Assign(kLengthCodes);
    distances.Assign(kDistanceCodes);
    PutTokens(out, tokens, lengths, distances);
}

// The matches: chains of the places with the same three bytes, searched as far as zlib's level 6 does.
class Matcher
{
public:
    explicit Matcher(std::span<const uint8_t> data_)
        : data(data_), heads(kHashSize, kNone), previous(kWindowSize, kNone)
    {
    }

    void Insert(uint32_t at)
    {
        if (at + kMinMatch > data.size())
            return;
        uint32_t& head = heads[HashAt(at)];
        previous[at % kWindowSize] = head;
        head = at;
    }

    // Before at is inserted: the longest match there that's longer than least, or length 1.
    Token Find(uint32_t at, int least) const
    {
        Token best = {1, data[at]};
        const auto limit = static_cast<int>(std::min<size_t>(kMaxMatch, data.size() - at));
        if (limit < kMinMatch)
            return best;
        int longest = std::max(least, kMinMatch - 1);
        int chain = least >= kGoodMatch ? kMaxChain / 4 : kMaxChain;
        for (uint32_t from = heads[HashAt(at)]; from != kNone && at - from < kWindowSize && longest < limit && chain;
             from = previous[from % kWindowSize], --chain)
        {
            if (data[from + longest] != data[at + longest])
                continue;
            int length = 0;
            while (length < limit && data[from + length] == data[at + length])
                ++length;
            if (length <= longest)
                continue;
            longest = length;
            best = {static_cast<uint16_t>(length), static_cast<uint16_t>(at - from)};
            if (length >= kNiceMatch)
                break;
        }
        return best;
    }

    static constexpr int kLazyMatch = 16;

private:
    static constexpr uint32_t kNone = ~0u;
    static constexpr size_t kHashSize = 0x8000;
    static constexpr int kGoodMatch = 8;
    static constexpr int kNiceMatch = 128;
    static constexpr int kMaxChain = 128;

    size_t HashAt(uint32_t at) const
    {
        return ((uint32_t{data[at]} << 10) ^ (uint32_t{data[at + 1]} << 5) ^ data[at + 2]) & (kHashSize - 1);
    }

    std::span<const uint8_t> data;
    std::vector<uint32_t> heads;
    std::vector<uint32_t> previous;
};

void DeflateAll(BitWriter* out, std::span<const uint8_t> data)
{
    constexpr size_t kBlockTokens = 16383;
    Matcher matcher(data);
    std::vector<Token> tokens;
    tokens.reserve(kBlockTokens);
    uint32_t blockStart = 0;
    uint32_t at = 0;
    const auto size = static_cast<uint32_t>(data.size());
    Token match = {};
    bool haveMatch = false; // match was already looked up while the literal before it was weighed
    while (at < size)
    {
        if (!haveMatch)
            match = matcher.Find(at, 0);
        haveMatch = false;
        matcher.Insert(at);
        if (match.length > 1 && match.length < Matcher::kLazyMatch && at + 1 < size)
        {
            const Token next = matcher.Find(at + 1, match.length);
            if (next.length > match.length)
            {
                match = {1, data[at]};
                tokens.push_back(match);
                ++at;
                match = next;
                haveMatch = true;
            }
        }
        if (!haveMatch)
        {
            tokens.push_back(match);
            for (uint32_t i = 1; i < match.length; ++i)
                matcher.Insert(at + i);
            at += match.length;
        }
        if (tokens.size() == kBlockTokens && at < size)
        {
            PutBlock(out, tokens, data.subspan(blockStart, at - blockStart), false);
            tokens.clear();
            blockStart = at;
        }
    }
    PutBlock(out, tokens, data.subspan(blockStart), true);
}
} // namespace

// 0x823BC330. The state is only a mark that the stream was set up.
int32_t Zlib_DeflateInit2(ZStream* stream)
{
    if (!stream)
        return kStreamError;
    stream->msg = nullptr;
    stream->state = stream;
    stream->totalIn = 0;
    stream->totalOut = 0;
    stream->adler = 1;
    return kOk;
}

// 0x823BC6B8. The game passes no flush, as its build always finishes the stream.
int32_t Zlib_Deflate(ZStream* stream)
{
    if (!stream || !stream->state)
        return kStreamError;
    if (!stream->nextOut || (!stream->nextIn && stream->availIn))
    {
        stream->msg = "stream error";
        return kStreamError;
    }
    const std::span<const uint8_t> data(stream->nextIn, stream->availIn);
    Output output = {stream->nextOut, stream->availOut, 0};
    BitWriter out(&output);
    out.PutByte(0x78); // deflate with a 32 KB window, at the default level
    out.PutByte(0x9C);
    DeflateAll(&out, data);
    out.ToByte();
    const uint32_t adler = Adler32(data.data(), data.size());
    for (int shift = 24; shift >= 0; shift -= 8)
        out.PutByte(static_cast<uint8_t>(adler >> shift));
    if (out.full)
    {
        stream->msg = "buffer error";
        return kBufferError;
    }
    stream->nextIn += stream->availIn;
    stream->totalIn += stream->availIn;
    stream->availIn = 0;
    stream->nextOut += output.used;
    stream->totalOut += output.used;
    stream->availOut -= output.used;
    stream->adler = adler;
    return kStreamEnd;
}

// 0x823BCA18
int32_t Zlib_DeflateEnd(ZStream* stream)
{
    if (!stream || !stream->state)
        return kStreamError;
    stream->state = nullptr;
    return kOk;
}

// 0x823BF078
int32_t inflateInit2_(ZStream* stream)
{
    return Zlib_DeflateInit2(stream);
}

// 0x823BF180
int32_t inflate(ZStream* stream)
{
    if (!stream || !stream->state || !stream->nextIn)
        return kStreamError;
    const std::span<const uint8_t> data(stream->nextIn, stream->availIn);
    if (data.size() < 2 || (data[0] & 0x0F) != 8 || (data[0] >> 4) > 7 || (data[0] * 256 + data[1]) % 31 || (data[1] & 0x20))
    {
        stream->msg = "incorrect header check";
        return kDataError;
    }
    BitReader in(data);
    in.Skip(2);
    Output output = {stream->nextOut, stream->availOut, 0};
    int32_t result = kOk;
    for (bool last = false; !last && result == kOk;)
    {
        last = in.Take(1) != 0;
        const uint32_t type = in.Take(2);
        if (in.failed || type == 3)
            result = kDataError;
        else if (type == 0)
            result = InflateStored(data, &in, &output);
        else
            result = type == 1 ? InflateFixed(&in, &output) : InflateDynamic(&in, &output);
    }
    if (result == kOk)
    {
        in.ToByte();
        uint32_t adler = 0;
        for (int i = 0; i < 4; ++i)
            adler = (adler << 8) | in.Take(8);
        stream->adler = Adler32(output.data, output.used);
        result = in.failed || adler != stream->adler ? kDataError : kStreamEnd;
    }
    const auto used = static_cast<uint32_t>(std::min(in.Position(), data.size()));
    stream->nextIn += used;
    stream->totalIn += used;
    stream->availIn -= used;
    stream->nextOut += output.used;
    stream->totalOut += output.used;
    stream->availOut -= output.used;
    if (result == kDataError)
        stream->msg = "invalid data";
    return result;
}

// 0x823BEFA8. Ends the stream, whatever its name in the IDB says.
int32_t inflateReset(ZStream* stream)
{
    return Zlib_DeflateEnd(stream);
}
