#include "install/converters/converters.h"
#include "install/texture_files.h"

namespace install
{
// The .json has the record and the .dds files its pixels, which are all there is in .texturegpu.
bool ConvertTextureAsset(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    assets::Json document;
    if (!RecordDocument(asset, &document, why))
        return false;
    out->push_back({".json", TextBytes(document.Dump())});
    TexturePixels pixels;
    if (!ConvertTextureFiles(asset, {0, 0}, "", out, &pixels, why))
        return false;
    const auto part = asset.Part(".texturegpu");
    if (part.data() != asset.Region(pixels.region).data() + pixels.offset || part.size() != pixels.size)
    {
        *why = "a texture with something beside its pixels";
        return false;
    }
    return true;
}
} // namespace install
