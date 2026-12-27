#include <cstring>

#include "assets/loader.h"
#include "assets/textures.h"

namespace assets
{
namespace
{
constexpr uint32_t kFontTextureSlot = 0x30; // FontAsset::texture
}

// The record, its headers, then the pixels of its DDS files.
bool BuildTexture(const InstalledFile& file, BuiltAsset* out)
{
    return ReadRecord(file, &out->blob, &out->size) && AddTextures(file, "", 0, &out->blob);
}

// A font, with the texture record it points at and the texture's header and pixels.
bool BuildFont(const InstalledFile& file, BuiltAsset* out)
{
    RecordBlob& blob = out->blob;
    if (!ReadRecord(file, &blob, &out->size) || blob.bytes.size() < kFontTextureSlot + sizeof(uint32_t))
        return false;
    uint32_t texture = 0;
    std::memcpy(&texture, blob.bytes.data() + kFontTextureSlot, sizeof(texture));
    return texture && AddTextures(file, "", texture, &blob);
}

// A DDS file as it is, for D3DX.
bool BuildDdsTexture(const InstalledFile& file, BuiltAsset* out)
{
    if (!file.Read(&out->blob.bytes) || out->blob.bytes.size() > UINT32_MAX)
        return false;
    out->size = static_cast<uint32_t>(out->blob.bytes.size());
    return true;
}
} // namespace assets
