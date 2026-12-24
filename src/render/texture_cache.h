#pragma once

#include <compare>
#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <vector>

#include "assets/d3d_texture.h"
#include "render/backend.h"
#include "render/copy_allowance.h"
#include "render/flat_map.h"
#include "render/sharing.h"

namespace render
{
// The GPU's copies of the game's textures. A loader's never change under one revision. The others are only an address
// and a layout: several can share memory, whose newest contents may be on either side and are copied over when needed.
class TextureCache
{
public:
    TextureCache(Backend& backend, CopyAllowance& allowance, Sharing& sharing)
        : m_backend(backend), m_allowance(allowance), m_sharing(sharing), m_images(sharing), m_assets(sharing)
    {
    }

    struct Image
    {
        TextureId texture;
        uint32_t firstLevel; // the texture's level that is this one's first
        uint32_t levels;
    };
    // Brought up to date; without a texture when there's nothing to show or the view can't be of it. Several threads can
    // call it at once while the caches are shared.
    Image Find(const D3DTexture& texture, ViewKind view);

    struct Place
    {
        TextureId texture;
        uint32_t slice;
        uint32_t level;
        TextureDesc desc;
    };
    // Where to draw what a texture of the game's is to hold. keep is for when not all of the level gets drawn to.
    bool FindPlace(const D3DTexture& texture, uint32_t slice, uint32_t level, bool keep, Place* place);
    // Then this makes that the newest contents of the memory. Several textures have them in as many formats.
    void Drawn(std::span<const D3DTexture> textures, uint32_t slice, uint32_t level);

    void Written(const D3DTexture& texture, uint32_t slice, uint32_t level); // by the CPU
    // Puts the newest contents in memory. With recent set, those of a few frames ago do if waiting can be avoided.
    void ReadBack(const D3DTexture& texture, uint32_t slice, uint32_t level, bool recent);
    void Forget(uint32_t address, uint32_t size); // the memory was freed

    void EndSharing();
    void EndFrame(bool ages); // what isn't used gets older only when ages is set

    uint32_t Drops() const { return m_drops; } // goes up when any that Find gave are gone

private:
    struct Key
    {
        uint32_t address;
        uint32_t mipAddress;
        uint32_t format;
        uint32_t pitch;
        uint16_t width;
        uint16_t height;
        uint16_t depth;
        uint8_t kind; // a TextureKind
        uint8_t levels;

        auto operator<=>(const Key&) const = default;
    };

    struct MemoryImage
    {
        TextureId texture = TextureId::None;
        D3DTexture header{};
        TextureDesc desc{};
        std::vector<uint64_t> stamps; // by slice and then level, the contents each has
        uint64_t checked = 0;         // m_changes when all were up to date
        uint64_t frame = 0;
    };

    struct Source
    {
        Key key;
        uint32_t slice;
        uint32_t level;
    };

    // The memory of one level of one slice, by its address.
    struct Region
    {
        uint64_t stamp = 0;
        std::vector<Source> sources; // the images with the newest contents, when the GPU made them
        bool inMemory = true;
        bool readOften = false; // the CPU has locked it only to read, so it's fetched whenever it's drawn
        bool hasRecent = false;
        std::deque<ReadId> reads;
    };

    struct AssetImage
    {
        Image image;
        uint64_t frame;
    };

    static Key KeyOf(const D3DTexture& texture, bool line);
    MemoryImage* FindMemoryImage(const D3DTexture& texture, bool line);
    Region& RegionAt(uint32_t address);
    void Update(MemoryImage& image, uint32_t slice, uint32_t level);
    void Upload(const D3DTexture& texture, const TextureDesc& desc, TextureId id, uint32_t slice, uint32_t level,
                uint32_t idLevel);
    void Fetch(Region& region, bool recent);
    void DropReads(Region& region);
    Image MakeAssetImage(const D3DTexture& texture, bool line);

    Backend& m_backend;
    CopyAllowance& m_allowance;
    Sharing& m_sharing;
    SharedMap<std::map<Key, MemoryImage>> m_images;
    std::map<uint32_t, Region> m_regions;
    SharedMap<FlatMap<uint64_t, AssetImage>> m_assets; // by revision, and whether it's a line
    std::vector<uint8_t> m_padded;
    uint64_t m_stamp = 0;
    uint64_t m_changes = 1; // counts what makes an image out of date
    uint64_t m_frame = 0;
    uint32_t m_drops = 0;
};
} // namespace render
