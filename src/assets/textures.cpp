#include "assets/textures.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>
#include <string>
#include <vector>

#include "assets/d3d_texture.h"
#include "assets/dds.h"
#include "assets/revision.h"
#include "assets/types/texture_record.h"
#include "game/asset_handlers.h"

static_assert(sizeof(D3DTexture) <= assets::kTextureHeaderBytes);

namespace
{
uint32_t LevelBytes(const D3DTexture& texture, uint32_t level)
{
    uint32_t texels = 0;
    uint32_t bytes = 0;
    if (!DxgiBlock(texture.format, &texels, &bytes))
        return 0;
    const uint32_t width = std::max(texture.width >> level, 1);
    const uint32_t height = std::max(texture.height >> level, 1);
    return (width + texels - 1) / texels * ((height + texels - 1) / texels) * bytes;
}
} // namespace

const uint8_t* D3DTexture_LevelData(const D3DTexture* texture, uint32_t slice, uint32_t level)
{
    const bool volume = texture->kind == D3DTexture::Kind::Volume;
    const uint32_t slices = volume ? std::max(texture->depth >> level, 1) : texture->depth;
    if (slice >= slices || level >= texture->levels)
        return nullptr;
    if (!level)
        return texture->data ? texture->data + size_t{LevelBytes(*texture, 0)} * slice : nullptr;
    if (!texture->mips)
        return nullptr;

    // A volume's levels hold all their slices, while an array's slices hold all their levels.
    size_t at = volume ? size_t{LevelBytes(*texture, level)} * slice : size_t{texture->mipSize / slices} * slice;
    for (uint32_t i = 1; i < level; ++i)
        at += size_t{LevelBytes(*texture, i)} * (volume ? std::max(texture->depth >> i, 1) : 1);
    return texture->mips + at;
}

void D3DTexture_TakeMips(D3DTexture* texture, const D3DTexture* from)
{
    texture->mips = from->mips;
    texture->mipSize = from->mipSize;
    texture->levels = from->levels;
    texture->revision = NextRevision();
}

