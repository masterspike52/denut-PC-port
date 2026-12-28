#include "assets/pack.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace assets
{
namespace
{
constexpr uint64_t kHashStart = 0xCBF29CE484222325; // FNV-1a

uint64_t Hash(std::string_view text, uint64_t hash = kHashStart)
{
    for (const char c : text)
        hash = (hash ^ static_cast<uint8_t>(c)) * 0x100000001B3;
    return hash;
}

template <typename T>
void Append(std::span<const T> data, std::vector<uint8_t>* out)
{
    const auto* const bytes = reinterpret_cast<const uint8_t*>(data.data());
    out->insert(out->end(), bytes, bytes + data.size_bytes());
}
} // namespace

uint64_t PackEntry::ExtraBytes() const
{
    return (uint64_t{pointerCount} + revisionCount) * sizeof(uint32_t) + uint64_t{shaderCount} * sizeof(PackShader) +
           nameBytes;
}

uint64_t PackKey(const ContentRow& row)
{
    const uint64_t container = row.container.empty() ? 0 : Hash(row.container);
    return uint64_t{row.id} << 32 | static_cast<uint32_t>(container ^ container >> 32);
}

uint64_t PackStamp(const ContentRow& row)
{
    return Hash(row.stamp, Hash(row.source, kHashStart ^ row.version));
}

bool PackTable::Load(const std::filesystem::path& content)
{
    folder = content / kPackFolder;
    files.clear();
    entries.clear();
    std::ifstream stream(folder / kPackIndex, std::ios::binary | std::ios::ate);
    if (!stream)
        return false;
    const auto end = static_cast<uint64_t>(stream.tellg());
    PackIndex index;
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(&index), sizeof(index)) || index.magic != kPackMagic ||
        index.version != kPackVersion)
        return false;
    const uint64_t fileBytes = uint64_t{index.fileCount} * sizeof(PackFile);
    const uint64_t entryBytes = uint64_t{index.entryCount} * sizeof(PackEntry);
    if (end != sizeof(index) + fileBytes + entryBytes)
        return false;
    files.resize(index.fileCount);
    entries.resize(index.entryCount);
    keepsAll = index.keepsAll != 0;
    const auto isNamed = [](const PackFile& file) { return !file.name[sizeof(file.name) - 1]; };
    const auto isPlaced = [&](const PackEntry& entry) { return entry.file < files.size(); };
    if (stream.read(reinterpret_cast<char*>(files.data()), static_cast<std::streamsize>(fileBytes)) &&
        stream.read(reinterpret_cast<char*>(entries.data()), static_cast<std::streamsize>(entryBytes)) &&
        std::all_of(files.begin(), files.end(), isNamed) && std::all_of(entries.begin(), entries.end(), isPlaced))
        return true;
    files.clear();
    entries.clear();
    return false;
}

std::filesystem::path PackTable::PathOf(size_t file) const
{
    return folder / files[file].name;
}

bool PackTable::Open(size_t file, std::ifstream* out) const
{
    std::ifstream stream(PathOf(file), std::ios::binary);
    PackHeader header;
    if (!stream.read(reinterpret_cast<char*>(&header), sizeof(header)) || header.magic != kPackMagic ||
        header.version != kPackVersion || header.id != files[file].id)
        return false;
    *out = std::move(stream);
    return true;
}

bool WritePackIndex(const std::filesystem::path& file, std::span<const PackFile> files,
                    std::span<const PackEntry> entries, bool keepsAll)
{
    const PackIndex index = {kPackMagic, kPackVersion, static_cast<uint32_t>(files.size()),
                             static_cast<uint32_t>(entries.size()), keepsAll ? 1u : 0u};
    std::vector<uint8_t> bytes;
    Append(std::span(&index, 1), &bytes);
    Append(files, &bytes);
    Append(entries, &bytes);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    return bool(out);
}

const PackEntry* PackTable::Find(const ContentRow& row) const
{
    const uint64_t key = PackKey(row);
    const auto found = std::lower_bound(entries.begin(), entries.end(), key,
                                        [](const PackEntry& entry, uint64_t wanted) { return entry.key < wanted; });
    return found != entries.end() && found->key == key && found->stamp == PackStamp(row) ? &*found : nullptr;
}

bool ReadExtra(const PackEntry& entry, std::span<const uint8_t> bytes, PackExtra* out)
{
    if (bytes.size() != entry.ExtraBytes())
        return false;
    const auto* const words = reinterpret_cast<const uint32_t*>(bytes.data());
    out->pointers = {words, entry.pointerCount};
    out->revisions = {words + entry.pointerCount, entry.revisionCount};
    const auto* const shaders = bytes.data() + out->pointers.size_bytes() + out->revisions.size_bytes();
    const auto* name = reinterpret_cast<const char*>(shaders + entry.shaderCount * sizeof(PackShader));
    size_t left = entry.nameBytes;
    out->shaders.resize(entry.shaderCount);
    for (size_t i = 0; i < out->shaders.size(); ++i)
    {
        PackShader shader;
        std::memcpy(&shader, shaders + i * sizeof(shader), sizeof(shader));
        if (shader.nameBytes > left)
            return false;
        out->shaders[i] = {shader.at, shader.found, shader.asset, std::string(name, shader.nameBytes)};
        name += shader.nameBytes;
        left -= shader.nameBytes;
    }
    return true;
}

std::vector<uint8_t> WriteExtra(const RecordBlob& blob, PackEntry* entry)
{
    std::vector<PackShader> shaders;
    std::string names;
    for (const ShaderSlot& slot : blob.shaders)
    {
        shaders.push_back({slot.at, slot.found, slot.asset, static_cast<uint32_t>(slot.name.size())});
        names += slot.name;
    }
    entry->bytes = static_cast<uint32_t>(blob.bytes.size());
    entry->pointerCount = static_cast<uint32_t>(blob.pointers.size());
    entry->revisionCount = static_cast<uint32_t>(blob.revisions.size());
    entry->shaderCount = static_cast<uint32_t>(shaders.size());
    entry->nameBytes = static_cast<uint32_t>(names.size());

    std::vector<uint8_t> out;
    Append(std::span<const uint32_t>(blob.pointers), &out);
    Append(std::span<const uint32_t>(blob.revisions), &out);
    Append(std::span<const PackShader>(shaders), &out);
    Append(std::span<const char>(names), &out);
    return out;
}
} // namespace assets
