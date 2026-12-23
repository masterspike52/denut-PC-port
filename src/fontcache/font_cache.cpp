#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

#include "core/zlib.h"
#include "fontcache/font_cache_impl.h"
#include "game/font_cache_files.h"
#include "libraries/d3d.h"
#include "platform/platform.h"

using namespace fontcache;

int32_t g_fontReadsInFlight; // 0x82DE67E0

namespace
{
constexpr int32_t kFail = static_cast<int32_t>(0x80004005); // E_FAIL
constexpr uint32_t kReadSize = 0x20000;
constexpr char16_t kFirstEastAsian = 0x3000;
constexpr uint32_t kFormatA4R4G4B4 = 0x1828004F;
constexpr uint32_t kTypeTexture = 3; // D3DRTYPE_TEXTURE
constexpr char16_t kMissingGlyph = 1;

struct WaitingGlyph // 8 bytes, of 0x82DE67F0's list
{
    FontCacheKey key;
    uint32_t offset; // in the file, once it's measured
};

std::vector<std::unique_ptr<FontFile>> s_files; // 0x82DE67E8
std::map<uint8_t, FontCacheFont> s_fonts;       // 0x82DE67E4
GlyphCache* s_cache;                            // 0x82DE67F4
std::vector<WaitingGlyph> s_waiting;            // 0x82DE67F0
uint8_t s_fileRead = 0xFF;                      // 0x82D86868, the file of the read in flight
alignas(4096) uint8_t s_buffer[kReadSize];      // 0x82DC67E0

bool ReadAt(void* file, uint32_t offset, void* buffer, uint32_t size)
{
    constexpr uint32_t kPending = 997; // ERROR_IO_PENDING
    uint32_t bytesRead = 0;
    platform::FileOp op;
    platform::FileOpBegin(&op, offset);
    if (!platform::FileRead(file, buffer, size, &bytesRead, &op) && platform::LastError() != kPending)
        return false;
    platform::FileOpEnd(&op);
    return platform::FileOpResult(file, &op);
}

uint16_t BigEndian16(const uint8_t* data)
{
    return static_cast<uint16_t>(data[0] << 8 | data[1]);
}

uint32_t BigEndian32(const uint8_t* data)
{
    return uint32_t{BigEndian16(data)} << 16 | BigEndian16(data + 2);
}

// 0x82BEB038. The start of the next line that has something, or null after the last.
const char* NextLine(const char* text)
{
    text = std::strchr(text, '\n');
    if (!text)
        return nullptr;
    return text + std::strspn(text, "\t\n \r");
}

// 0x82BEC368. A file that's there already keeps its number. False when its header isn't a font's.
bool AddFile(const char* name, uint8_t* index)
{
    constexpr uint32_t kHeaderSize = 6;
    constexpr uint32_t kEntrySize = 10;
    constexpr uint8_t kVersion = 1;
    constexpr size_t kMostFiles = 256;
    void* const file = platform::FileOpen(name, platform::FileMode::Read);
    if (!file)
        return true;
    uint8_t header[kHeaderSize] = {};
    if (!ReadAt(file, 0, header, kHeaderSize) || header[0] != kVersion)
    {
        platform::FileClose(file);
        return false;
    }
    const uint32_t count = BigEndian16(header + 4);
    std::vector<uint8_t> table(size_t{count} * kEntrySize);
    const bool read = ReadAt(file, kHeaderSize, table.data(), static_cast<uint32_t>(table.size()));
    platform::FileClose(file);
    if (!read)
        return true;

    const auto same =
        std::find_if(s_files.begin(), s_files.end(), [&](const auto& other) { return other->name == name; });
    *index = static_cast<uint8_t>(same - s_files.begin());
    if (same != s_files.end())
        return true;
    if (s_files.size() >= kMostFiles)
    {
        *index = 0;
        return true;
    }
    auto added = std::make_unique<FontFile>();
    added->name = name;
    added->path = added->name.c_str();
    added->height = header[2];
    added->bits = header[3];
    added->glyphs.reserve(count);
    for (const uint8_t* entry = table.data(); entry != table.data() + table.size(); entry += kEntrySize)
    {
        const FontCacheWidths widths{static_cast<int8_t>(entry[7]), static_cast<int8_t>(entry[8]),
                                     static_cast<int8_t>(entry[9])};
        added->glyphs.emplace(BigEndian16(entry), FileGlyph{BigEndian32(entry + 2), widths});
    }
    added->glyphTable = &added->glyphs;
    s_files.push_back(std::move(added));
    return true;
}

const FontFile* FileAt(uint32_t index)
{
    return index < s_files.size() ? s_files[index].get() : nullptr;
}

// 0x82BEB518's body. A character the file lacks is its character 1.
FileGlyph GlyphOf(const FontCacheKey& key)
{
    if (const FontFile* const file = FileAt(key.file))
    {
        auto found = file->glyphs.find(key.character);
        if (found == file->glyphs.end())
            found = file->glyphs.find(kMissingGlyph);
        if (found != file->glyphs.end())
            return found->second;
    }
    return {0, {-1, -1, -1}};
}

// Unpacks a glyph into its cell, whose other channels stay. One that can't be read comes out empty.
void WriteGlyph(const GlyphCache& cache, const CachedGlyph& glyph, const FontFile& file, const uint8_t* data,
                const D3DLockedRect& locked)
{
    constexpr int32_t kStreamEnd = 1; // Z_STREAM_END
    const uint32_t pixels = cache.cellWidth * cache.cellHeight;
    std::vector<uint8_t> unpacked(pixels);
    ZStream stream = {};
    stream.nextIn = data;
    stream.availIn = pixels;
    stream.nextOut = unpacked.data();
    stream.availOut = pixels;
    inflateInit2_(&stream);
    if (inflate(&stream) != kStreamEnd)
        std::fill(unpacked.begin(), unpacked.end(), uint8_t{0});
    inflateReset(&stream);

    const uint32_t shift = glyph.layer * 4u;
    const uint32_t perByte = file.bits ? (8u + file.bits - 1) / file.bits : 1;
    for (uint32_t i = 0; i < pixels; ++i)
    {
        const uint8_t packed = unpacked[i / perByte];
        uint32_t value = 0;
        if (file.bits == 4)
            value = (packed >> (4 * (i % perByte))) & 0xFu;
        else if (file.bits == 2)
            value = 5u * ((packed >> (2 * (i % perByte))) & 3u);
        uint8_t* const row = static_cast<uint8_t*>(locked.bits) +
                             size_t{glyph.y + i / cache.cellWidth} * static_cast<uint32_t>(locked.pitch);
        uint16_t& texel = reinterpret_cast<uint16_t*>(row)[glyph.x + i % cache.cellWidth];
        texel = static_cast<uint16_t>((texel & ~(0xFu << shift)) | value << shift);
    }
}

// Takes from the buffer all glyphs of the file it has whole. The Xbox stops at the first one it doesn't have.
void TakeGlyphs(GlyphCache& cache, const FontFile& file)
{
    const uint32_t most = 2 * cache.cellWidth * cache.cellHeight;
    D3DLockedRect locked = {};
    for (auto i = s_waiting.begin(); i != s_waiting.end();)
    {
        CachedGlyph* const glyph = Find(cache, i->key);
        const uint32_t offset = i->offset - g_fontReadStart;
        const bool whole = i->key.file == s_fileRead && i->offset >= g_fontReadStart && offset + most < kReadSize;
        if (!glyph || glyph->state != kBeingRead || !whole)
        {
            ++i;
            continue;
        }
        if (!locked.bits)
            D3DTexture_LockRect(cache.texture, 0, &locked, nullptr, 0);
        if (!locked.bits)
            return;
        WriteGlyph(cache, *glyph, file, s_buffer + offset, locked);
        glyph->state = kReady;
        i = s_waiting.erase(i);
    }
    if (locked.bits)
        Common_util_8263E888(cache.texture, 0);
}

// 0x82BEB798
void OnRead(uint32_t error, uint32_t, platform::FileOp* op)
{
    const std::scoped_lock lock(Lock());
    const FontFile* const file = FileAt(s_fileRead);
    if (!error && file && s_cache && s_cache->texture)
        TakeGlyphs(*s_cache, *file);
    FontCache_Free(op);
    --g_fontReadsInFlight;
}

bool IsReadBefore(const WaitingGlyph& a, const WaitingGlyph& b)
{
    return a.key.file != b.key.file ? a.key.file < b.key.file : a.offset < b.offset;
}
} // namespace

