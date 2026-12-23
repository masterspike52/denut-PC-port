#include "install/converters/converters.h"
#include "install/texture_files.h"

namespace install
{
namespace
{
constexpr uint32_t kTextureAt = 0x30; // FontAsset::texture
constexpr uint32_t kBasesAt = 0x3C;   // TextureAsset::frameBaseData
} // namespace

// The .json has the record with the texture's, and the .dds the glyphs. Their pixels are in .gpu, with the texture's
// list of base addresses right after them.
bool ConvertFont(const SourceAsset& asset, std::vector<Output>* out, std::string* why)
{
    assets::Json document;
    if (!RecordDocument(asset, &document, why))
        return false;
    out->push_back({".json", TextBytes(document.Dump())});
    assets::RecordSource::Target texture;
    if (!asset.Pointer(0, kTextureAt, &texture))
    {
        *why = "a font without a texture";
        return false;
    }
    TexturePixels pixels;
    if (!ConvertTextureFiles(asset, texture, "", out, &pixels, why))
        return false;
    assets::RecordSource::Target bases;
    if (!asset.Pointer(texture.region, texture.offset + kBasesAt, &bases) || bases.region != pixels.region ||
        bases.offset != pixels.offset + pixels.size)
    {
        *why = "a font with something else after its glyphs";
        return false;
    }
    return true;
}
} // namespace install
