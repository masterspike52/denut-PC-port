#pragma once

#include <cstdint>
#include <list>
#include <mutex>
#include <string>
#include <unordered_map>

#include "assets/d3d_texture.h"
#include "libraries/font_cache.h"

// The font cache's own side of libraries/font_cache.h's types. Offsets in comments are the Xbox's.
namespace fontcache
{
constexpr uint8_t kReady = 0;         // FontCacheGlyph::state: it's in the texture
constexpr uint8_t kBeingRead = 1;     // it's measured, and its pixels are still to be read
constexpr uint8_t kStillToRead = 255;
constexpr uint32_t kLayers = 4;       // the texture's channels, each with glyphs of its own

struct FileGlyph // an entry of a font file's table, 10 bytes there
{
    uint32_t offset; // of its deflated pixels in the file
    FontCacheWidths widths;
};

struct FontFile : FontCacheFile
{
    uint8_t bits; // 0x0D, of a pixel
    std::string name;
    std::unordered_map<char16_t, FileGlyph> glyphs;
};

struct CachedGlyph : FontCacheGlyph
{
    uint16_t y;    // 0x06, its cell in the texture
    uint16_t x;    // 0x08
    uint8_t layer; // 0x1C, its channel from blue on
    std::list<uint32_t>::iterator place; // in GlyphCache::recent
};

struct GlyphCache
{
    uint32_t width;
    uint32_t height;
    D3DTexture* texture; // 0x0C
    uint32_t cellWidth;  // 0x10
    uint32_t cellHeight; // 0x14
    uint32_t used;       // 0x18, cells given out
    uint32_t cells;      // 0x20
    std::unordered_map<uint32_t, CachedGlyph> glyphs; // 0x24, by KeyNumber
    std::list<uint32_t> recent; // 0x1C, their keys, the last used one first
};

inline uint32_t KeyNumber(const FontCacheKey& key)
{
    return uint32_t{key.file} << 16 | key.character;
}

// The cache's and the files' lock. The Xbox has none, and its loading screen's thread updates the cache too.
std::recursive_mutex& Lock();

// The glyph, which this makes the last used one, or null.
CachedGlyph* Find(GlyphCache& cache, const FontCacheKey& key);
} // namespace fontcache
