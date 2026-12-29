#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Decodes the game's movies, with Windows Media Foundation or with FFmpeg elsewhere.
namespace video
{
constexpr int64_t kTicksPerSecond = 10'000'000; // of all times here

// A file on the PC, or data that has to stay in place until the decoder is open.
struct MovieSource
{
    std::string path;
    const void* data = nullptr;
    uint32_t size = 0;
};

struct MovieInfo
{
    uint32_t width; // even, and so is the height
    uint32_t height;
    float frameRate;
    uint32_t duration; // in milliseconds
    uint32_t channels; // 0 without sound
    uint32_t sampleRate;
};

struct MovieFrame
{
    int64_t time;
    std::vector<uint8_t> pixels; // Y, then U, then V, without gaps between the rows
};

struct MovieSound
{
    int64_t time;
    std::vector<int16_t> samples; // interleaved
};

enum class MovieData
{
    Video,
    Sound,
    End, // or it can't be read any further
};

// Made, used and destroyed by one thread, for which it starts COM.
class WmvDecoder
{
public:
    virtual ~WmvDecoder() = default;
    virtual const MovieInfo& Info() const = 0;
    // Fills in one of them, in order of time: the files have the sound up to three seconds behind its pictures.
    virtual MovieData Read(MovieFrame* frame, MovieSound* sound) = 0;
    virtual bool Rewind() = 0;
};
std::unique_ptr<WmvDecoder> OpenWmv(const MovieSource& source); // null when it can't
} // namespace video
