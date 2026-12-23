/*
 * WMA Pro frame decoder for XMA, changed from FFmpeg 8.0.1's libavcodec/wmaprodec.c (see README.md).
 * Copyright (c) 2007 Baptiste Coudurier, Benjamin Larsson, Ulion
 * Copyright (c) 2008 - 2011 Sascha Sommer, Benjamin Larsson
 * Run-level decoding from libavcodec/wma.c, copyright (c) 2002-2007 The FFmpeg Project
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library (LICENSE.txt); if not, write to the Free
 * Software Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */
#include "wmapro.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iterator>

#include "wmapro_data.h"

namespace wmapro
{
namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr int kBadCode = -1000;

// A Huffman table: each code follows the one before it, so the last start that isn't above the bits is theirs.
struct HuffmanTable
{
    static constexpr int kFastBits = 9;
    int count = 0;
    uint32_t start[272] = {}; // aligned to the top bit
    int16_t symbol[272] = {};
    uint8_t length[272] = {};
    int16_t fast[1 << kFastBits] = {}; // the entry the bits belong to, or -1 when it takes more of them

    void Add(int value, int bits)
    {
        start[count] = count ? start[count - 1] + (1u << (32 - length[count - 1])) : 0;
        symbol[count] = static_cast<int16_t>(value);
        length[count] = static_cast<uint8_t>(bits);
        ++count;
    }
    int Find(uint32_t bits) const
    {
        return static_cast<int>(std::upper_bound(start, start + count, bits) - start) - 1;
    }
    void Finish()
    {
        for (uint32_t i = 0; i < 1u << kFastBits; ++i)
        {
            const uint32_t bits = i << (32 - kFastBits);
            const int entry = Find(bits);
            const bool whole = length[entry] <= kFastBits && bits - start[entry] < 1u << (32 - length[entry]);
            fast[i] = static_cast<int16_t>(whole ? entry : -1);
        }
    }
    int Read(BitReader* bits) const
    {
        const uint32_t next = bits->Peek32();
        int entry = fast[next >> (32 - kFastBits)];
        if (entry < 0)
        {
            entry = Find(next);
            if (next - start[entry] >= 1u << (32 - length[entry])) // past the last code of a table with room left
                return kBadCode;
        }
        bits->pos += length[entry];
        return symbol[entry];
    }
};

// The inverse MDCT's inner half, which is a DCT-IV read backwards, by way of a complex FFT of half the size.
struct Transform
{
    int length = 0;
    float twiddleRe[kFrameSamples / 2];
    float twiddleIm[kFrameSamples / 2];
    float rootRe[kFrameSamples / 4];
    float rootIm[kFrameSamples / 4];
    uint16_t reversed[kFrameSamples / 2];

    void Init(int samples)
    {
        length = samples;
        const int half = samples / 2;
        for (int i = 0; i < half; ++i)
        {
            const double angle = kPi * (8 * i + 1) / (8.0 * samples);
            twiddleRe[i] = static_cast<float>(std::cos(angle));
            twiddleIm[i] = static_cast<float>(-std::sin(angle));
        }
        for (int i = 0; i < half / 2; ++i)
        {
            const double angle = 2.0 * kPi * i / half;
            rootRe[i] = static_cast<float>(std::cos(angle));
            rootIm[i] = static_cast<float>(-std::sin(angle));
        }
        for (int i = 0; i < half; ++i)
        {
            int out = 0;
            for (int bit = 1; bit < half; bit <<= 1)
                out = out << 1 | ((i & bit) ? 1 : 0);
            reversed[i] = static_cast<uint16_t>(out);
        }
    }

