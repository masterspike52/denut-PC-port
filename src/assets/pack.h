#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

#include "assets/content_index.h"
#include "assets/loader.h"

// One file with every asset already built, so that the game loads them without going through their own files.
// denut_install writes it last; an asset it doesn't have, or has an older version of, is built from its files.
namespace assets
{
constexpr std::string_view kPackFile = "assets.pack";
constexpr uint32_t kPackMagic = 0x4B504E44; // "DNPK"
constexpr uint32_t kPackVersion = 5;     // goes up when a loader makes something else of the same files

// At the start of the file. The entries are at its end, sorted by their keys.
struct PackHeader
{
    uint32_t magic;
    uint32_t version;
    uint64_t entries; // where they are
    uint64_t entryCount;
};

// Its record's bytes come first, then the pointers, the revisions, the shader slots and the names of those. Either part
// is packed (core/packed_bytes.h) when that makes it smaller; the waves never are, as they're read bit by bit.
struct PackEntry
{
    uint64_t key;   // PackKey of its row
    uint64_t stamp; // PackStamp of its row
    uint64_t at;
    uint32_t bytes;
    uint32_t pointerCount;
    uint32_t revisionCount;
    uint32_t shaderCount;
    uint32_t nameBytes;
    uint32_t alignment;
    uint32_t size; // as in BuiltAsset
    uint32_t gpuSize;
    uint32_t storedBytes;      // what the record's take in the file
    uint32_t storedExtraBytes; // and those after them

    uint64_t ExtraBytes() const; // all after the record's
    uint64_t StoredBytes() const { return uint64_t{storedBytes} + storedExtraBytes; }
};

struct PackShader
{
    uint32_t at;
    ShaderSlot::Found found;
    uint32_t asset;
    uint32_t nameBytes;
};

uint64_t PackKey(const ContentRow& row);
uint64_t PackStamp(const ContentRow& row); // another one when the asset was converted again

// Everything but the data, which each thread reads through a stream of its own.
class PackTable
{
public:
    bool Load(const std::filesystem::path& file); // false for one of another version, too
    const PackEntry* Find(const ContentRow& row) const; // null when it's not there as the row has it
    std::span<const PackEntry> Entries() const { return entries; }

private:
    std::vector<PackEntry> entries;
};

// What comes after an entry's record. The spans are of the bytes it was read from.
struct PackExtra
{
    std::span<const uint32_t> pointers;
    std::span<const uint32_t> revisions;
    std::vector<ShaderSlot> shaders;
};
bool ReadExtra(const PackEntry& entry, std::span<const uint8_t> bytes, PackExtra* out);
std::vector<uint8_t> WriteExtra(const RecordBlob& blob, PackEntry* entry); // and fills in the entry's counts
} // namespace assets
