#include <cstring>

#include "install/converters/converters.h"

namespace install
{
// The asset is a DDS file as PCs have it, little endian and without tiling, that the game has D3DX read.
bool ConvertDdsTexture(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    constexpr size_t kHeaderBytes = 128;
    const auto data = asset.Part(".data");
    if (data.size() < kHeaderBytes || std::memcmp(data.data(), "DDS ", 4) != 0)
    {
        *why = "a ddstexture that isn't a DDS file";
        return false;
    }
    out->push_back({".dds", {data.begin(), data.end()}});
    return true;
}
} // namespace install
