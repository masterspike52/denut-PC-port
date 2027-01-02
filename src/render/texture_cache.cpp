#include "render/texture_cache.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>
#include <set>
#include <utility>

#include "assets/asset_data.h"
#include "render/formats.h"
#include "render/texture_average.h"
#include "render/texture_memory.h"

namespace render
{
namespace
{
constexpr uint64_t kSweepFrames = 60;
constexpr uint64_t kAssetFrames = 600; // unused for so long, an image goes
constexpr uint64_t kMemoryFrames = 300;
constexpr size_t kMostReads = 3;
constexpr uint32_t kBlockEdge = 4;

uint32_t LevelEdge(uint32_t edge, uint32_t level)
{
    return std::max(edge >> level, 1u);
}

uint32_t AddressOf(const uint8_t* data)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
}

TextureKind KindOf(const D3DTexture& texture, bool line)
{
    if (line)
        return TextureKind::Line;
    switch (texture.kind)
    {
    case D3DTexture::Kind::Volume:
        return TextureKind::Volume;
    case D3DTexture::Kind::Cube:
        return TextureKind::Cube;
    case D3DTexture::Kind::Array:
        return TextureKind::Array;
    default:
        return TextureKind::Flat;
    }
}

bool CanShow(TextureKind kind, ViewKind view)
{
    switch (view)
    {
    case ViewKind::Volume:
        return kind == TextureKind::Volume;
    case ViewKind::Cube:
        return kind == TextureKind::Cube;
    default:
        return kind != TextureKind::Volume;
    }
}

// Direct3D wants whole blocks in the first level.
TextureDesc DescOf(const D3DTexture& texture, bool line, uint32_t firstLevel, uint32_t levels, uint32_t blockEdge)
{
    const auto edge = [&](uint32_t size)
    { return (LevelEdge(size, firstLevel) + blockEdge - 1) / blockEdge * blockEdge; };
    TextureDesc desc{};
    desc.format = texture.format;
    desc.kind = KindOf(texture, line);
    desc.width = edge(texture.width);
    desc.height = line ? 1 : edge(texture.height);
    desc.depth = desc.kind == TextureKind::Volume ? LevelEdge(texture.depth, firstLevel) : texture.depth;
    desc.levels = levels;
    desc.samples = 1;
    return desc;
}

uint32_t SliceCount(const TextureDesc& desc)
{
    return desc.kind == TextureKind::Volume ? 1 : desc.depth;
}
} // namespace

TextureCache::Key TextureCache::KeyOf(const D3DTexture& texture, bool line)
{
    Key key{};
    key.address = AddressOf(texture.data);
    key.mipAddress = texture.levels > 1 ? AddressOf(texture.mips) : 0;
    key.format = texture.format;
    key.pitch = texture.pitch;
    key.width = texture.width;
    key.height = texture.height;
    key.depth = texture.depth;
    key.kind = static_cast<uint8_t>(KindOf(texture, line));
    key.levels = texture.levels;
    return key;
}

// m_regions is a map, so the reference stays good while others are added.
TextureCache::Region& TextureCache::RegionAt(uint32_t address)
{
    Region& region = m_regions[address];
    if (!region.stamp)
        region.stamp = ++m_stamp;
    return region;
}

TextureCache::MemoryImage* TextureCache::FindMemoryImage(const D3DTexture& texture, bool line)
{
    if (!texture.data || !texture.format || !texture.width || !texture.height || !texture.levels)
        return nullptr;
    // Nearly every draw of a pass reads the same few, such as the shadows, so each thread keeps those of its run.
    struct Recent
    {
        uint64_t run = 0;
        Key key{};
        MemoryImage* image = nullptr;
    };
    thread_local Recent recents[8];

    const Key key = KeyOf(texture, line);
    Recent& recent = recents[(key.address >> 12) % std::size(recents)];
    if (m_sharing.isOn && recent.run == m_sharing.run && recent.key == key)
        return recent.image;
    if (MemoryImage* const found = m_images.Find(key))
    {
        Touch(found->frame, m_frame);
        if (m_sharing.isOn)
            recent = {m_sharing.run, key, found};
        return found;
    }
    const std::lock_guard lock(m_sharing.mutex);
    if (MemoryImage* const added = m_images.FindAdded(key))
        return added;
    FormatInfo format = {};
    if (!GetFormatInfo(texture.d3dFormat, &format))
        return nullptr;
    MemoryImage image;
    image.header = texture;
    image.desc = DescOf(texture, line, 0, texture.levels, format.blockWidth);
    image.desc.target = image.desc.kind == TextureKind::Flat && format.blockWidth == 1 &&
                        m_backend.CanDrawTo(image.desc.format); // not every GPU can to the font's B4G4R4A4
    if (!m_allowance.Use([&] { image.texture = m_backend.CreateTexture(image.desc); }) ||
        image.texture == TextureId::None)
        return nullptr;
    image.stamps.assign(size_t{SliceCount(image.desc)} * image.desc.levels, 0);
    image.frame = m_frame;
    return &m_images.Add(key, std::move(image));
}

