#include <cstring>

#include "assets/loader.h"
#include "assets/textures.h"

namespace assets
{
namespace
{
constexpr size_t kAlignment = 16;
constexpr uint32_t kFontTextureSlot = 0x30; // FontAsset::texture
} // namespace

// The record, its headers, then the pixels of its DDS files.
bool LoadTexture(const InstalledFile& file, LoadedAsset* out)
{
    RecordBlob blob;
    if (!ReadRecord(file, &blob, &out->size) || !AddTextures(file, "", 0, &blob))
        return false;
    out->address = PlaceRecord(blob, kAlignment);
    return out->address != nullptr;
}

// A font, with the texture record it points at and the texture's header and pixels.
bool LoadFont(const InstalledFile& file, LoadedAsset* out)
{
    RecordBlob blob;
    if (!ReadRecord(file, &blob, &out->size) || blob.bytes.size() < kFontTextureSlot + sizeof(uint32_t))
        return false;
    uint32_t texture = 0;
    std::memcpy(&texture, blob.bytes.data() + kFontTextureSlot, sizeof(texture));
    if (!texture || !AddTextures(file, "", texture, &blob))
        return false;
    out->address = PlaceRecord(blob, kAlignment);
    return out->address != nullptr;
}

// A DDS file as it is, for D3DX.
bool LoadDdsTexture(const InstalledFile& file, LoadedAsset* out)
{
    RecordBlob blob;
    if (!file.Read(&blob.bytes) || blob.bytes.size() > UINT32_MAX)
        return false;
    out->address = PlaceRecord(blob, kAlignment);
    out->size = static_cast<uint32_t>(blob.bytes.size());
    return out->address != nullptr;
}
} // namespace assets
