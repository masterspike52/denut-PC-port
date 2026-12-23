#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace install
{
class SourceAsset;

// asset_name_list.cpp has the format.
extern const char* const kAssetNameList[];
extern const size_t kAssetNameListSize;

// The assets' own names, without their "aid_<type>_". The game only keeps ids, which are the names' hashes.
class AssetNames
{
public:
    AssetNames(); // knows the names of the list

    void Add(std::string_view type, std::string_view name);
    void ReadText(std::span<const uint8_t> data); // every complete name in it, like "aid_model_banjox_objects_note"
    void ReadAsset(const SourceAsset& asset);     // what the asset says of its own name and others'
    std::string Find(uint32_t id) const;          // empty when unknown

private:
    void AddList();
    void AddId(uint32_t id, std::string_view name);

    mutable std::mutex lock;
    std::unordered_map<uint32_t, std::string> names;
};
} // namespace install