bool TextureCache::IsLent(MemoryImage& image)
{
    return std::atomic_ref(image.loan.surface).load(std::memory_order_acquire) != TextureId::None;
}

void TextureCache::DropLoan(MemoryImage& image)
{
    if (!IsLent(image))
        return;
    std::atomic_ref(image.loan.surface).store(TextureId::None, std::memory_order_release);
    std::erase(m_lent, &image);
}

TextureId TextureCache::Own(MemoryImage& image)
{
    const Loan loan = image.loan;
    if (loan.surface == TextureId::None)
        return image.texture;
    DropLoan(image);
    if (loan.kind == LoanKind::Same)
        m_backend.CopyTexture(image.texture, 0, 0, 0, 0, loan.surface, 0, 0,
                              {0, 0, static_cast<int32_t>(image.desc.width), static_cast<int32_t>(image.desc.height)});
    else
        m_ender->MakeCopy(loan, image.texture, image.desc);
    return image.texture;
}

// Whether nothing else has been put in its memory since.
bool TextureCache::IsCurrent(const MemoryImage& image) const
{
    TextureLevel layout = {};
    if (!GetTextureLevel(image.header, 0, 0, &layout))
        return false;
    const auto region = m_regions.find(AddressOf(layout.data));
    return region != m_regions.end() && region->second.stamp == image.stamps.front();
}

bool TextureCache::Lend(const D3DTexture& texture, const Loan& loan, const TextureDesc& surface)
{
    MemoryImage* const image = texture.d3dFormat ? FindMemoryImage(texture, false) : nullptr;
    if (!image || image->isKept)
        return false;
    const TextureDesc& desc = image->desc;
    const bool isColour = loan.kind == LoanKind::Same || loan.kind == LoanKind::Average;
    if (desc.kind != TextureKind::Flat || !desc.target || desc.levels != 1 || desc.width != surface.width ||
        desc.height != surface.height || (isColour && desc.format != surface.format))
        return false;
    DropLoan(*image);
    image->loan = loan;
    image->isRare = loan.isRare;
    if (loan.isRare)
        image->unread = std::min(image->unread + 1, kUnreadBefore);
    m_lent.push_back(image);
    return true;
}

void TextureCache::NoteRead(MemoryImage& image)
{
    if (image.isRare)
        std::atomic_ref(image.unread).store(0, std::memory_order_relaxed);
}

Loan TextureCache::LoanOf(const D3DTexture& texture)
{
    MemoryImage* const image = texture.d3dFormat ? FindMemoryImage(texture, false) : nullptr;
    if (!image || !IsLent(*image))
        return {};
    const std::lock_guard lock(m_sharing.mutex);
    return !image->loan.isLate && IsCurrent(*image) ? image->loan : Loan{};
}

void TextureCache::Relend(const D3DTexture& texture, TextureId surface)
{
    const Loan lent = LoanOf(texture);
    if (lent.surface != TextureId::None && lent.kind == LoanKind::Depth)
    {
        Loan& loan = FindMemoryImage(texture, false)->loan;
        loan.surface = surface;
        loan.samples = 1;
    }
}

void TextureCache::Settle(TextureId surface, bool isGone)
{
    for (size_t i = m_lent.size(); i-- > 0;)
    {
        MemoryImage& image = *m_lent[i];
        Loan& loan = image.loan;
        if (loan.surface != surface)
            continue;
        loan.isLate |= loan.isRare && image.unread == kUnreadBefore;
        if (loan.isBrief || (loan.isLate && isGone) || !IsCurrent(image))
            DropLoan(image);
        else if (!loan.isLate)
            Own(image);
    }
}

