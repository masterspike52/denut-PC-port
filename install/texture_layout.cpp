#include "install/texture_layout.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>

#include "assets/d3d_texture.h"
#include "assets/dds.h"

namespace install
{
namespace
{
constexpr uint32_t kMaxSide = 8192;
constexpr uint32_t kMaxSlices = 512;
constexpr uint32_t kSurfaceBlocks = 32;     // a surface's sides are multiples of it
constexpr uint32_t kLinearPitchBytes = 256; // and a linear one's rows of this too
constexpr uint32_t kTailSideLog = 4;        // the levels from a side of 16 texels down share the tail
constexpr uint32_t kSliceGroup = 4;         // an array's levels below the first have room for a multiple of 4 slices
constexpr uint32_t kCtx1 = 0x1A20017C;

struct Format
{
    uint32_t xbox;
    uint32_t dxgi;
    uint32_t texels; // across and down a block
    uint32_t bytes;  // of a block
};

// Every format the game's textures have. A CTX1 texture becomes plain red and green, as no PC format is like it.
constexpr Format kFormats[] = {
    {0x04900102, kDxgiA8Unorm, 1, 1},
    {0x28000102, kDxgiR8Unorm, 1, 1},
    {0x18280086, kDxgiB8G8R8A8Unorm, 1, 4},
    {0x1A200186, kDxgiR8G8B8A8Unorm, 1, 4},
    {0x1A200152, kDxgiBc1Unorm, 4, 8},
    {0x1A200153, kDxgiBc2Unorm, 4, 16},
    {0x1A200154, kDxgiBc3Unorm, 4, 16},
    {0x1A200171, kDxgiBc5Unorm, 4, 16},
    {kCtx1, kDxgiR8G8Unorm, 4, 8},
};

struct Extent
{
    uint32_t across;
    uint32_t down;
};

uint32_t Align(uint32_t value, uint32_t to)
{
    return (value + to - 1) / to * to;
}

uint32_t Log2Up(uint32_t value)
{
    return static_cast<uint32_t>(std::bit_width(value - 1));
}

// 0x822DC370. Where a block of a tiled surface is, counted in blocks; pitch is the surface's blocks across.
uint32_t TiledOffset(uint32_t x, uint32_t y, uint32_t pitch, uint32_t bytes)
{
    const auto shift = static_cast<uint32_t>(std::countr_zero(bytes));
    const uint32_t low = (((4 * y) & 0x18) + (x & 7)) << shift;
    const uint32_t offset = ((((pitch + 31) >> 5) * (y >> 5) + (x >> 5)) << (shift + 7)) +
                            2 * (((8 * y) & 8) + (low & ~15u)) + ((y & 8) << (shift + 3)) + (low & 15);
    return (4 * (2 * (((16 * y) & 0x100) + (offset & ~0x1FFu)) + (offset & 0x1C0)) +
            ((8 * (((2 * y) & ~15u) + x)) & 0xC0) + (offset & 0x3F)) >> shift;
}

// The memory of a texture without a border, as XGSetTextureHeader's helpers lay it out (0x82255DC0, 0x821D7140).
class Layout
{
public:
    bool Set(const XboxTexture& texture, std::string* why);

    const Format& GetFormat() const { return *format; }
    XboxTextureSize Size() const { return size; }
    // Adds the level's visible blocks, in PC byte order and rows.
    bool Read(uint32_t level, uint32_t slice, std::span<const uint8_t> base, std::span<const uint8_t> mips,
              std::vector<uint8_t>* out, std::string* why) const;
    Extent Texels(uint32_t level) const;
    Extent Blocks(uint32_t level) const;

private:
    Extent Surface(uint32_t level) const;
    uint32_t SurfaceBytes(uint32_t level) const;
    bool TailTexel(uint32_t level, Extent* out) const;