namespace fontcache
{
std::recursive_mutex& Lock()
{
    static std::recursive_mutex mutex;
    return mutex;
}

CachedGlyph* Find(GlyphCache& cache, const FontCacheKey& key)
{
    const auto found = cache.glyphs.find(KeyNumber(key));
    if (found == cache.glyphs.end())
        return nullptr;
    cache.recent.splice(cache.recent.begin(), cache.recent, found->second.place);
    return &found->second;
}
} // namespace fontcache

// 0x82BECB58. A section of the metafont is a font's number, the file of the characters below 0x3000, that of the
// others, both with a scale, and how much lower those others are drawn.
int32_t FontCache_Startup(const char* metafontPath)
{
    constexpr int kMostFonts = 256;
    constexpr int kFilesOfFont = 2;
    const std::scoped_lock lock(Lock());
    void* const file = platform::FileOpen(metafontPath, platform::FileMode::Read);
    if (!file)
        return kFail;
    std::vector<char> text(size_t{platform::FileSize(file)} + 1);
    const bool read = ReadAt(file, 0, text.data(), static_cast<uint32_t>(text.size() - 1));
    platform::FileClose(file);
    if (!read)
        return kFail;

    for (const char* line = text.data(); line && *line;)
    {
        if (*line == ';')
            line = NextLine(line);
        int number = 0;
        if (line)
            sscanf_s(line, "[%20d]", &number);
        if (!line || number >= kMostFonts)
            return kFail;
        line = NextLine(line);

        uint8_t files[kFilesOfFont] = {};
        float scales[kFilesOfFont] = {1.0f, 1.0f};
        for (int i = 0; i < kFilesOfFont; ++i)
        {
            char key[21] = {};
            char name[257] = {};
            if (!line)
                return kFail;
            float scale = 1.0f;
            if (sscanf_s(line, "%20[a-z]=%256[!-z]{%f}", key, static_cast<unsigned>(sizeof(key)), name,
                         static_cast<unsigned>(sizeof(name)), &scale) == 2)
                scale = 1.0f;
            line = NextLine(line);
            if (!line || !AddFile(name, &files[i]))
                return kFail;
            scales[i] = scale;
        }

        char key[257] = {};
        int offset = 0;
        if (sscanf_s(line, "%256[a-z]=%d", key, static_cast<unsigned>(sizeof(key)), &offset) == 2)
            line = NextLine(line);
        else
            offset = 0;
        const auto index = static_cast<uint8_t>(number);
        const FontCacheFont font{index, files[0], files[1], static_cast<uint8_t>(offset), scales[0], scales[1]};
        s_fonts.emplace(index, font);
    }
    return 0;
}

