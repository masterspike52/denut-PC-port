#include <cstring>
#include <format>
#include <iterator>

#include "assets/json.h"
#include "install/big_endian.h"
#include "install/converters/converters.h"

namespace install
{
namespace
{
constexpr uint32_t kVersion = 43;
constexpr size_t kHeaderBytes = 52;
constexpr size_t kInfoBytes = 96;
constexpr size_t kWaveBytes = 24;
constexpr size_t kNameBytes = 64;
constexpr uint32_t kNoSeekTable = 0xFFFFFFFF;
constexpr uint32_t kXmaPacketBytes = 0x800;
constexpr uint32_t kXmaBlockBytes = 0x10000; // a seek table has an entry for each
constexpr uint32_t kPcm = 0;
constexpr uint32_t kXma = 1;

using Bytes = std::span<const uint8_t>;

struct Wave
{
    uint32_t flags;
    uint32_t samples;
    uint32_t tag;
    uint32_t channels;
    uint32_t rate;
    uint32_t bits; // for PCM, 16 rather than 8
    uint32_t loopStart;
    uint32_t loopSamples;
    Bytes data;
    std::vector<uint32_t> seek; // XMA: the samples decoded by the end of each block
};

bool Slice(Bytes data, uint64_t at, uint64_t size, Bytes* out)
{
    if (at > data.size() || size > data.size() - at)
        return false;
    *out = data.subspan(at, size);
    return true;
}

template <typename T>
void Append(std::vector<uint8_t>* out, T value) // the PC's byte order is a RIFF file's
{
    const auto* const bytes = reinterpret_cast<const uint8_t*>(&value);
    out->insert(out->end(), bytes, bytes + sizeof(value));
}

void AppendChunk(std::vector<uint8_t>* out, const char* name, Bytes data)
{
    out->insert(out->end(), name, name + 4);
    Append(out, static_cast<uint32_t>(data.size()));
    out->insert(out->end(), data.begin(), data.end());
    if (data.size() & 1)
        out->push_back(0);
}

std::vector<uint8_t> Riff(const std::vector<uint8_t>& chunks)
{
    std::vector<uint8_t> out = {'R', 'I', 'F', 'F'};
    Append(&out, static_cast<uint32_t>(chunks.size() + 4));
    out.insert(out.end(), {'W', 'A', 'V', 'E'});
    out.insert(out.end(), chunks.begin(), chunks.end());
    return out;
}

std::vector<uint8_t> PcmFile(const Wave& wave)
{
    const uint32_t frameBytes = wave.channels * (wave.bits ? 2 : 1);
    std::vector<uint8_t> format;
    Append(&format, uint16_t{1}); // WAVE_FORMAT_PCM
    Append(&format, static_cast<uint16_t>(wave.channels));
    Append(&format, wave.rate);
    Append(&format, wave.rate * frameBytes);
    Append(&format, static_cast<uint16_t>(frameBytes));
    Append(&format, static_cast<uint16_t>(wave.bits ? 16 : 8));

    std::vector<uint8_t> samples(wave.data.begin(), wave.data.end());
    if (wave.bits)
    {
        for (size_t i = 0; i + 1 < samples.size(); i += 2)
            std::swap(samples[i], samples[i + 1]);
    }
    std::vector<uint8_t> chunks;
    AppendChunk(&chunks, "fmt ", format);
    AppendChunk(&chunks, "data", samples);
    return Riff(chunks);
}

// The same XMA2 stream under an XMA2WAVEFORMATEX, which other tools read.
std::vector<uint8_t> XmaFile(const Wave& wave)
{
    const uint32_t mask = wave.channels == 1 ? 0x4 : wave.channels == 2 ? 0x3 : 0x33;
    std::vector<uint8_t> format;
    Append(&format, uint16_t{0x166}); // WAVE_FORMAT_XMA2
    Append(&format, static_cast<uint16_t>(wave.channels));
    Append(&format, wave.rate);
    Append(&format, wave.rate * wave.channels * 2);
    Append(&format, static_cast<uint16_t>(wave.channels * 2));
    Append(&format, uint16_t{16});
    Append(&format, uint16_t{34}); // the bytes that follow
    Append(&format, static_cast<uint16_t>((wave.channels + 1) / 2)); // streams
    Append(&format, mask);
    Append(&format, wave.samples);
    Append(&format, kXmaBlockBytes);
    Append(&format, uint32_t{0}); // what to play: all of it
    Append(&format, wave.samples);
    Append(&format, wave.loopStart);
    Append(&format, wave.loopSamples);
    Append(&format, static_cast<uint8_t>(wave.loopSamples ? 255 : 0)); // for ever, or not at all
    Append(&format, uint8_t{4});                                       // the encoder's version
    Append(&format, static_cast<uint16_t>(wave.seek.size()));

    std::vector<uint8_t> seek;
    for (const uint32_t samples : wave.seek)
        Append(&seek, samples);
    std::vector<uint8_t> chunks;
    AppendChunk(&chunks, "fmt ", format);
    AppendChunk(&chunks, "data", wave.data);
    AppendChunk(&chunks, "seek", seek);
    return Riff(chunks);
}

bool ReadSeekTable(Bytes tables, uint32_t index, uint32_t waveCount, std::vector<uint32_t>* out)
{
    Bytes bytes;
    if (!Slice(tables, uint64_t{index} * 4, 4, &bytes))
        return false;
    const uint32_t offset = BigU32(bytes.data());
    if (offset == kNoSeekTable)
        return true;
    const uint64_t at = uint64_t{waveCount} * 4 + offset;
    if (!Slice(tables, at, 4, &bytes) || !Slice(tables, at + 4, uint64_t{BigU32(bytes.data())} * 4, &bytes))
        return false;
    for (size_t i = 0; i < bytes.size(); i += 4)
        out->push_back(BigU32(&bytes[i]));
    return true;
}

bool ReadWave(Bytes row, Bytes waves, Wave* out)
{
    const uint32_t duration = BigU32(&row[0]);
    const uint32_t format = BigU32(&row[4]);
    out->flags = duration & 15;
    out->samples = duration >> 4;
    out->tag = format & 3;
    out->channels = format >> 2 & 7;
    out->rate = format >> 5 & 0x3FFFF;
    out->bits = format >> 31;
    out->loopStart = BigU32(&row[16]);
    out->loopSamples = BigU32(&row[20]);
    return out->channels && Slice(waves, BigU32(&row[8]), BigU32(&row[12]), &out->data);
}
} // namespace

// An XACT wave bank: the json lists its waves, each a .wav or .xma file in a folder named after the bank.
bool ConvertXWaveBank(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    const Bytes bank = asset.Part(".data");
    *why = "a damaged wave bank";
    if (bank.size() < kHeaderBytes || std::memcmp(bank.data(), "DNBW", 4) != 0 || BigU32(&bank[4]) != kVersion)
        return false;
    Bytes segments[5]; // the bank's info, its waves, their seek tables, their names, their data
    for (size_t i = 0; i < std::size(segments); ++i)
    {
        if (!Slice(bank, BigU32(&bank[12 + i * 8]), BigU32(&bank[16 + i * 8]), &segments[i]))
            return false;
    }
    const Bytes info = segments[0];
    if (info.size() < kInfoBytes)
        return false;
    const uint32_t count = BigU32(&info[4]);
    if (BigU32(&info[72]) != kWaveBytes || segments[1].size() != uint64_t{count} * kWaveBytes || !segments[3].empty())
        return false;

    const auto* const name = reinterpret_cast<const char*>(&info[8]);
    assets::Json document = assets::Json::Object();
    document.Set("asset", assets::Json::String(std::format("0x{:08x}", asset.Id())));
    document.Set("type", assets::Json::String("xwavebank"));
    document.Set("name", assets::Json::String({name, strnlen(name, kNameBytes)}));
    document.Set("flags", assets::Json::Unsigned(BigU32(&info[0])));
    document.Set("alignment", assets::Json::Unsigned(BigU32(&info[80])));
    assets::Json list = assets::Json::Array();
    out->emplace_back(); // the json, once it's whole
    for (uint32_t i = 0; i < count; ++i)
    {
        Wave wave = {};
        if (!ReadWave(segments[1].subspan(size_t{i} * kWaveBytes, kWaveBytes), segments[4], &wave) ||
            (!segments[2].empty() && !ReadSeekTable(segments[2], i, count, &wave.seek)))
            return false;
        const bool isXma = wave.tag == kXma && wave.data.size() % kXmaPacketBytes == 0 && !wave.seek.empty();
        if (!isXma && wave.tag != kPcm)
        {
            *why = std::format("wave {} has the unknown format {}", i, wave.tag);
            return false;
        }

        const std::string file = std::format("{:04}{}", i, isXma ? ".xma" : ".wav");
        assets::Json& entry = list.Add(assets::Json::Object());
        entry.Set("file", assets::Json::String(file));
        entry.Set("flags", assets::Json::Unsigned(wave.flags));
        entry.Set("channels", assets::Json::Unsigned(wave.channels));
        entry.Set("rate", assets::Json::Unsigned(wave.rate));
        entry.Set("samples", assets::Json::Unsigned(wave.samples));
        entry.Set("loopStart", assets::Json::Unsigned(wave.loopStart));
        entry.Set("loopSamples", assets::Json::Unsigned(wave.loopSamples));
        out->push_back({"/" + file, isXma ? XmaFile(wave) : PcmFile(wave)});
    }
    document.Set("waves", std::move(list));
    out->front() = {".json", TextBytes(document.Dump())};
    why->clear();
    return true;
}
} // namespace install
