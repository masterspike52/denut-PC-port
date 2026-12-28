#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>
#include <vector>

#include "assets/content_index.h"
#include "assets/loader.h"

// A few files with every asset already built, one for each world, so that memory only has to hold what is being played.
// denut_install writes them last; an asset they don't have, or have an older version of, is built from its files.
namespace assets
{
constexpr std::string_view kPackFolder = "packs";     // in the content folder
constexpr std::string_view kPackIndex = "packs.index"; // in the pack folder: a PackIndex, the files and the entries
constexpr uint32_t kPackMagic = 0x4B504E44; // "DNPK"
constexpr uint32_t kPackVersion = 6;     // goes up when a loader makes something else of the same files

struct PackIndex
{
    uint32_t magic;
    uint32_t version;
    uint32_t fileCount;
    uint32_t entryCount;
    uint32_t keepsAll; // 1 when the player wants every pack in memory, not only those in use
};

enum class PackUse : uint32_t
{
    AtStart,    // read as soon as the game runs, as every game needs it
    WhenNeeded, // all of it, once something in it is asked for
    InParts,    // only what is asked for
};

// They're in the order they're best read in.
struct PackFile
{
    uint64_t id; // as in its header
    uint32_t bytes;
    PackUse use;
    char name[24]; // ends with a 0
};

struct PackHeader // at the start of each pack
{
    uint32_t magic;
    uint32_t version;
    uint64_t id; // of what's in it, so that one isn't read with another's index
};

// Its record's bytes come first, then the pointers, the revisions, the shader slots and the names of those. Either part
// is packed (core/packed_bytes.h) when that makes it smaller; the waves never are, as they're read bit by bit.
struct PackEntry
{
    uint64_t key;   // PackKey of its row
    uint64_t stamp; // PackStamp of its row
    uint32_t file;  // the pack's place in the index
    uint32_t at;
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

// Everything but the data, which each thread reads through streams of its own.
class PackTable
{
public:
    bool Load(const std::filesystem::path& content); // false for one of another version, too
    const PackEntry* Find(const ContentRow& row) const; // null when it's not there as the row has it
    std::span<const PackEntry> Entries() const { return entries; }
    std::span<const PackFile> Files() const { return files; }
    bool KeepsAll() const { return keepsAll; }

    std::filesystem::path PathOf(size_t file) const;
    bool Open(size_t file, std::ifstream* out) const; // false when it isn't the one the index is about

private:
    std::filesystem::path folder;
    std::vector<PackFile> files;
    std::vector<PackEntry> entries; // sorted by their keys
    bool keepsAll = false;
};
bool WritePackIndex(const std::filesystem::path& file, std::span<const PackFile> files,
                    std::span<const PackEntry> entries, bool keepsAll);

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
