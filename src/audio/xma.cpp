#include "audio/xma.h"

#include <algorithm>
#include <cstring>

#include "thirdparty/wmapro/wmapro.h"

namespace audio
{
namespace
{
constexpr uint32_t kPacketBytes = 2048;
constexpr uint32_t kHeaderBytes = 4;
constexpr uint32_t kPacketBits = (kPacketBytes - kHeaderBytes) * 8; // without the header
constexpr uint32_t kFrameSamples = wmapro::kFrameSamples;
constexpr uint32_t kTailSamples = kFrameSamples / 2; // what the decoder still has after the last frame
constexpr uint32_t kNoFrame = 0xFFFFFFFF;

// The decoder's samples come this much later than the wave's: found by ffmpeg's trimming and by where loops join.
constexpr uint32_t kDecoderDelay = 192;
} // namespace

// One stream of the wave: packets of 2048 bytes that say how many to skip to the stream's next one.
// Frames follow each other without a gap, from one packet into the next.
class XmaStream
{
public:
    struct Place
    {
        uint32_t packet = 0;
        uint32_t bit = 0;
        bool more = true; // another whole frame follows in the packet
    };

    void Init(const uint8_t* bytes, uint32_t size, uint32_t index, int channels, uint32_t rate)
    {
        data = bytes;
        packetCount = size / kPacketBytes;
        first.packet = index;
        first.bit = index < packetCount ? FirstFrame(index) : 0;
        place = first;
        decoder.Init(channels, rate);
    }

    // Moves past a frame, putting its bits together when they're wanted; false at the end.
    bool Next(bool gather)
    {
        frameBits = 0;
        while (place.packet < packetCount)
        {
            if (place.more && place.bit + wmapro::kLengthBits <= kPacketBits)
            {
                const uint32_t length = ReadBits(place.packet, place.bit, wmapro::kLengthBits);
                if (length > wmapro::kLengthBits && place.bit + length <= kPacketBits)
                {
                    if (gather)
                        Append(place.packet, place.bit, length);
                    place.bit += length;
                    place.more = ReadBits(place.packet, place.bit - 1, 1) != 0;
                    return true;
                }
            }

            uint32_t next = NextPacket(place.packet);
            if (next >= packetCount)
                break;
            uint32_t rest = FirstFrame(next); // the bits that end the frame the packets before began
            bool found = false;
            if (rest != 0 && place.bit < kPacketBits)
            {
                uint32_t have = kPacketBits - place.bit;
                Append(place.packet, place.bit, have);
                for (;;)
                {
                    const uint32_t count = std::min(rest, kPacketBits);
                    Append(next, 0, count);
                    have += count;
                    const uint32_t length = have >= wmapro::kLengthBits ? FrameLength() : kNoFrame;
                    found = length > wmapro::kLengthBits && length <= have;
                    if (found)
                        frameBits = length;
                    if (found || rest < kPacketBits)
                        break;
                    next = NextPacket(next);
                    if (next >= packetCount)
                    {
                        place.packet = packetCount;
                        return false;
                    }
                    rest = FirstFrame(next);
                }
            }
            place = {next, rest, true};
            if (found)
                return true;
            frameBits = 0;
        }
        place.packet = packetCount;
        return false;
    }

    bool Decode(float* const* out)
    {
        std::memset(frameData + (frameBits + 7) / 8, 0, wmapro::kPaddingBytes);
        return decoder.DecodeFrame(frameData, frameBits, out);
    }

    wmapro::Decoder decoder;
    Place first;
    Place place;
    Place remembered;

private:
    uint32_t Header(uint32_t packet) const
    {
        const uint8_t* const h = data + size_t{packet} * kPacketBytes;
        return uint32_t{h[0]} << 24 | uint32_t{h[1]} << 16 | uint32_t{h[2]} << 8 | h[3];
    }
    uint32_t FirstFrame(uint32_t packet) const { return Header(packet) >> 11 & 0x7FFF; }
    uint32_t NextPacket(uint32_t packet) const { return packet + 1 + (Header(packet) & 0xFF); }

    uint32_t ReadBits(uint32_t packet, uint32_t bit, uint32_t count) const // up to 15, all in the packet
    {
        const uint8_t* const payload = data + size_t{packet} * kPacketBytes + kHeaderBytes;
        uint32_t value = 0;
        for (uint32_t i = bit; i < bit + count; ++i)
            value = value << 1 | (payload[i >> 3] >> (7 - (i & 7)) & 1u);
        return value;
    }
    uint32_t FrameLength() const { return (uint32_t{frameData[0]} << 8 | frameData[1]) >> 1; }

