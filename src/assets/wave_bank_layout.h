#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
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

struct WaveBankLayout
{
    struct Part
    {
        std::string file;
        uint32_t offset;
        uint32_t size;
    };

    std::vector<uint8_t> head; // the header and the rows
    std::vector<Part> parts;   // by offset
    uint32_t size = 0;
    bool isStreamed = false;

    // From the bank's JSON and a listing of its folder; none of the waves are read.
    bool FromFiles(std::span<const uint8_t> json, const std::filesystem::path& folder);
    // A part of the whole file, from the waves' own.
    bool Read(const std::filesystem::path& folder, uint32_t offset, uint32_t count, uint8_t* out) const;

    // As it's in the pack, apart from the waves: all that comes after the head, which the pack has of a bank read whole.
    std::vector<uint8_t> Pack() const;
    bool PackWaves(const std::filesystem::path& folder, std::vector<uint8_t>* out) const;
    bool FromPack(std::span<const uint8_t> bytes);
};
constexpr std::string_view kWaveBankType = "xwavebank";
constexpr std::string_view kPackedWaves = "waves"; // the container that the waves' entry has in the pack
} // namespace assets