namespace assets
{
namespace
{
constexpr size_t kPixelAlignment = 16;
constexpr uint32_t kCubeFaces = 6;

// Where the record keeps what one of its textures has.
struct TextureSlots
{
    uint32_t header; // where the D3DTexture is
    uint32_t base;   // where the addresses of its pixels go
    uint32_t mips;
    uint32_t width;
    uint32_t height;
    uint32_t levels;
};

template <typename T>
T Load(const RecordBlob& blob, size_t at)
{
    T value;
    std::memcpy(&value, blob.bytes.data() + at, sizeof(value));
    return value;
}

template <typename T>
void Store(RecordBlob* blob, size_t at, const T& value)
{
    std::memcpy(blob->bytes.data() + at, &value, sizeof(value));
}

// Placing the record makes an address of an offset that isn't 0.
void StorePointer(RecordBlob* blob, uint32_t slot, uint32_t offset)
{
    Store(blob, slot, offset);
    if (offset)
        blob->pointers.push_back(slot);
}

uint32_t AlignEnd(RecordBlob* blob)
{
    const size_t at = (blob->bytes.size() + kPixelAlignment - 1) & ~(kPixelAlignment - 1);
    blob->bytes.resize(at);
    return static_cast<uint32_t>(at);
}

// What a shader reads from the format's components, as the Xbox's texture had it.
void SetComponents(D3DTexture* texture)
{
    constexpr uint8_t kPlain[4] = {0, 1, 2, 3};
    constexpr uint8_t kGrey[4] = {0, 0, 0, 5};
    constexpr uint8_t kPair[4] = {0, 1, 0, 1};
    const uint8_t* components = kPlain;
    if (texture->format == kDxgiR8Unorm)
        components = kGrey;
    else if (texture->format == kDxgiBc5Unorm || texture->format == kDxgiR8G8Unorm)
        components = kPair;
    std::memcpy(texture->components, components, sizeof(texture->components));
}

bool AddTexture(const InstalledFile& file, std::string_view extension, D3DTexture::Kind kind, uint32_t slices,
                const TextureSlots& slots, RecordBlob* blob)
{
    std::vector<uint8_t> dds;
    DdsHeader header;
    if (!slots.header || !slices || !file.ReadCompanion(extension, &dds) || dds.size() < sizeof(header))
        return false;
    std::memcpy(&header, dds.data(), sizeof(header));

    // A streamed texture's file starts at level 1.
    const uint32_t first = slots.levels - header.levels;
    const uint32_t faces = header.miscFlags & kDdsMiscCube ? kCubeFaces : 1;
    if (header.magic != kDdsMagic || header.fourCc != kDdsFourCcDx10 || first > 1 || !header.levels ||
        slots.levels > UINT8_MAX || slots.width > UINT16_MAX || slots.height > UINT16_MAX || slices > UINT16_MAX ||
        header.width != std::max(slots.width >> first, 1u) || header.height != std::max(slots.height >> first, 1u) ||
        header.arraySize * faces != slices || (faces != 1) != (kind == D3DTexture::Kind::Cube))
        return false;

    D3DTexture texture = {};
    texture.format = header.dxgiFormat;
    texture.width = static_cast<uint16_t>(slots.width);
    texture.height = static_cast<uint16_t>(slots.height);
    texture.depth = static_cast<uint16_t>(slices);
    texture.kind = kind;
    texture.levels = static_cast<uint8_t>(slots.levels);
    SetComponents(&texture);
    const size_t baseBytes = first ? 0 : LevelBytes(texture, 0);
    size_t mipBytes = 0;
    for (uint32_t level = 1; level < slots.levels; ++level)
        mipBytes += LevelBytes(texture, level);
    if (!LevelBytes(texture, 0) || dds.size() != sizeof(header) + (baseBytes + mipBytes) * slices)
        return false;
    texture.size = static_cast<uint32_t>(baseBytes * slices);
    texture.mipSize = static_cast<uint32_t>(mipBytes * slices);

    const uint8_t* const pixels = dds.data() + sizeof(header);
    const auto add = [&](size_t skip, size_t bytes) -> uint32_t {
        if (!bytes)
            return 0;
        const uint32_t at = AlignEnd(blob);
        blob->bytes.resize(at + bytes * slices);
        for (size_t slice = 0; slice < slices; ++slice)
            std::memcpy(blob->bytes.data() + at + slice * bytes,
                        pixels + slice * (baseBytes + mipBytes) + skip, bytes);
        return at;
    };
    const uint32_t base = add(0, baseBytes);
    const uint32_t mips = add(baseBytes, mipBytes);
    Store(blob, slots.header, texture);
    blob->revisions.push_back(slots.header + static_cast<uint32_t>(offsetof(D3DTexture, revision)));
    // The low halves of its two addresses; the block is below 4 GB, so the high ones stay 0.
    StorePointer(blob, slots.header + static_cast<uint32_t>(offsetof(D3DTexture, data)), base);
    StorePointer(blob, slots.header + static_cast<uint32_t>(offsetof(D3DTexture, mips)), mips);
    StorePointer(blob, slots.base, base);
    StorePointer(blob, slots.mips, mips);
    return true;
}
} // namespace

bool AddTextures(const InstalledFile& file, std::string_view name, uint32_t record, RecordBlob* blob)
{
    // The record of a flat texture is shorter than a TextureAsset, but its header comes after it.
    if (record + sizeof(TextureAsset) > blob->bytes.size())
        return false;
    const auto asset = Load<TextureAsset>(*blob, record);
    const auto kind = static_cast<uint32_t>(asset.kind);
    const auto baseSlot = record + static_cast<uint32_t>(offsetof(TextureAsset, baseData));
    const auto mipSlot = record + static_cast<uint32_t>(offsetof(TextureAsset, mipData));
    if (kind != kTextureAnimatedKind)
    {
        const TextureSlots slots = {asset.textureHeader, baseSlot, mipSlot, asset.width, asset.height, asset.levelCount};
        const std::string extension = std::format("{}.dds", name);
        if (kind == kTextureFlatKind)
            return AddTexture(file, extension, D3DTexture::Kind::Flat, 1, slots, blob);
        if (kind == kTextureCubeKind)
            return AddTexture(file, extension, D3DTexture::Kind::Cube, kCubeFaces, slots, blob);
        return kind == kTextureArrayKind &&
               AddTexture(file, extension, D3DTexture::Kind::Array, asset.frameCount, slots, blob);
    }

    if (!asset.frameCount || !asset.textureHeader || !asset.frameBaseData || !asset.frameMipData || !asset.frameWidths || !asset.frameHeights || !asset.frameLevelCounts)
        return false;
    for (uint32_t i = 0; i < asset.frameCount; ++i)
    {
        const uint32_t at = i * static_cast<uint32_t>(sizeof(uint32_t));
        const TextureSlots slots = {Load<uint32_t>(*blob, asset.textureHeader + at), asset.frameBaseData + at, asset.frameMipData + at,
                                    Load<uint32_t>(*blob, asset.frameWidths + at), Load<uint32_t>(*blob, asset.frameHeights + at),
                                    Load<uint32_t>(*blob, asset.frameLevelCounts + at)};
        if (!AddTexture(file, std::format("{}.{}.dds", name, i), D3DTexture::Kind::Flat, 1, slots, blob))
            return false;
    }
    StorePointer(blob, baseSlot, Load<uint32_t>(*blob, asset.frameBaseData));
    StorePointer(blob, mipSlot, Load<uint32_t>(*blob, asset.frameMipData));
    return true;
}
} // namespace assets