TextureId TextureCache::Trade(TextureId surface, const TextureDesc& desc)
{
    const auto found = std::find_if(m_lent.begin(), m_lent.end(),
                                    [&](const MemoryImage* image)
                                    {
                                        const Loan& loan = image->loan;
                                        return loan.surface == surface && loan.kind == LoanKind::Same && !loan.isLate &&
                                               image->desc == desc && IsCurrent(*image);
                                    });
    if (found == m_lent.end())
    {
        Settle(surface, true);
        return surface;
    }
    MemoryImage& image = **found;
    DropLoan(image);
    Settle(surface, true);
    return std::exchange(image.texture, surface);
}

// Blocks past the level's own, which rounding its first level up makes, repeat the last ones.
void TextureCache::Upload(const D3DTexture& texture, const TextureDesc& desc, TextureId id, uint32_t slice,
                          uint32_t level, uint32_t idLevel)
{
    TextureLevel from = {};
    if (!GetTextureLevel(texture, slice, level, &from))
        return;
    FormatInfo format = {};
    if (!GetFormatInfo(TextureFormatOf(texture), &format))
        return;
    const uint32_t columns = (LevelEdge(desc.width, idLevel) + format.blockWidth - 1) / format.blockWidth;
    const uint32_t rows = (LevelEdge(desc.height, idLevel) + format.blockHeight - 1) / format.blockHeight;
    const uint32_t rowBytes = columns * format.bytesPerBlock;
    const uint32_t slicePitch = from.slicePitch ? from.slicePitch : from.rowPitch * from.rows;
    if (rowBytes <= from.rowBytes && rows <= from.rows)
    {
        m_backend.WriteTexture(id, slice, idLevel, from.data, from.rowPitch, slicePitch);
        return;
    }

    m_padded.resize(size_t{rowBytes} * rows * from.depth);
    uint8_t* out = m_padded.data();
    for (uint32_t z = 0; z < from.depth; ++z)
    {
        for (uint32_t y = 0; y < rows; ++y)
        {
            const uint8_t* const row =
                from.data + size_t{slicePitch} * z + size_t{from.rowPitch} * std::min(y, from.rows - 1);
            for (uint32_t x = 0; x < rowBytes; x += format.bytesPerBlock)
                std::memcpy(out + x, row + std::min(x, from.rowBytes - format.bytesPerBlock), format.bytesPerBlock);
            out += rowBytes;
        }
    }
    m_backend.WriteTexture(id, slice, idLevel, m_padded.data(), rowBytes, rowBytes * rows);
}