    void Append(uint32_t packet, uint32_t bit, uint32_t count)
    {
        count = std::min(count, kMaxFrameBits - std::min(frameBits, kMaxFrameBits));
        const uint8_t* const payload = data + size_t{packet} * kPacketBytes + kHeaderBytes;
        while (count > 0)
        {
            const uint32_t from = bit & 7;
            const uint32_t to = frameBits & 7;
            const uint32_t step = std::min({count, 8 - from, 8 - to});
            const uint32_t bits = static_cast<uint32_t>(payload[bit >> 3]) >> (8 - from - step) & ((1u << step) - 1);
            uint8_t& target = frameData[frameBits >> 3];
            if (to == 0)
                target = 0;
            target = static_cast<uint8_t>(target | bits << (8 - to - step));
            bit += step;
            frameBits += step;
            count -= step;
        }
    }

    // A length of 15 bits, then what its last packet adds too much.
    static constexpr uint32_t kMaxFrameBits = 0x8000 + 2 * kPacketBits;

    const uint8_t* data = nullptr;
    uint32_t packetCount = 0;
    uint32_t frameBits = 0;
    uint8_t frameData[kMaxFrameBits / 8 + wmapro::kPaddingBytes];
};

XmaReader::XmaReader(const void* data, uint32_t size, uint32_t channels, uint32_t rate)
    : streamCount((std::clamp(channels, 1u, kChannels) + 1) / 2), channelCount(std::clamp(channels, 1u, kChannels))
{
    streams = std::make_unique<XmaStream[]>(streamCount);
    for (uint32_t i = 0; i < streamCount; ++i)
    {
        const int streamChannels = static_cast<int>(std::min(channelCount - i * 2, 2u));
        streams[i].Init(static_cast<const uint8_t*>(data), size, i, streamChannels, rate);
    }
    Seek(0);
}

XmaReader::~XmaReader() = default;

namespace
{
// The frame to start at for a decoder sample: the one before its own, which the first half of that needs.
uint32_t StartFrame(uint32_t decoderSample)
{
    const uint32_t frame = decoderSample / kFrameSamples;
    return frame ? frame - 1 : 0;
}
} // namespace

void XmaReader::Remember(uint32_t sample)
{
    const uint32_t wanted = StartFrame(sample + kDecoderDelay);
    if (wanted == rememberedFrame)
        return;
    rememberedFrame = wanted;
    remembered = false;
}

void XmaReader::Seek(uint32_t sample)
{
    const uint32_t decoderSample = sample + kDecoderDelay;
    const uint32_t start = StartFrame(decoderSample);
    const bool known = remembered && start == rememberedFrame;
    for (uint32_t i = 0; i < streamCount; ++i)
    {
        XmaStream& stream = streams[i];
        stream.decoder.Reset();
        stream.place = known ? stream.remembered : stream.first;
        for (uint32_t skip = known ? start : 0; skip < start && stream.Next(false); ++skip)
        {
        }
    }
    frame = start;
    ended = false;
    at = 0;
    end = 0;
    if (decoderSample / kFrameSamples != start) // only for the overlap
        DecodeNext();
    if (DecodeNext())
        at = std::min(decoderSample % kFrameSamples, end);
}

// Decodes the next frame of every stream, or what the decoder still holds after the last.
bool XmaReader::DecodeNext()
{
    at = 0;
    end = 0;
    if (ended)
        return false;
    if (frame == rememberedFrame)
    {
        for (uint32_t i = 0; i < streamCount; ++i)
            streams[i].remembered = streams[i].place;
        remembered = true;
    }
    for (uint32_t i = 0; i < streamCount; ++i)
    {
        XmaStream& stream = streams[i];
        float* const out[2] = {samples[i * 2], samples[i * 2 + 1]};
        if (stream.Next(true))
        {
            damaged |= !stream.Decode(out);
            if (i == 0)
                end = kFrameSamples;
            continue;
        }
        std::memset(out[0], 0, 2 * sizeof(samples[0]));
        stream.decoder.GetTail(out);
        stream.decoder.Reset();
        if (i == 0)
        {
            end = kTailSamples;
            ended = true;
            damaged |= frame == 0;
        }
    }
    ++frame;
    return true;
}

uint32_t XmaReader::Read(float* out, uint32_t stride, uint32_t count)
{
    uint32_t done = 0;
    while (done < count)
    {
        if (at == end && !DecodeNext())
            break;
        const uint32_t step = std::min(count - done, end - at);
        for (uint32_t c = 0; c < channelCount; ++c)
            std::memcpy(out + size_t{c} * stride + done, samples[c] + at, step * sizeof(float));
        at += step;
        done += step;
    }
    return done;
}
} // namespace audio