// 0x82BECF58
void GameFontRenderer_Term_helper_82BECF58()
{
    const std::scoped_lock lock(Lock());
    s_files.clear();
    s_fonts.clear();
}

// 0x82BEB3C0
const FontCacheFile* FontCache_util_82BEB3C0(uint32_t index)
{
    const std::scoped_lock lock(Lock());
    return FileAt(index);
}

// 0x82BEB470
const FontCacheFont* FontCache_GetFont(uint32_t index)
{
    const std::scoped_lock lock(Lock());
    const auto found = s_fonts.find(static_cast<uint8_t>(index));
    return found != s_fonts.end() ? &found->second : nullptr;
}

// 0x82BEB100
uint8_t GameFontRenderer_util_82BEB100(const FontCacheFont* font, char16_t character)
{
    return character >= kFirstEastAsian ? font->eastAsianFile : font->file;
}

// 0x82BEB6C0
uint8_t GameFontRenderer_shared(const FontCacheKey* key)
{
    const FontCacheFile* const file = FontCache_util_82BEB3C0(key->file);
    return file ? file->height : 0;
}

// 0x82BEB618
float GameFontRenderer_util_82BEB618(const FontCacheFont* font)
{
    const FontCacheFile* const others = FontCache_util_82BEB3C0(font->eastAsianFile);
    const FontCacheFile* const file = FontCache_util_82BEB3C0(font->file);
    if (!others || !file)
        return 0.0f;
    return std::max(static_cast<float>(file->height) * font->scale, static_cast<float>(others->height) * font->eastAsianScale);
}

// 0x82BEB518
FontCacheWidths GameFontRenderer_util_82BEB518(const FontCacheKey* key)
{
    const std::scoped_lock lock(Lock());
    return GlyphOf(*key).widths;
}

// 0x82BEC258
void* FontCache_CreateGlyphCache(uint32_t width, uint32_t height, D3DDevice*, uint32_t cellWidth, uint32_t cellHeight)
{
    constexpr uint32_t kMostEdge = 0x800;
    if (width > kMostEdge || height > kMostEdge || cellWidth > width || cellHeight > height || !cellWidth ||
        !cellHeight)
        return nullptr;
    auto* const cache = new GlyphCache{};
    cache->width = width;
    cache->height = height;
    cache->cellWidth = cellWidth;
    cache->cellHeight = cellHeight;
    cache->cells = kLayers * (width / cellWidth) * (height / cellHeight);
    cache->texture = D3DDevice_CreateTexture(width, height, 1, 1, 4, kFormatA4R4G4B4, 0, kTypeTexture);
    return cache; // the texture's memory starts zeroed here
}

// 0x82BEC770
void GameFontRenderer_Term_helper(void* cache)
{
    const std::scoped_lock lock(Lock());
    auto* const glyphs = static_cast<GlyphCache*>(cache);
    if (!glyphs)
        return;
    if (s_cache == glyphs)
        s_cache = nullptr;
    D3DResource_Release(glyphs->texture);
    delete glyphs;
}

