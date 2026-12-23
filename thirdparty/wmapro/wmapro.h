/*
 * WMA Pro frame decoder for XMA, changed from FFmpeg 8.0.1's libavcodec/wmaprodec.c (see README.md).
 * Copyright (c) 2007 Baptiste Coudurier, Benjamin Larsson, Ulion
 * Copyright (c) 2008 - 2011 Sascha Sommer, Benjamin Larsson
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
#pragma once

#include <cstdint>

namespace wmapro
{
constexpr int kFrameSamples = 512;       // of each channel
constexpr int kMaxChannels = 2;          // of a stream
constexpr int kMinSubframeSamples = 128;
constexpr int kBlockSizes = 3;           // 512, 256 and 128 samples
constexpr int kMaxBands = 29;
constexpr int kLengthBits = 15;          // a frame starts with its length in bits, these included
constexpr int kPaddingBytes = 8;         // that must be readable after a frame's bits

struct BitReader
{
    const uint8_t* data = nullptr;
    uint32_t size = 0; // in bits
    uint32_t pos = 0;

    uint32_t Peek32() const; // the next 32 bits; zeros past the end
    uint32_t Get(int count); // 0 to 32 bits
};

// Decodes one stream's frames in order; a frame needs the one before it for its first half.
class Decoder
{
public:
    void Init(int channelCount, uint32_t sampleRate);
    void Reset(); // before frames that don't follow the last one
    // Decodes a frame, length included, into 512 samples of each channel, 1.0 being full scale.
    // A damaged frame gives false and silence, and what follows it starts afresh.
    bool DecodeFrame(const uint8_t* data, uint32_t bits, float* const* out);
    // The 256 samples a stream's last frame still holds back.
    void GetTail(float* const* out) const;

private:
    struct Channel
    {
        int previousLength;
        int subframeCount;
        uint16_t subframeLength[kFrameSamples / kMinSubframeSamples];
        int subframe;
        int decoded; // samples of the frame
        int quantStep;
        bool transmitCoefficients;
        bool reuseScaleFactors;
        int scaleFactorStep;
        int maxScaleFactor;
        int savedScaleFactors[2][kMaxBands];
        int scaleFactorIndex;
        const int* scaleFactors;
        int tableIndex;
        int vectorCoefficients;
        float out[kFrameSamples + kFrameSamples / 2];
    };

    int DecodeSubframeLength(int offset);
    bool DecodeTileHeader();
    bool DecodeSubframe();
    bool DecodeCoefficients(Channel* channel, float* coefficients, int length, bool vectorCounts);
    bool DecodeScaleFactors(const int* channels, int count, int table);
    void Window(Channel* channel, float* start, int length);

    BitReader bits;
    int channelCount = 0;
    Channel channels[kMaxChannels] = {};
    int bandCount[kBlockSizes] = {};
    int16_t bandOffsets[kBlockSizes][kMaxBands] = {};
    int8_t scaleFactorOffsets[kBlockSizes][kBlockSizes][kMaxBands] = {};
};
} // namespace wmapro