    void Run(const float* in, float* out, float scale) const
    {
        float re[kFrameSamples / 2];
        float im[kFrameSamples / 2];
        const int half = length / 2;
        for (int i = 0; i < half; ++i)
        {
            const float a = in[2 * i];
            const float b = in[length - 1 - 2 * i];
            re[reversed[i]] = a * twiddleRe[i] - b * twiddleIm[i];
            im[reversed[i]] = a * twiddleIm[i] + b * twiddleRe[i];
        }
        for (int size = 2; size <= half; size *= 2)
        {
            const int step = half / size;
            for (int k = 0; k < size / 2; ++k)
            {
                const float wr = rootRe[k * step];
                const float wi = rootIm[k * step];
                for (int a = k; a < half; a += size)
                {
                    const int b = a + size / 2;
                    const float yr = re[b] * wr - im[b] * wi;
                    const float yi = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - yr;
                    im[b] = im[a] - yi;
                    re[a] += yr;
                    im[a] += yi;
                }
            }
        }
        for (int i = 0; i < half; ++i)
        {
            const float r = re[i] * twiddleRe[i] - im[i] * twiddleIm[i];
            const float m = re[i] * twiddleIm[i] + im[i] * twiddleRe[i];
            out[length - 1 - 2 * i] = r * scale;
            out[2 * i] = -m * scale;
        }
    }
};

struct Tables
{
    HuffmanTable scale;
    HuffmanTable scaleRunLevel;
    HuffmanTable coefficients[2];
    HuffmanTable vector4;
    HuffmanTable vector2;
    HuffmanTable vector1;
    uint8_t scaleRun[120] = {};
    uint8_t scaleLevel[120] = {};
    uint8_t coefficientRun[2][272] = {};
    uint8_t coefficientLevel[2][272] = {};
    float window[kBlockSizes][kFrameSamples] = {}; // sine windows of 512, 256 and 128 samples
    Transform transform[kBlockSizes];

    template <size_t Count>
    static void Fill(HuffmanTable* table, const uint8_t (&codes)[Count][2], int less)
    {
        for (const auto& code : codes)
            table->Add(code[0] - less, code[1]);
        table->Finish();
    }
    template <size_t Count>
    static void Fill(HuffmanTable* table, const uint8_t (&lengths)[Count], const uint16_t (&symbols)[Count], int less)
    {
        for (size_t i = 0; i < Count; ++i)
            table->Add(symbols[i] - less, lengths[i]);
        table->Finish();
    }
    template <size_t Count>
    static void FillRuns(const uint8_t (&counts)[Count], uint8_t* run, uint8_t* level)
    {
        int symbol = 2;
        for (size_t i = 0; i < Count; ++i)
        {
            for (int j = 0; j < counts[i]; ++j, ++symbol)
            {
                run[symbol] = static_cast<uint8_t>(j);
                level[symbol] = static_cast<uint8_t>(i + 1);
            }
        }
    }

    Tables()
    {
        Fill(&scale, scale_table, 60);
        Fill(&scaleRunLevel, scale_rl_table, 0);
        Fill(&coefficients[0], coef0_lens, coef0_syms, 0);
        Fill(&coefficients[1], coef1_table, 0);
        Fill(&vector4, vec4_lens, vec4_syms, 1);
        Fill(&vector2, vec2_table, 1);
        Fill(&vector1, vec1_table, 0);
        FillRuns(scale_rl_runs, scaleRun, scaleLevel);
        FillRuns(coef0_runs, coefficientRun[0], coefficientLevel[0]);
        FillRuns(coef1_runs, coefficientRun[1], coefficientLevel[1]);
        for (int i = 0; i < kBlockSizes; ++i)
        {
            const int length = kFrameSamples >> i;
            for (int j = 0; j < length; ++j)
                window[i][j] = static_cast<float>(std::sin((j + 0.5) * kPi / (2.0 * length)));
            transform[i].Init(length);
        }
    }
};

const Tables& GetTables()
{
    static const Tables tables;
    return tables;
}

int BitLength(uint32_t value) // the bits it takes to write the value
{
    int count = 0;
    for (; value; value >>= 1)
        ++count;
    return count;
}

int TableIndex(int length)
{
    return length == kFrameSamples ? 0 : length == kFrameSamples / 2 ? 1 : 2;
}

uint32_t ReadLargeValue(BitReader* bits)
{
    int count = 8;
    if (bits->Get(1))
    {
        count += 8;
        if (bits->Get(1))
        {
            count += 8;
            if (bits->Get(1))
                count += 7;
        }
    }
    return bits->Get(count);
}
} // namespace