void TextureCache::Update(MemoryImage& image, uint32_t slice, uint32_t level)
{
    TextureLevel layout = {};
    if (!GetTextureLevel(image.header, slice, level, &layout))
        return;
    Region& region = RegionAt(AddressOf(layout.data));
    uint64_t& stamp = image.stamps[size_t{slice} * image.desc.levels + level];
    if (stamp == region.stamp)
        return;
    stamp = region.stamp;
    DropLoan(image);
    image.isRare = false;

    const uint32_t width = LevelEdge(image.desc.width, level);
    const uint32_t height = LevelEdge(image.desc.height, level);
    bool sameLayout = region.inMemory || region.sources.empty();
    for (const Source& source : region.sources)
    {
        MemoryImage* const found = m_images.Find(source.key);
        if (!found)
            continue;
        const TextureDesc& from = found->desc;
        sameLayout |= source.key.pitch == image.header.pitch && source.level == level;
        if (from.format != image.desc.format || from.kind == TextureKind::Volume ||
            image.desc.kind == TextureKind::Volume || LevelEdge(from.width, source.level) != width ||
            LevelEdge(from.height, source.level) != height)
            continue;
        if ((from.kind == TextureKind::Line) != (image.desc.kind == TextureKind::Line))
            continue;
        const Rect whole{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
        NoteRead(*found);
        m_backend.CopyTexture(image.texture, slice, level, 0, 0, Own(*found), source.slice, source.level, whole);
        return;
    }
    // Scratch memory that something else was drawn to since: this image isn't read before it's drawn anew.
    if (!sameLayout)
        return;
    Fetch(region, false);
    Upload(image.header, image.desc, image.texture, slice, level, level);
}

TextureCache::Image TextureCache::MakeAssetImage(const D3DTexture& texture, bool line)
{
    uint32_t edge = 0;
    uint32_t bytes = 0;
    if (!texture.width || !texture.levels || !DxgiBlock(texture.format, &edge, &bytes))
        return {};
    const uint32_t first = texture.data ? 0 : 1;
    const uint32_t end = texture.mips ? texture.levels : 1;
    if (first >= end)
        return {};
    const TextureDesc desc = DescOf(texture, line, first, end - first, edge);
    const Image image{m_backend.CreateTexture(desc), first, desc.levels};
    if (image.texture == TextureId::None)
        return image;
    const assets::AssetDataUse data(texture.data);
    const assets::AssetDataUse mips(texture.mips);
    for (uint32_t slice = 0; slice < SliceCount(desc); ++slice)
    {
        for (uint32_t level = first; level < end; ++level)
            Upload(texture, desc, image.texture, slice, level, level - first);
    }
    TextureAverage_Of(texture); // as long as it's there
    return image;
}

// The lower levels of a streamed texture are another asset's, which stay: they're copied again each time that the first
// one comes. So does one that's still to get them.
bool TextureCache::GiveUpMemory(const D3DTexture& texture)
{
    if (!texture.data || (texture.levels > 1 && !texture.mips) || !assets::AssetData_GiveUp(texture.data, texture.size))
        return false;
    constexpr uint32_t kMostBetween = 16;
    if (AddressOf(texture.mips) - (AddressOf(texture.data) + texture.size) < kMostBetween) // its own, right after
        assets::AssetData_GiveUp(texture.mips, texture.mipSize);
    return true;
}

TextureCache::Image TextureCache::Find(const D3DTexture& texture, ViewKind view, bool isKept)
{
    const bool line = view == ViewKind::Line;
    if (!CanShow(KindOf(texture, line), view))
        return {};
    if (!texture.d3dFormat)
    {
        if (!texture.revision)
            return {};
        const uint64_t key = uint64_t{texture.revision} << 1 | (line ? 1 : 0);
        if (AssetImage* const found = m_assets.Find(key))
        {
            Touch(found->frame, m_frame);
            return found->image;
        }
        const std::lock_guard lock(m_sharing.mutex);
        AssetImage* added = m_assets.FindAdded(key);
        if (added)
            return added->image;
        if (!m_allowance.Use([&] { added = &m_assets.Add(key, {MakeAssetImage(texture, line), m_frame}); }))
            return {};
        added->isOnlyCopy = added->image.texture != TextureId::None && GiveUpMemory(texture);
        if (added->isOnlyCopy)
            m_onlyCopies.emplace(AddressOf(texture.data), key);
        return added->image;
    }

    MemoryImage* const image = FindMemoryImage(texture, line);
    if (!image)
        return {};
    const std::atomic_ref<uint64_t> checked(image->checked);
    if (checked.load(std::memory_order_acquire) != m_changes)
    {
        const std::lock_guard lock(m_sharing.mutex);
        const bool isLate = checked.load(std::memory_order_relaxed) != m_changes;
        for (uint32_t slice = 0; isLate && slice < SliceCount(image->desc); ++slice)
        {
            for (uint32_t level = 0; level < image->desc.levels; ++level)
                Update(*image, slice, level);
        }
        checked.store(m_changes, std::memory_order_release);
    }
    NoteRead(*image);
    if (isKept || IsLent(*image))
    {
        const std::lock_guard lock(m_sharing.mutex);
        image->isKept |= isKept;
        // A single sample is as good as the texture; the rest is only copied now that it's read.
        const Loan& loan = image->loan;
        const bool isInPlace = loan.kind == LoanKind::Same || (loan.kind == LoanKind::Depth && loan.samples == 1);
        if (!image->isKept && isInPlace && !loan.isLate && IsLent(*image))
            return {loan.surface, 0, 1};
        Own(*image);
    }
    return {image->texture, 0, image->desc.levels};
}

bool TextureCache::FindPlace(const D3DTexture& texture, uint32_t slice, uint32_t level, bool keep, Place* place)
{
    MemoryImage* const image = texture.d3dFormat ? FindMemoryImage(texture, false) : nullptr;
    if (!image || level >= image->desc.levels || slice >= image->desc.depth)
        return false;
    if (keep)
    {
        Update(*image, image->desc.kind == TextureKind::Volume ? 0 : slice, level);
        Own(*image);
    }
    DropLoan(*image);
    image->isRare = false;
    *place = {image->texture, slice, level, image->desc};
    return true;
}

void TextureCache::DropReads(Region& region)
{
    for (const ReadId read : region.reads)
        m_backend.DropRead(read);
    region.reads.clear();
}

void TextureCache::Drawn(std::span<const D3DTexture> textures, uint32_t slice, uint32_t level)
{
    TextureLevel layout = {};
    if (textures.empty() || !GetTextureLevel(textures.front(), slice, level, &layout))
        return;
    Region& region = RegionAt(AddressOf(layout.data));
    region.stamp = ++m_stamp;
    region.sources.clear();
    region.inMemory = false;
    ++m_changes;
    for (const D3DTexture& texture : textures)
    {
        const Key key = KeyOf(texture, false);
        MemoryImage* const found = m_images.Find(key);
        if (!found)
            continue;
        MemoryImage& image = *found;
        const uint32_t stampSlice = image.desc.kind == TextureKind::Volume ? 0 : slice;
        image.stamps[size_t{stampSlice} * image.desc.levels + level] = region.stamp;
        region.sources.push_back({key, slice, level});
    }

    if (!region.readOften || region.sources.empty() || level || slice)
        return;
    if (region.reads.size() >= kMostReads)
        Fetch(region, true);
    if (region.reads.size() < kMostReads)
    {
        const ReadId read = m_backend.BeginReadTexture(Own(*m_images.Find(region.sources.front().key)));
        if (read != ReadId::None)
            region.reads.push_back(read);
    }
}

void TextureCache::Written(const D3DTexture& texture, uint32_t slice, uint32_t level)
{
    TextureLevel layout = {};
    if (texture.kind == D3DTexture::Kind::Volume)
        slice = 0; // its slices go to the GPU together
    if (!GetTextureLevel(texture, slice, level, &layout))
        return;
    Region& region = RegionAt(AddressOf(layout.data));
    DropReads(region);
    region.stamp = ++m_stamp;
    region.sources.clear();
    region.inMemory = true;
    region.hasRecent = false;
    ++m_changes;
}

// Memory gets the contents as the first source has them, in its layout.
void TextureCache::Fetch(Region& region, bool recent)
{
    if (region.inMemory || region.sources.empty())
        return;
    const Source& source = region.sources.front();
    MemoryImage* const found = m_images.Find(source.key);
    TextureLevel layout = {};
    if (!found || !GetTextureLevel(found->header, source.slice, source.level, &layout))
        return;
    if (recent)
    {
        while (!region.reads.empty())
        {
            const ReadState state =
                m_backend.FinishRead(region.reads.front(), !region.hasRecent, layout.data, layout.rowPitch);
            if (state == ReadState::Pending)
                break;
            region.reads.pop_front();
            region.hasRecent |= state == ReadState::Done;
        }
        if (region.hasRecent)
            return;
    }
    DropReads(region);
    region.inMemory =
        m_backend.ReadTexture(Own(*found), source.slice, source.level, layout.data, layout.rowPitch);
}

void TextureCache::ReadBack(const D3DTexture& texture, uint32_t slice, uint32_t level, bool recent)
{
    TextureLevel layout = {};
    if (!GetTextureLevel(texture, slice, level, &layout))
        return;
    const auto found = m_regions.find(AddressOf(layout.data));
    if (found == m_regions.end())
        return;
    found->second.readOften |= recent;
    Fetch(found->second, recent);
}

void TextureCache::Forget(uint32_t address, uint32_t size)
{
    auto region = m_regions.lower_bound(address);
    while (region != m_regions.end() && region->first - address < size)
    {
        DropReads(region->second);
        region = m_regions.erase(region);
        ++m_changes;
    }
    auto copy = m_onlyCopies.lower_bound(address);
    while (copy != m_onlyCopies.end() && copy->first - address < size)
    {
        if (AssetImage* const image = m_assets.Find(copy->second))
            image->isFreed = true;
        copy = m_onlyCopies.erase(copy);
    }
}

void TextureCache::EndSharing()
{
    m_images.EndSharing();
    m_assets.EndSharing();
}

void TextureCache::EndFrame(bool ages)
{
    if (!ages || ++m_frame % kSweepFrames)
        return;
    m_assets.All().EraseIf(
        [&](const auto& entry)
        {
            const AssetImage& image = entry.second;
            if (!image.isFreed && (image.isOnlyCopy || m_frame - image.frame < kAssetFrames))
                return false;
            m_backend.DestroyTexture(image.image.texture);
            ++m_drops;
            return true;
        });
    std::set<Key> needed;
    for (const auto& [address, region] : m_regions)
    {
        if (region.inMemory)
            continue;
        for (const Source& source : region.sources)
            needed.insert(source.key);
    }
    std::erase_if(m_images.All(),
                  [&](auto& entry)
                  {
                      if (m_frame - entry.second.frame < kMemoryFrames || needed.contains(entry.first))
                          return false;
                      DropLoan(entry.second);
                      m_backend.DestroyTexture(entry.second.texture);
                      ++m_drops;
                      return true;
                  });
}
} // namespace render
