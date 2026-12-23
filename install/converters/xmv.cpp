#include <algorithm>
#include <iterator>

#include "install/converters/converters.h"

namespace install
{
namespace
{
constexpr uint8_t kAsfHeader[] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11}; // the header object's GUID
}

// The movies are ordinary Windows Media files, which Windows plays as they are.
bool ConvertXmv(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    const auto data = asset.Part(".data");
    if (data.size() < std::size(kAsfHeader) || !std::equal(std::begin(kAsfHeader), std::end(kAsfHeader), data.begin()))
    {
        *why = "not a Windows Media file";
        return false;
    }
    out->push_back({".wmv", {data.begin(), data.end()}});
    return true;
}
} // namespace install