uint32_t BitReader::Peek32() const
{
    if (pos >= size)
        return 0;
    const uint8_t* const at = data + (pos >> 3);
    uint64_t value = 0;
    for (int i = 0; i < 5; ++i)
        value = value << 8 | at[i];
    uint32_t next = static_cast<uint32_t>(value >> (8 - (pos & 7)));
    const uint32_t left = size - pos;
    if (left < 32)
        next &= ~(0xFFFFFFFFu >> left);
    return next;
}

uint32_t BitReader::Get(int count)
{
    if (count == 0)
        return 0;
    const uint32_t value = Peek32() >> (32 - count);
    pos += static_cast<uint32_t>(count);
    return value;
}

void Decoder::Init(int count, uint32_t sampleRate)
{
    channelCount = std::clamp(count, 1, kMaxChannels);
    // XMA's band layouts are those of four rates.
    const int rate = sampleRate > 44100 ? 48000 : sampleRate > 32000 ? 44100 : sampleRate > 24000 ? 32000 : 24000;
    for (int i = 0; i < kBlockSizes; ++i)
    {
        const int length = kFrameSamples >> i;
        int band = 1;
        bandOffsets[i][0] = 0;
        for (const uint16_t frequency : critical_freq)
        {
            const int offset = (length * 2 * frequency / rate + 2) & ~3;
            if (offset > bandOffsets[i][band - 1])
                bandOffsets[i][band++] = static_cast<int16_t>(offset);
            if (offset >= length)
                break;
        }
        bandOffsets[i][band - 1] = static_cast<int16_t>(length);
        bandCount[i] = band - 1;
    }
    // Which band of another block size a band's scale factor comes from.
    for (int i = 0; i < kBlockSizes; ++i)
    {
        for (int b = 0; b < bandCount[i]; ++b)
        {
            const int offset = ((bandOffsets[i][b] + bandOffsets[i][b + 1] - 1) << i) >> 1;
            for (int x = 0; x < kBlockSizes; ++x)
            {
                int v = 0;
                while (v + 1 < bandCount[x] && bandOffsets[x][v + 1] << x < offset)
                    ++v;
                scaleFactorOffsets[i][x][b] = static_cast<int8_t>(v);
            }
        }
    }
    Reset();
}

void Decoder::Reset()
{
    for (Channel& channel : channels)
    {
        channel = {};
        channel.previousLength = kFrameSamples;
        channel.scaleFactorStep = 1;
        channel.scaleFactors = channel.savedScaleFactors[0];
    }
}

int Decoder::DecodeSubframeLength(int offset)
{
    if (offset == kFrameSamples - kMinSubframeSamples) // only one length is left
        return kMinSubframeSamples;
    if (!bits.Get(1))
        return kFrameSamples;
    return kFrameSamples >> (1 + bits.Get(1));
}

// How each channel's frame is split into subframes; the channel with the fewest samples so far gets the next one.
bool Decoder::DecodeTileHeader()
{
    int samples[kMaxChannels] = {};
    int sharing = channelCount; // the channels that have the fewest samples
    int shortest = 0;
    for (Channel& channel : channels)
        channel.subframeCount = 0;
    const bool fixedLayout = bits.Get(1) != 0;
    do
    {
        bool contains[kMaxChannels] = {};
        for (int c = 0; c < channelCount; ++c)
        {
            if (samples[c] == shortest)
            {
                contains[c] = fixedLayout || sharing == 1 || shortest == kFrameSamples - kMinSubframeSamples ||
                              bits.Get(1) != 0;
            }
        }
        const int length = DecodeSubframeLength(shortest);
        shortest += length;
        for (int c = 0; c < channelCount; ++c)
        {
            Channel& channel = channels[c];
            if (contains[c])
            {
                samples[c] += length;
                if (samples[c] > kFrameSamples)
                    return false;
                channel.subframeLength[channel.subframeCount++] = static_cast<uint16_t>(length);
            }
            else if (samples[c] <= shortest)
            {
                if (samples[c] < shortest)
                {
                    sharing = 0;
                    shortest = samples[c];
                }
                ++sharing;
            }
        }
        if (bits.pos > bits.size) // when no channel takes a subframe, this would go on for ever
            return false;
    } while (shortest < kFrameSamples);
    return true;
}

