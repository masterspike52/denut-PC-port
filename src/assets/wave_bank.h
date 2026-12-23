#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace assets
{
// The one file an installed wave bank stands for: a header, a row for each wave, then the waves' own files.
// The game reads it whole or lets XACT stream from it, as it did the Xbox's wave banks.
constexpr uint32_t kWaveBankMagic = 0x4B4E4257; // "WBNK"
constexpr uint32_t kWaveBankAlignment = 2048;   // of each wave's file

struct WaveBankHeader
{
    uint32_t magic;
    uint32_t size; // of the header and the rows
    uint32_t waveCount;
    uint32_t streamed;
    char name[64]; // what the sound banks call it
};
struct WaveBankRow
{
    uint32_t offset;
    uint32_t size; // 0 when the wave isn't installed
    uint32_t rate;
    uint32_t samples;
    uint32_t loopStart;
    uint32_t loopSamples; // 0 loops the whole wave
    uint32_t channels;
};

class WaveBankFile
{
public:
    WaveBankFile() = default;
    ~WaveBankFile() { CancelReads(); }
    WaveBankFile(const WaveBankFile&) = delete;
    WaveBankFile& operator=(const WaveBankFile&) = delete;

    bool Open(uint32_t id); // reads the bank's JSON and lists its folder, but none of the waves
    uint32_t Size() const { return size; }
    bool Read(uint32_t offset, uint32_t count, uint8_t* out) const;

    // Reads on the wave banks' thread, which then calls done; the range must be inside the file.
    using ReadDone = std::function<void(bool succeeded)>;
    void ReadAsync(uint32_t offset, uint32_t count, uint8_t* out, ReadDone done);
    void CancelReads(); // calls done with false for what's left, once nothing is being read

private:
    struct Part
    {
        std::string file;
        uint32_t offset;
        uint32_t size;
    };

    std::filesystem::path folder;
    std::vector<uint8_t> head;
    std::vector<Part> parts; // by offset
    uint32_t size = 0;
};
} // namespace assets
