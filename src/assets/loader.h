#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "assets/codec.h"
#include "assets/content_index.h"

namespace assets
{
// An asset built from its files, wherever it will be placed: its record, then whatever else it needs.
struct BuiltAsset
{
    RecordBlob blob;
    uint32_t alignment = 16;
    uint32_t size = 0;    // the bytes the Xbox's asset had in .data
    uint32_t gpuSize = 0; // and in .gpu
};

class ModTable;

// An installed asset's files, each a mod's own when one has it.
class InstalledFile
{
public:
    InstalledFile(const std::filesystem::path& folder_, const ContentRow& row_, const ModTable* mods_ = nullptr)
        : folder(folder_), row(row_), mods(mods_)
    {
    }

    const ContentRow& Row() const { return row; }
    bool Read(std::vector<uint8_t>* out) const;                                    // the one the index names
    bool ReadCompanion(std::string_view extension, std::vector<uint8_t>* out) const; // another beside it
    bool ReadJson(Json* out) const;

private:
    std::filesystem::path PathOf(std::string_view file) const;

    const std::filesystem::path& folder;
    const ContentRow& row;
    const ModTable* mods;
};

// The installer builds every asset for the pack, and the game those that aren't in it. When what one makes changes, so
// must kPackVersion (pack.h).
struct Loader
{
    std::string_view type; // the game's name for the asset type
    bool (*build)(const InstalledFile& file, BuiltAsset* out);
};

// Types without a loader of their own are records (record_types.h); null when nothing loads the type.
const Loader* FindLoader(std::string_view type);

// Builds the record of a type in record_types.h from its JSON; size is what the Xbox's asset had in .data.
bool ReadRecord(const InstalledFile& file, RecordBlob* blob, uint32_t* size);
bool ReadAid(const Json& value, uint32_t* out); // null is 0

// What a bundle's file says, of either kind.
struct BundleFile
{
    float version = 0.0f;
    uint32_t revision = 0;
    std::vector<uint32_t> dependencies;
    std::vector<uint32_t> entries;
};
bool ReadBundle(const InstalledFile& file, BundleFile* out);

// Each in loaders/<type>.cpp, with a row in loader.cpp.
bool BuildBundle(const InstalledFile& file, BuiltAsset* out);
bool BuildStreamBundle(const InstalledFile& file, BuiltAsset* out);
bool BuildDdsTexture(const InstalledFile& file, BuiltAsset* out); // this, BuildFont and BuildTexture in texture.cpp
bool BuildFont(const InstalledFile& file, BuiltAsset* out);
bool BuildTexture(const InstalledFile& file, BuiltAsset* out);
bool BuildHavok(const InstalledFile& file, BuiltAsset* out);
bool BuildLocText(const InstalledFile& file, BuiltAsset* out);
bool BuildModel(const InstalledFile& file, BuiltAsset* out);
bool BuildShader(const InstalledFile& file, BuiltAsset* out); // of either kind
} // namespace assets