bool Decoder::DecodeCoefficients(Channel* channel, float* coefficients, int length, bool vectorCounts)
{
    const Tables& tables = GetTables();
    const uint32_t table = bits.Get(1);
    int at = 0;
    int zeros = 0;
    bool runLevel = false;
    while ((vectorCounts || !runLevel) && at + 3 < channel->vectorCoefficients)
    {
        int64_t values[4];
        const int four = tables.vector4.Read(&bits);
        if (four == kBadCode)
            return false;
        if (four >= 0)
        {
            values[0] = four >> 12;
            values[1] = four >> 8 & 15;
            values[2] = four >> 4 & 15;
            values[3] = four & 15;
        }
        else
        {
            for (int i = 0; i < 4; i += 2)
            {
                const int two = tables.vector2.Read(&bits);
                if (two == kBadCode)
                    return false;
                if (two >= 0)
                {
                    values[i] = two >> 4;
                    values[i + 1] = two & 15;
                    continue;
                }
                for (int j = i; j < i + 2; ++j)
                {
                    values[j] = tables.vector1.Read(&bits);
                    if (values[j] == kBadCode)
                        return false;
                    if (values[j] == 100)
                        values[j] += ReadLargeValue(&bits);
                }
            }
        }
        for (const int64_t value : values)
        {
            if (value)
            {
                coefficients[at] = static_cast<float>(bits.Get(1) ? value : -value);
                zeros = 0;
            }
            else
            {
                coefficients[at] = 0.0f;
                if (++zeros > length >> 8) // this many zeros in a row change the coding
                    runLevel = true;
            }
            ++at;
        }
        if (bits.pos > bits.size)
            return false;
    }

    std::fill(coefficients + at, coefficients + length, 0.0f);
    const int escapeBits = BitLength(static_cast<uint32_t>(length - 1));
    for (; at < length; ++at)
    {
        const int symbol = tables.coefficients[table].Read(&bits);
        if (symbol == kBadCode || bits.pos > bits.size)
            return false;
        if (symbol == 1)
            break;
        int level;
        if (symbol > 1)
        {
            at += tables.coefficientRun[table][symbol];
            level = tables.coefficientLevel[table][symbol];
        }
        else
        {
            level = static_cast<int>(ReadLargeValue(&bits));
            if (bits.Get(1))
            {
                if (!bits.Get(1))
                    at += static_cast<int>(bits.Get(2)) + 1;
                else if (!bits.Get(1))
                    at += static_cast<int>(bits.Get(escapeBits)) + 4;
                else
                    return false;
            }
        }
        coefficients[at & (length - 1)] = static_cast<float>(bits.Get(1) ? level : -level);
    }
    return at <= length;
}

bool Decoder::DecodeScaleFactors(const int* list, int count, int table)
{
    const Tables& tables = GetTables();
    const int bands = bandCount[table];
    for (int i = 0; i < count; ++i)
    {
        Channel& channel = channels[list[i]];
        int* const factors = channel.savedScaleFactors[!channel.scaleFactorIndex];
        channel.scaleFactors = factors;
        if (channel.reuseScaleFactors) // the last ones sent, resampled for this block size
        {
            const int8_t* const offsets = scaleFactorOffsets[table][channel.tableIndex];
            for (int b = 0; b < bands; ++b)
                factors[b] = channel.savedScaleFactors[channel.scaleFactorIndex][offsets[b]];
        }
        if (channel.subframe == 0 || bits.Get(1))
        {
            if (!channel.reuseScaleFactors)
            {
                channel.scaleFactorStep = static_cast<int>(bits.Get(2)) + 1;
                int value = 45 / channel.scaleFactorStep;
                for (int b = 0; b < bands; ++b)
                {
                    const int difference = tables.scale.Read(&bits);
                    if (difference == kBadCode)
                        return false;
                    value += difference;
                    factors[b] = value;
                }
            }
            else
            {
                for (int b = 0; b < bands; ++b)
                {
                    const int symbol = tables.scaleRunLevel.Read(&bits);
                    if (symbol == kBadCode)
                        return false;
                    if (symbol == 1)
                        break;
                    int skip;
                    int value;
                    bool positive;
                    if (symbol == 0)
                    {
                        const uint32_t code = bits.Get(14);
                        value = static_cast<int>(code >> 6);
                        positive = (code & 1) != 0;
                        skip = static_cast<int>((code & 0x3F) >> 1);
                    }
                    else
                    {
                        skip = tables.scaleRun[symbol];
                        value = tables.scaleLevel[symbol];
                        positive = bits.Get(1) != 0;
                    }
                    b += skip;
                    if (b >= bands)
                        return false;
                    factors[b] += positive ? value : -value;
                }
            }
            channel.scaleFactorIndex = !channel.scaleFactorIndex;
            channel.tableIndex = table;
            channel.reuseScaleFactors = true;
        }
        channel.maxScaleFactor = *std::max_element(factors, factors + bands);
    }
    return true;
}