// 0x82BED010
void FontCache_SetGlyphCache(D3DDevice*, void* cache)
{
    const std::scoped_lock lock(Lock());
    s_cache = static_cast<GlyphCache*>(cache);
}

// 0x82BED0A0
void GameFontRenderer_Term_helper_82BED0A0()
{
    const std::scoped_lock lock(Lock());
    s_waiting.clear();
}

// 0x82BEB1B0
const FontCacheGlyph* GameFontRenderer_util_82BEB1B0(void* cache, const FontCacheKey* key)
{
    const std::scoped_lock lock(Lock());
    return cache ? Find(*static_cast<GlyphCache*>(cache), *key) : nullptr;
}

// 0x82BEC7B8. Gives the glyph a cell, once there are none left the one that was used longest ago.
void GameFontRenderer_util_82BEC7B8(void* cache, FontCacheKey key)
{
    const std::scoped_lock lock(Lock());
    auto* const glyphs = static_cast<GlyphCache*>(cache);
    if (!glyphs || Find(*glyphs, key))
        return;
    CachedGlyph glyph{};
    glyph.state = kStillToRead;
    glyph.a = -1;
    glyph.b = -1;
    glyph.c = -1;
    if (glyphs->used < glyphs->cells)
    {
        const uint32_t cell = glyphs->used / kLayers;
        const uint32_t columns = glyphs->width / glyphs->cellWidth;
        glyph.layer = static_cast<uint8_t>(glyphs->used % kLayers);
        glyph.x = static_cast<uint16_t>(cell % columns * glyphs->cellWidth);
        glyph.y = static_cast<uint16_t>(cell / columns * glyphs->cellHeight);
        ++glyphs->used;
    }
    else
    {
        const auto oldest = glyphs->glyphs.find(glyphs->recent.back());
        if (oldest->second.state != kReady)
            return;
        glyph.layer = oldest->second.layer;
        glyph.x = oldest->second.x;
        glyph.y = oldest->second.y;
        glyphs->glyphs.erase(oldest);
        glyphs->recent.pop_back();
    }
    glyphs->recent.push_front(KeyNumber(key));
    glyph.place = glyphs->recent.begin();
    glyphs->glyphs.emplace(KeyNumber(key), glyph);
    s_waiting.push_back({key, 0});
}

// 0x82BECA88. 1 when some of the text's glyphs are still to be read.
int32_t GameFontRenderer_Precache_helper(void* cache, const char16_t* text, const FontCacheFont* font)
{
    if (!font)
        return kFail;
    if (!text)
        return 0;
    int32_t waiting = 0;
    for (; *text; ++text)
    {
        const FontCacheKey key{*text, GameFontRenderer_util_82BEB100(font, *text)};
        const FontCacheGlyph* const glyph = GameFontRenderer_util_82BEB1B0(cache, &key);
        if (!glyph)
            GameFontRenderer_util_82BEC7B8(cache, key);
        if (!glyph || glyph->state == kStillToRead)
            waiting = 1;
    }
    return waiting;
}

// 0x82BEBF40 with 0x82BEBD18. Measures the glyphs asked for since, and reads the next part of a file that has some.
void FontCache_Update(void*)
{
    const std::scoped_lock lock(Lock());
    if (g_fontReadsInFlight > 0)
        platform::SleepAlertable(0);
    if (!s_cache)
        return;
    for (auto i = s_waiting.begin(); i != s_waiting.end();)
    {
        CachedGlyph* const glyph = Find(*s_cache, i->key);
        if (!glyph)
        {
            i = s_waiting.erase(i);
            continue;
        }
        if (glyph->state == kStillToRead)
        {
            const FileGlyph entry = GlyphOf(i->key);
            glyph->state = kBeingRead;
            glyph->a = entry.widths.a;
            glyph->b = entry.widths.b;
            glyph->c = entry.widths.c;
            i->offset = entry.offset;
        }
        ++i;
    }
    if (g_fontReadsInFlight || s_waiting.empty())
        return;

    const WaitingGlyph& first = *std::min_element(s_waiting.begin(), s_waiting.end(), IsReadBefore);
    const FontFile* const file = FileAt(first.key.file);
    s_fileRead = first.key.file;
    g_fontReadsInFlight = 1;
    if (!FontCache_ReadResourceAsync(file ? file->path : nullptr, s_buffer, kReadSize, first.offset, OnRead))
    {
        // Nothing will come of it, and the Xbox would wait for it for good.
        g_fontReadsInFlight = 0;
        s_waiting.clear();
    }
}