    XboxTexture t;
    const Format* format = nullptr;
    XboxTextureSize size;
    uint32_t logs[2] = {};
    uint32_t tail = 0; // levels from this one on are packed in one surface, which is level 0's when it's 0
    uint32_t mipSlices = 1;
    uint32_t baseSliceBytes = 0;
    uint32_t swap = 0; // the bits that turn a byte's place in a word around
    bool tiled = false;
    bool packed = false;
};

bool Layout::Set(const XboxTexture& texture, std::string* why)
{
    t = texture;
    const auto* const found = std::find_if(std::begin(kFormats), std::end(kFormats),
                                           [&](const Format& known) { return known.xbox == t.format; });
    if (found == std::end(kFormats))
    {
        *why = std::format("the unknown texture format 0x{:08X}", t.format);
        return false;
    }
    format = found;
    if (!t.width || !t.height || t.width > kMaxSide || t.height > kMaxSide || !t.slices || t.slices > kMaxSlices ||
        !t.levels || (t.cube && (t.slices != 6 || t.width != t.height)))
    {
        *why = std::format("a texture of {}x{}x{} with {} levels", t.width, t.height, t.slices, t.levels);
        return false;
    }
    logs[0] = Log2Up(t.width);
    logs[1] = Log2Up(t.height);
    if (t.levels > std::max(logs[0], logs[1]) + 1)
    {
        *why = std::format("{} levels in a texture of {}x{}", t.levels, t.width, t.height);
        return false;
    }
    tiled = (t.format & 0x100) != 0;
    swap = (1u << (t.format >> 6 & 3)) - 1; // the format has 0 for bytes, 1 for 16-bit words and 2 for 32-bit ones
    packed = t.levels > 1;
    const uint32_t shorter = std::min(logs[0], logs[1]);
    tail = !packed ? t.levels : shorter > kTailSideLog ? shorter - kTailSideLog : 0;
    mipSlices = t.cube ? t.slices : t.slices > 1 ? Align(t.slices, kSliceGroup) : 1;

    const Extent top = Surface(0);
    const uint32_t bytes = top.across * top.down * format->bytes;
    baseSliceBytes = tiled || t.slices > 1 ? Align(bytes, kXboxTexturePage) : bytes;
    uint64_t base = uint64_t{baseSliceBytes} * t.slices;
    uint64_t mips = 0;
    for (uint32_t level = 1; level <= std::min(t.levels - 1, tail); ++level)
        mips += uint64_t{SurfaceBytes(level)} * mipSlices;
    if (base + mips > INT32_MAX)
    {
        *why = "a texture that's too large";
        return false;
    }
    size = {static_cast<uint32_t>(base), static_cast<uint32_t>(mips)};
    return true;
}

Extent Layout::Texels(uint32_t level) const
{
    return {std::max(t.width >> level, 1u), std::max(t.height >> level, 1u)};
}

Extent Layout::Blocks(uint32_t level) const
{
    const Extent texels = Texels(level);
    return {Align(texels.across, format->texels) / format->texels, Align(texels.down, format->texels) / format->texels};
}

// The blocks across and down the memory a level is in, which is the tail's for every level packed there.
Extent Layout::Surface(uint32_t level) const
{
    level = std::min(level, tail);
    Extent texels = {t.width, t.height};
    if (level || (packed && std::min(logs[0], logs[1]) <= kTailSideLog))
        texels = {std::max((1u << logs[0]) >> level, 1u), std::max((1u << logs[1]) >> level, 1u)};
    const uint32_t across = tiled ? kSurfaceBlocks : std::max(kSurfaceBlocks, kLinearPitchBytes / format->bytes);
    const uint32_t down = tiled || packed || t.slices > 1 ? kSurfaceBlocks : 1;
    return {Align(Align(texels.across, format->texels) / format->texels, across),
            Align(Align(texels.down, format->texels) / format->texels, down)};
}

uint32_t Layout::SurfaceBytes(uint32_t level) const
{
    const Extent surface = Surface(level);
    return Align(surface.across * surface.down * format->bytes, kXboxTexturePage);
}

// 0x8263DD48. Where a level starts in the tail; false for one that's on another slice of it, as only volumes have.
bool Layout::TailTexel(uint32_t level, Extent* out) const
{
    *out = {0, 0};
    if (!packed || level < tail)
        return true;
    const uint32_t index = level - tail;
    const uint32_t across = logs[0] - std::min(logs[0], tail);
    const uint32_t down = logs[1] - std::min(logs[1], tail);
    const bool wide = down < across;
    uint32_t& along = wide ? out->down : out->across;
    uint32_t& other = wide ? out->across : out->down;
    if (index < 3)
    {
        along = 16u >> index;
        return true;
    }
    other = (1u << (wide ? across : down)) >> (index - 2);
    return other >= 4;
}

bool Layout::Read(uint32_t level, uint32_t slice, std::span<const uint8_t> base, std::span<const uint8_t> mips,
                  std::vector<uint8_t>* out, std::string* why) const
{
    const uint32_t surfaceLevel = std::min(level, tail);
    const std::span<const uint8_t> data = surfaceLevel ? mips : base;
    size_t start = size_t{baseSliceBytes} * slice;
    if (surfaceLevel)
    {
        start = size_t{SurfaceBytes(surfaceLevel)} * slice;
        for (uint32_t i = 1; i < surfaceLevel; ++i)
            start += size_t{SurfaceBytes(i)} * mipSlices;
    }
    Extent first;
    if (!TailTexel(level, &first))
    {
        *why = std::format("level {} is on another slice of its tail", level);
        return false;
    }
    first = {first.across / format->texels, first.down / format->texels};

    const Extent blocks = Blocks(level);
    const uint32_t pitch = Surface(level).across;
    const uint32_t surfaceBytes = SurfaceBytes(level);
    size_t to = out->size();
    out->resize(to + size_t{blocks.across} * blocks.down * format->bytes);
    for (uint32_t y = first.down; y < first.down + blocks.down; ++y)
    {
        for (uint32_t x = first.across; x < first.across + blocks.across; ++x)
        {
            const uint32_t block = tiled ? TiledOffset(x, y, pitch, format->bytes) : y * pitch + x;
            const size_t from = size_t{block} * format->bytes;
            if (from + format->bytes > surfaceBytes || start + from + format->bytes > data.size())
            {
                *why = std::format("level {} runs past its data", level);
                return false;
            }
            for (uint32_t i = 0; i < format->bytes; ++i)
                (*out)[to++] = data[start + from + (i ^ swap)];
        }
    }
    return true;
}

// 0x827E6110. A block is two colours of green then red, and two bits a texel that pick one or a third between them.
void DecodeCtx1(std::span<const uint8_t> blocks, uint32_t pitch, Extent texels, std::vector<uint8_t>* out)
{
    size_t to = out->size();
    out->resize(to + size_t{texels.across} * texels.down * 2);
    for (uint32_t y = 0; y < texels.down; ++y)
    {
        for (uint32_t x = 0; x < texels.across; ++x)
        {
            const uint8_t* const block = &blocks[(size_t{y / 4} * pitch + x / 4) * 8];
            const uint32_t index = block[4 + y % 4] >> (2 * (x % 4)) & 3;
            for (const uint32_t channel : {1u, 0u})
            {
                const uint32_t a = block[channel];
                const uint32_t b = block[2 + channel];
                const uint32_t colors[4] = {a, b, (2 * a + b + 1) / 3, (a + 2 * b + 1) / 3};
                (*out)[to++] = static_cast<uint8_t>(colors[index]);
            }
        }
    }
}
} // namespace

bool MeasureTexture(const XboxTexture& texture, XboxTextureSize* out, std::string* why)
{
    Layout layout;
    if (!layout.Set(texture, why))
        return false;
    *out = layout.Size();
    return true;
}

bool ConvertTexture(const XboxTexture& texture, std::span<const uint8_t> base, std::span<const uint8_t> mips,
                    std::vector<uint8_t>* dds, std::string* why)
{
    Layout layout;
    if (!layout.Set(texture, why))
        return false;
    const uint32_t first = base.empty() ? 1 : 0;
    if (first && !layout.Size().mips)
    {
        *why = "a texture without its data";
        return false;
    }

    dds->assign(sizeof(assets::DdsHeader), 0);
    std::vector<uint8_t> blocks;
    for (uint32_t slice = 0; slice < texture.slices; ++slice)
    {
        for (uint32_t level = first; level < texture.levels; ++level)
        {
            if (texture.format != kCtx1)
            {
                if (!layout.Read(level, slice, base, mips, dds, why))
                    return false;
                continue;
            }
            blocks.clear();
            if (!layout.Read(level, slice, base, mips, &blocks, why))
                return false;
            DecodeCtx1(blocks, layout.Blocks(level).across, layout.Texels(level), dds);
        }
    }

    const Extent top = layout.Texels(first);
    const uint32_t dxgi = layout.GetFormat().dxgi;
    uint32_t texels = 0;
    uint32_t bytes = 0;
    if (!DxgiBlock(dxgi, &texels, &bytes))
    {
        *why = "a texture format without a size";
        return false;
    }
    const bool hasBlocks = texels > 1;
    const uint32_t row = Align(top.across, texels) / texels * bytes;
    assets::DdsHeader header = {};
    header.magic = assets::kDdsMagic;
    header.size = assets::kDdsHeaderBytes;
    header.flags = assets::kDdsNeeded | (hasBlocks ? assets::kDdsLinearSize : assets::kDdsPitch);
    header.height = top.down;
    header.width = top.across;
    header.pitch = hasBlocks ? row * (Align(top.down, texels) / texels) : row;
    header.levels = texture.levels - first;
    header.formatSize = assets::kDdsFormatBytes;
    header.formatFlags = assets::kDdsFormatFourCc;
    header.fourCc = assets::kDdsFourCcDx10;
    header.caps = assets::kDdsCapsTexture;
    if (header.levels > 1)
    {
        header.flags |= assets::kDdsMipCount;
        header.caps |= assets::kDdsCapsMips;
    }
    if (texture.cube)
    {
        header.caps |= assets::kDdsCapsComplex;
        header.caps2 = assets::kDdsCaps2Cube;
        header.miscFlags = assets::kDdsMiscCube;
    }
    header.dxgiFormat = dxgi;
    header.dimension = assets::kDdsDimension2d;
    header.arraySize = texture.cube ? 1 : texture.slices;
    std::memcpy(dds->data(), &header, sizeof(header));
    return true;
}
} // namespace install