// Overlaps a block with the one before it, over the shorter of the two.
void Decoder::Window(Channel* channel, float* start, int length)
{
    const int overlap = std::min(channel->previousLength, length);
    const int half = overlap / 2;
    const float* const window = GetTables().window[TableIndex(overlap)];
    float* const samples = start - half;
    for (int i = 0, j = overlap - 1; i < half; ++i, --j)
    {
        const float s0 = samples[i];
        const float s1 = samples[j];
        samples[i] = s0 * window[j] - s1 * window[i];
        samples[j] = s0 * window[i] + s1 * window[j];
    }
    channel->previousLength = length;
}

bool Decoder::DecodeSubframe()
{
    const Tables& tables = GetTables();
    // The block is the one of the channel that has decoded the least, and of every channel that has the same.
    int offset = kFrameSamples;
    int length = kFrameSamples;
    for (int c = 0; c < channelCount; ++c)
    {
        const Channel& channel = channels[c];
        if (channel.decoded < offset)
        {
            offset = channel.decoded;
            length = channel.subframeLength[channel.subframe];
        }
    }
    int list[kMaxChannels] = {};
    int count = 0;
    for (int c = 0; c < channelCount; ++c)
    {
        Channel& channel = channels[c];
        if (channel.decoded == offset && channel.subframeLength[channel.subframe] == length)
        {
            channel.decoded += length;
            list[count++] = c;
        }
    }
    const int table = TableIndex(length);
    const int bands = bandCount[table];
    const int16_t* const offsets = bandOffsets[table];

    if (bits.Get(1)) // fill bits
    {
        uint32_t fill = bits.Get(2);
        if (fill == 0)
            fill = bits.Get(static_cast<int>(bits.Get(4))) + 1;
        if (fill > bits.size || bits.pos + fill > bits.size)
            return false;
        bits.pos += fill;
    }
    if (bits.Get(1)) // reserved
        return false;

    bool transform = false;
    bool transformBand[kMaxBands];
    std::fill(std::begin(transformBand), std::end(transformBand), true);
    if (channelCount > 1)
    {
        if (bits.Get(1)) // unknown
            return false;
        if (count == 2)
        {
            if (bits.Get(1))
            {
                if (bits.Get(1)) // unknown
                    return false;
            }
            else
            {
                transform = true;
                if (!bits.Get(1))
                {
                    for (int b = 0; b < bands; ++b)
                        transformBand[b] = bits.Get(1) != 0;
                }
            }
        }
    }

    bool transmitted = false;
    for (int i = 0; i < count; ++i)
    {
        channels[list[i]].transmitCoefficients = bits.Get(1) != 0;
        transmitted |= channels[list[i]].transmitCoefficients;
    }

    float coefficients[kMaxChannels][kFrameSamples];
    bool vectorCounts = false;
    if (transmitted)
    {
        vectorCounts = bits.Get(1) != 0;
        const int countBits = BitLength(static_cast<uint32_t>((length + 3) / 4));
        for (int i = 0; i < count; ++i)
        {
            Channel& channel = channels[list[i]];
            channel.vectorCoefficients = vectorCounts ? static_cast<int>(bits.Get(countBits)) << 2 : length;
            if (channel.vectorCoefficients > length)
                return false;
        }

        int step = static_cast<int>(bits.Get(6));
        if (step >= 32)
            step -= 64;
        int quantStep = 90 + step;
        if (step == -32 || step == 31)
        {
            const bool positive = step == 31;
            int quant = 0;
            while (bits.pos + 5 < bits.size)
            {
                step = static_cast<int>(bits.Get(5));
                if (step != 31)
                    break;
                quant += 31;
            }
            quantStep += positive ? quant + step : -(quant + step);
        }
        if (count == 1)
            channels[list[0]].quantStep = quantStep;
        else
        {
            const int modifierBits = static_cast<int>(bits.Get(3));
            for (int i = 0; i < count; ++i)
            {
                int modifier = 0;
                if (bits.Get(1))
                    modifier = modifierBits ? static_cast<int>(bits.Get(modifierBits)) + 1 : 1;
                channels[list[i]].quantStep = quantStep + modifier;
            }
        }
        if (!DecodeScaleFactors(list, count, table))
            return false;
    }

    for (int i = 0; i < count; ++i)
    {
        Channel& channel = channels[list[i]];
        if (!channel.transmitCoefficients || bits.pos >= bits.size)
            std::fill(coefficients[i], coefficients[i] + length, 0.0f);
        else if (!DecodeCoefficients(&channel, coefficients[i], length, vectorCounts))
            return false;
    }

    if (transmitted)
    {
        if (transform)
        {
            for (int b = 0; b < bands; ++b)
            {
                for (int y = offsets[b]; y < offsets[b + 1]; ++y)
                {
                    const float a = coefficients[0][y];
                    const float d = coefficients[1][y];
                    coefficients[0][y] = transformBand[b] ? a - d : a * (181.0f / 128.0f);
                    coefficients[1][y] = transformBand[b] ? a + d : d * (181.0f / 128.0f);
                }
            }
        }
        for (int i = 0; i < count; ++i)
        {
            Channel& channel = channels[list[i]];
            for (int b = 0; b < bands; ++b)
            {
                const int exponent =
                    channel.quantStep - (channel.maxScaleFactor - channel.scaleFactors[b]) * channel.scaleFactorStep;
                const float quant = static_cast<float>(std::pow(10.0, exponent / 20.0));
                for (int y = offsets[b]; y < offsets[b + 1]; ++y)
                    coefficients[i][y] *= quant;
            }
            const float scale = 1.0f / (static_cast<float>(length / 2) * 32768.0f);
            tables.transform[table].Run(coefficients[i], channel.out + kFrameSamples / 2 + offset, scale);
        }
    }
    else
    {
        for (int i = 0; i < count; ++i)
            std::fill_n(channels[list[i]].out + kFrameSamples / 2 + offset, length, 0.0f);
    }

    for (int i = 0; i < count; ++i)
    {
        Channel& channel = channels[list[i]];
        Window(&channel, channel.out + kFrameSamples / 2 + offset, length);
        ++channel.subframe;
    }
    return true;
}

