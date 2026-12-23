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
// An asset as the game holds it: one block of the low heap that starts with its record, whatever else it needs after.
struct LoadedAsset
{
    void* address = nullptr;
    uint32_t size = 0;    // the bytes the Xbox's asset had in .data
    uint32_t gpuSize = 0; // and in .gpu
};

// An installed asset's files.
class InstalledFile
{
public:
    InstalledFile(const std::filesystem::path& folder_, const ContentRow& row_) : folder(folder_), row(row_) {}

    const ContentRow& Row() const { return row; }
    bool Read(std::vector<uint8_t>* out) const;                                    // the one the index names
    bool ReadCompanion(std::string_view extension, std::vector<uint8_t>* out) const; // another beside it
    bool ReadJson(Json* out) const;

private:
    const std::filesystem::path& folder;
    const ContentRow& row;
};

struct Loader
{
    std::string_view type; // the game's name for the asset type
    bool (*load)(const InstalledFile& file, LoadedAsset* out);
};

// Types without a loader of their own are records (record_types.h); null when nothing loads the type.
const Loader* FindLoader(std::string_view type);

// Builds the record of a type in record_types.h from its JSON; size is what the Xbox's asset had in .data.
bool ReadRecord(const InstalledFile& file, RecordBlob* blob, uint32_t* size);
// Copies a record into the low heap and turns the offsets at its pointers into addresses. Null without memory.
void* PlaceRecord(const RecordBlob& blob, size_t alignment);
bool ReadAid(const Json& value, uint32_t* out); // null is 0

// Each in loaders/<type>.cpp, with a row in loader.cpp.
bool LoadBundle(const InstalledFile& file, LoadedAsset* out);
bool LoadStreamBundle(const InstalledFile& file, LoadedAsset* out);
bool LoadDdsTexture(const InstalledFile& file, LoadedAsset* out); // this, LoadFont and LoadTexture in texture.cpp
bool LoadFont(const InstalledFile& file, LoadedAsset* out);
bool LoadTexture(const InstalledFile& file, LoadedAsset* out);
bool LoadHavok(const InstalledFile& file, LoadedAsset* out);
bool LoadLocText(const InstalledFile& file, LoadedAsset* out);
bool LoadModel(const InstalledFile& file, LoadedAsset* out);
bool LoadShader(const InstalledFile& file, LoadedAsset* out); // of either kind
} // namespace assets
