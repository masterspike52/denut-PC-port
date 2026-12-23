#pragma once

#include <cstdint>
#include <memory>

namespace audio
{
class XmaStream;

// Decodes an XMA2 wave: the "data" chunk of a file from denut_install, with a stream for each pair of channels.
class XmaReader
{
public:
    static constexpr uint32_t kChannels = 6; // at most

    // The data must stay in place while the reader's used; it starts at sample 0.
    XmaReader(const void* data, uint32_t size, uint32_t channels, uint32_t rate);
    ~XmaReader();
    XmaReader(const XmaReader&) = delete;
    XmaReader& operator=(const XmaReader&) = delete;

    // Keeps the place of a sample when reading passes it, so that a later Seek to it needn't search.
    void Remember(uint32_t sample);
    void Seek(uint32_t sample);
    // Decodes the next samples, each channel's stride floats after the one before; less than count at the end.
    uint32_t Read(float* out, uint32_t stride, uint32_t count);
    bool IsDamaged() const { return damaged; } // a frame was skipped or no frame could be read

private:
    bool DecodeNext();

    std::unique_ptr<XmaStream[]> streams;
    uint32_t streamCount;
    uint32_t channelCount;
    uint32_t frame = 0;                    // the number of the next one
    uint32_t rememberedFrame = 0xFFFFFFFF; // the one Seek starts at for Remember's sample
    bool remembered = false;               // the streams have its place
    uint32_t at = 0;                       // the next sample of the decoded frame
    uint32_t end = 0;                      // how many it has
    bool ended = false;
    bool damaged = false;
    float samples[kChannels][512] = {};
};
} // namespace audio
