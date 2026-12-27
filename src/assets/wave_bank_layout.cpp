#include "assets/wave_bank_layout.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <limits>
#include <string_view>
#include <system_error>
#include <unordered_map>

#include "assets/json.h"

namespace assets
{
namespace
{
constexpr uint64_t kStreamedBank = 1; // the bit of the Xbox's bank flags

// In the pack, followed by the head, the parts and their names.
struct PackedLayout
{
    uint32_t headBytes;
    uint32_t partCount;
    uint32_t nameBytes;
    uint32_t size;
    uint32_t streamed;
};
struct PackedPart
{
    uint32_t offset;
    uint32_t size;
    uint32_t nameBytes;
};

bool GetMember(const Json& object, std::string_view name, uint32_t* out)
{
    const Json* const member = object.Find(name);
    uint64_t value = 0;
    if (!member || !member->GetUnsigned(&value) || value > std::numeric_limits<uint32_t>::max())
        return false;
    *out = static_cast<uint32_t>(value);
    return true;
}

bool ReadRow(const Json& wave, WaveBankRow* row)
{
    return GetMember(wave, "rate", &row->rate) && GetMember(wave, "samples", &row->samples) &&
           GetMember(wave, "loopStart", &row->loopStart) && GetMember(wave, "loopSamples", &row->loopSamples) &&
           GetMember(wave, "channels", &row->channels);
}

uint64_t AlignUp(uint64_t value)
{
    return (value + kWaveBankAlignment - 1) & ~uint64_t{kWaveBankAlignment - 1};
}

void Append(const void* data, std::size_t size, std::vector<uint8_t>* out)
{
    const auto* const bytes = static_cast<const uint8_t*>(data);
    out->insert(out->end(), bytes, bytes + size);
}
} // namespace

bool WaveBankLayout::FromFiles(std::span<const uint8_t> json, const std::filesystem::path& folder)
{
    Json bank;
    std::string why;
    if (!Json::Parse({reinterpret_cast<const char*>(json.data()), json.size()}, &bank, &why))
        return false;
    const Json* const name = bank.Find("name");
    const Json* const waves = bank.Find("waves");
    uint32_t bankFlags = 0;
    if (!name || !waves || !GetMember(bank, "flags", &bankFlags))
        return false;

    std::unordered_map<std::string, uint64_t> sizes;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error))
    {
        std::error_code sizeError;
        const uint64_t bytes = it->file_size(sizeError);
        if (!sizeError)
            sizes.emplace(it->path().filename().string(), bytes);
    }

    const auto waveCount = static_cast<uint32_t>(waves->Count());
    WaveBankHeader header = {};
    header.magic = kWaveBankMagic;
    header.size = static_cast<uint32_t>(sizeof(WaveBankHeader) + sizeof(WaveBankRow) * waveCount);
    header.waveCount = waveCount;
    isStreamed = (bankFlags & kStreamedBank) != 0;
    header.streamed = isStreamed;
    std::memcpy(header.name, name->Text().data(), std::min(name->Text().size(), sizeof(header.name) - 1));

    head.assign(header.size, 0);
    parts.clear();
    std::memcpy(head.data(), &header, sizeof(header));
    uint64_t at = AlignUp(header.size);
    for (uint32_t i = 0; i < waveCount; ++i)
    {
        const Json& wave = waves->At(i);
        const Json* const file = wave.Find("file");
        WaveBankRow row = {};
        if (!file || !ReadRow(wave, &row))
            return false;
        const auto found = sizes.find(file->Text());
        const uint64_t bytes = found != sizes.end() ? found->second : 0;
        if (at + bytes > std::numeric_limits<uint32_t>::max() - kWaveBankAlignment)
            return false;
        row.offset = static_cast<uint32_t>(at);
        row.size = static_cast<uint32_t>(bytes);
        std::memcpy(head.data() + sizeof(WaveBankHeader) + sizeof(WaveBankRow) * i, &row, sizeof(row));
        if (bytes)
            parts.push_back({file->Text(), row.offset, row.size});
        at = AlignUp(at + bytes);
    }
    size = static_cast<uint32_t>(at);
    return true;
}

bool WaveBankLayout::Read(const std::filesystem::path& folder, uint32_t offset, uint32_t count, uint8_t* out) const
{
    if (offset > size || count > size - offset)
        return false;
    std::memset(out, 0, count); // the gaps between the files
    const uint32_t end = offset + count;
    if (offset < head.size())
        std::memcpy(out, head.data() + offset, std::min<size_t>(count, head.size() - offset));

    auto part = std::partition_point(parts.begin(), parts.end(),
                                     [offset](const Part& p) { return p.offset + p.size <= offset; });
    for (; part != parts.end() && part->offset < end; ++part)
    {
        const uint32_t begin = std::max(offset, part->offset);
        const uint32_t bytes = std::min(end, part->offset + part->size) - begin;
        std::ifstream stream(folder / part->file, std::ios::binary);
        stream.seekg(begin - part->offset);
        stream.read(reinterpret_cast<char*>(out + (begin - offset)), bytes);
        if (!stream || stream.gcount() != static_cast<std::streamsize>(bytes))
            return false;
    }
    return true;
}

std::vector<uint8_t> WaveBankLayout::Pack() const
{
    std::vector<PackedPart> packed;
    std::string names;
    for (const Part& part : parts)
    {
        packed.push_back({part.offset, part.size, static_cast<uint32_t>(part.file.size())});
        names += part.file;
    }
    const PackedLayout layout = {static_cast<uint32_t>(head.size()), static_cast<uint32_t>(parts.size()),
                                 static_cast<uint32_t>(names.size()), size, isStreamed};
    std::vector<uint8_t> out;
    Append(&layout, sizeof(layout), &out);
    Append(head.data(), head.size(), &out);
    Append(packed.data(), packed.size() * sizeof(PackedPart), &out);
    Append(names.data(), names.size(), &out);
    return out;
}

bool WaveBankLayout::PackWaves(const std::filesystem::path& folder, std::vector<uint8_t>* out) const
{
    out->resize(size - head.size());
    return Read(folder, static_cast<uint32_t>(head.size()), static_cast<uint32_t>(out->size()), out->data());
}

bool WaveBankLayout::FromPack(std::span<const uint8_t> bytes)
{
    const auto take = [&](void* data, std::size_t count)
    {
        std::memcpy(data, bytes.data(), count);
        bytes = bytes.subspan(count);
    };
    PackedLayout layout;
    if (bytes.size() < sizeof(layout))
        return false;
    take(&layout, sizeof(layout));
    if (bytes.size() != uint64_t{layout.headBytes} + uint64_t{layout.partCount} * sizeof(PackedPart) + layout.nameBytes ||
        layout.headBytes > layout.size)
        return false;

    std::vector<PackedPart> packed(layout.partCount);
    std::string names(layout.nameBytes, '\0');
    head.resize(layout.headBytes);
    take(head.data(), head.size());
    take(packed.data(), packed.size() * sizeof(PackedPart));
    take(names.data(), names.size());
    parts.clear();
    std::size_t name = 0;
    for (const PackedPart& part : packed)
    {
        if (part.nameBytes > names.size() - name)
            return false;
        parts.push_back({names.substr(name, part.nameBytes), part.offset, part.size});
        name += part.nameBytes;
    }
    size = layout.size;
    isStreamed = layout.streamed != 0;
    return true;
}
} // namespace assets
