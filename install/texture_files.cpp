#include "install/texture_files.h"

#include <format>

#include "assets/types/texture_record.h"
#include "install/big_endian.h"
#include "install/texture_layout.h"

namespace install
{
namespace
{
using Target = assets::RecordSource::Target;

constexpr uint32_t kFormatAt = 0x18;
constexpr uint32_t kKindAt = 0x1C;
constexpr uint32_t kWidthAt = 0x24;
constexpr uint32_t kHeightAt = 0x26;
constexpr uint32_t kBaseAt = 0x28;
constexpr uint32_t kMipsAt = 0x2C;
constexpr uint32_t kLevelsAt = 0x30;
constexpr uint32_t kFlatRecordBytes = 0x3C;
constexpr uint32_t kFramesAt = 0x38;
constexpr uint32_t kFrameBasesAt = 0x3C;
constexpr uint32_t kFrameMipsAt = 0x40;
constexpr uint32_t kFrameWidthsAt = 0x44;
constexpr uint32_t kFrameHeightsAt = 0x48;
constexpr uint32_t kFrameLevelsAt = 0x4C;
constexpr uint32_t kMipsFollow = 0xFFFFFFFF; // a mip offset: they come after the base, from the next whole page on
constexpr uint32_t kCubeFaces = 6;
constexpr uint32_t kMostFrames = 4096;

bool Word(const assets::RecordSource& source, Target at, uint32_t* out)
{
    const auto data = source.Region(at.region);
    if (at.offset > data.size() || data.size() - at.offset < sizeof(uint32_t))
        return false;
    *out = BigU32(&data[at.offset]);
    return true;
}

// Converts one texture, whose pixels are where the pointer at base leads. A mip pointer to the same place means that
// its top level is in another asset, if it has mips of its own.
bool ConvertOne(const assets::RecordSource& source, const XboxTexture& texture, Target baseSlot, Target mipSlot,
                std::string extension, std::vector<Output>* out, TexturePixels* pixels, std::string* why)
{
    Target base;
    Target mips;
    uint32_t mipOffset = 0;
    if (!source.Pointer(baseSlot.region, baseSlot.offset, &base) || !Word(source, mipSlot, &mipOffset))
    {
        *why = "a texture without pixels";
        return false;
    }
    const bool mipsOnly = source.Pointer(mipSlot.region, mipSlot.offset, &mips);
    XboxTextureSize size;
    if (!MeasureTexture(texture, &size, why))
        return false;
    // In a texture whose levels are all in its base the pointer means nothing: some lead to another texture there.
    if (mipsOnly ? size.mips && (mips.region != base.region || mips.offset != base.offset) : mipOffset != kMipsFollow)
    {
        *why = "a texture with its mips in an unknown place";
        return false;
    }

    const bool withBase = !mipsOnly || !size.mips;
    const uint32_t mipsAt = !withBase ? 0
                            : size.mips ? (size.base + kXboxTexturePage - 1) / kXboxTexturePage * kXboxTexturePage
                                        : size.base;
    const auto data = source.Region(base.region);
    *pixels = {base.region, base.offset, mipsAt + size.mips};
    if (base.offset > data.size() || data.size() - base.offset < pixels->size)
    {
        *why = "a texture whose pixels run past their section";
        return false;
    }
    const auto own = data.subspan(base.offset, pixels->size);
    std::vector<uint8_t> dds;
    if (!ConvertTexture(texture, withBase ? own.first(size.base) : own.first(0), own.subspan(mipsAt), &dds, why))
        return false;
    out->push_back({std::move(extension), std::move(dds)});
    return true;
}
} // namespace

bool ConvertTextureFiles(const assets::RecordSource& source, Target record, std::string_view name,
                         std::vector<Output>* out, TexturePixels* pixels, std::string* why)
{
    const auto data = source.Region(record.region);
    if (record.offset > data.size() || data.size() - record.offset < kFlatRecordBytes)
    {
        *why = "a cut short texture record";
        return false;
    }
    const uint8_t* const bytes = &data[record.offset];
    const auto field = [&](uint32_t at) { return Target{record.region, record.offset + at}; };
    const uint32_t kind = BigU32(bytes + kKindAt);
    const uint32_t frames = BigU32(bytes + kFramesAt);

    XboxTexture texture;
    texture.format = BigU32(bytes + kFormatAt);
    texture.width = BigU16(bytes + kWidthAt);
    texture.height = BigU16(bytes + kHeightAt);
    texture.levels = bytes[kLevelsAt];
    if (kind == assets::kTextureFlatKind || kind == assets::kTextureCubeKind || kind == assets::kTextureArrayKind)
    {
        texture.cube = kind == assets::kTextureCubeKind;
        texture.slices = texture.cube ? kCubeFaces : kind == assets::kTextureArrayKind ? frames : 1;
        return ConvertOne(source, texture, field(kBaseAt), field(kMipsAt), std::format("{}.dds", name), out, pixels,
                          why);
    }
    if (kind != assets::kTextureAnimatedKind || !frames || frames > kMostFrames)
    {
        *why = std::format("a texture of kind {} with {} frames", kind, frames);
        return false;
    }

    Target lists[5];
    constexpr uint32_t kListsAt[5] = {kFrameBasesAt, kFrameMipsAt, kFrameWidthsAt, kFrameHeightsAt, kFrameLevelsAt};
    for (uint32_t i = 0; i < 5; ++i)
    {
        if (!source.Pointer(record.region, record.offset + kListsAt[i], &lists[i]))
        {
            *why = "an animated texture without one of its lists";
            return false;
        }
    }
    const XboxTexture first = texture;
    for (uint32_t i = 0; i < frames; ++i)
    {
        const auto at = [&](uint32_t list) { return Target{lists[list].region, lists[list].offset + i * 4}; };
        TexturePixels own;
        if (!Word(source, at(2), &texture.width) || !Word(source, at(3), &texture.height) ||
            !Word(source, at(4), &texture.levels))
        {
            *why = "a cut short list of frames";
            return false;
        }
        if (!i && (texture.width != first.width || texture.height != first.height || texture.levels != first.levels))
        {
            *why = "an animated texture whose size isn't its first frame's";
            return false;
        }
        if (!ConvertOne(source, texture, at(0), at(1), std::format("{}.{}.dds", name, i), out, &own, why))
            return false;
        if (!i)
        {
            *pixels = own;
        }
        else if (own.region != pixels->region || own.offset != pixels->offset + pixels->size)
        {
            *why = "an animated texture whose frames don't follow each other";
            return false;
        }
        else
        {
            pixels->size += own.size;
        }
    }
    Target base;
    if (!source.Pointer(record.region, record.offset + kBaseAt, &base) || base.region != pixels->region ||
        base.offset != pixels->offset)
    {
        *why = "an animated texture that doesn't start with its first frame";
        return false;
    }
    return true;
}
} // namespace install