bool Decoder::DecodeFrame(const uint8_t* data, uint32_t bitCount, float* const* out)
{
    bits = {data, bitCount, kLengthBits};
    bool good = DecodeTileHeader();
    if (good)
    {
        if (channelCount > 1 && bits.Get(1) && bits.Get(1)) // a postprocessing transform
            bits.pos += static_cast<uint32_t>(4 * channelCount * channelCount);
        bits.Get(8); // the gain for dynamic range compression
        if (bits.Get(1)) // what the encoder added before and after the sound
        {
            if (bits.Get(1))
                bits.Get(10);
            if (bits.Get(1))
                bits.Get(10);
        }
        for (Channel& channel : channels)
        {
            channel.decoded = 0;
            channel.subframe = 0;
            channel.reuseScaleFactors = false;
        }
        const auto left = [this]
        {
            for (int c = 0; c < channelCount; ++c)
            {
                if (channels[c].decoded < kFrameSamples)
                    return true;
            }
            return false;
        };
        while (good && left())
            good = DecodeSubframe();
    }
    if (!good)
        Reset();
    for (int c = 0; c < channelCount; ++c)
    {
        float* const samples = channels[c].out;
        std::memcpy(out[c], samples, kFrameSamples * sizeof(float));
        std::memcpy(samples, samples + kFrameSamples, kFrameSamples / 2 * sizeof(float));
    }
    return good;
}

void Decoder::GetTail(float* const* out) const
{
    for (int c = 0; c < channelCount; ++c)
        std::memcpy(out[c], channels[c].out, kFrameSamples / 2 * sizeof(float));
}
} // namespace wmapro
