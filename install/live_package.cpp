#include "install/live_package.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr uint32_t kBlockBytes = 0x1000;
constexpr uint32_t kHashesPerTable = 170;
constexpr uint32_t kHashesPerPair = kHashesPerTable * kHashesPerTable; // under one second-level table
constexpr uint32_t kHashEntryBytes = 24;                               // a SHA-1, a status and the next block
constexpr uint32_t kLastBlock = 0xFFFFFF;

// The header's fields.
constexpr size_t kHeaderBytes = 0x971A;
constexpr size_t kHeaderSizeAt = 0x340;
constexpr size_t kContentTypeAt = 0x344;
constexpr size_t kTitleIdAt = 0x360;
constexpr size_t kFileTableBlocksAt = 0x37C; // little-endian, as is the next
constexpr size_t kFileTableStartAt = 0x37E;
constexpr size_t kBlockCountAt = 0x395;
constexpr size_t kDisplayNameAt = 0x411;
constexpr size_t kDisplayNameLength = 128;
constexpr size_t kThumbnailSizeAt = 0x1712;
constexpr size_t kThumbnailAt = 0x171A;
constexpr size_t kThumbnailRoom = 0x4000;

constexpr uint32_t kFileEntryBytes = 64;
constexpr uint8_t kNameLengthMask = 0x3F;
constexpr size_t kNameRoom = 40;
constexpr uint8_t kContiguous = 0x40;
constexpr uint8_t kDirectory = 0x80;
constexpr uint16_t kTopFolder = 0xFFFF;

constexpr size_t kXdbfHeaderBytes = 24;
constexpr size_t kXdbfEntryBytes = 18;
constexpr size_t kXdbfFreeBytes = 8;
constexpr uint16_t kXdbfImages = 2;

uint32_t LittleU24(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8 | static_cast<uint32_t>(data[2]) << 16;
}

uint32_t BigU24(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) << 16 | static_cast<uint32_t>(data[1]) << 8 | data[2];
}

// Up to its null or the length; an unpaired surrogate becomes U+FFFD.
std::string Utf8Of(const uint8_t* text, size_t length)
{
    std::string out;
    for (size_t i = 0; i < length; ++i)
    {
        uint32_t code = BigU16(text + 2 * i);
        if (!code)
            break;
        if (code >= 0xD800 && code < 0xE000)
        {
            const uint32_t low = i + 1 < length ? BigU16(text + 2 * i + 2) : 0;
            if (code < 0xDC00 && low >= 0xDC00 && low < 0xE000)
            {
                code = 0x10000 + ((code - 0xD800) << 10 | (low - 0xDC00));
                ++i;
            }
            else
            {
                code = 0xFFFD;
            }
        }
        if (code < 0x80)
        {
            out += static_cast<char>(code);
            continue;
        }
        if (code >= 0x10000)
        {
            out += static_cast<char>(0xF0 | code >> 18);
            out += static_cast<char>(0x80 | (code >> 12 & 0x3F));
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        }
        else if (code >= 0x800)
        {
            out += static_cast<char>(0xE0 | code >> 12);
            out += static_cast<char>(0x80 | (code >> 6 & 0x3F));
        }
        else
        {
            out += static_cast<char>(0xC0 | code >> 6);
        }
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
    return out;
}
} // namespace

bool LivePackage::ReadAt(uint64_t at, uint64_t count, uint8_t* out)
{
    const std::lock_guard guard(lock);
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(at));
    stream.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count));
    return stream.gcount() == static_cast<std::streamsize>(count);
}

// A hash table comes before every 170 blocks, and a second-level one with the second of those and then every 28,900.
uint64_t LivePackage::BlockAt(uint32_t block) const
{
    uint64_t place = uint64_t{block} + block / kHashesPerTable + 1;
    if (block >= kHashesPerTable)
        place += block / kHashesPerPair + 1;
    return firstBlock + place * kBlockBytes;
}

bool LivePackage::NextBlock(uint32_t block, uint32_t* next)
{
    const uint32_t first = block - block % kHashesPerTable;
    uint8_t entry[kHashEntryBytes];
    if (!ReadAt(BlockAt(first) - kBlockBytes + uint64_t{block - first} * kHashEntryBytes, sizeof(entry), entry))
        return false;
    *next = BigU24(&entry[21]);
    return true;
}

bool LivePackage::Open(const std::filesystem::path& path, std::string* why)
{
    stream.open(path, std::ios::binary);
    std::vector<uint8_t> header(kHeaderBytes);
    if (!stream || !ReadAt(0, header.size(), header.data()) ||
        (std::memcmp(header.data(), "LIVE", 4) != 0 && std::memcmp(header.data(), "PIRS", 4) != 0))
    {
        *why = "not a downloaded content package";
        return false;
    }
    firstBlock = (uint64_t{BigU32(&header[kHeaderSizeAt])} + kBlockBytes - 1) / kBlockBytes * kBlockBytes;
    blockCount = BigU32(&header[kBlockCountAt]);
    contentType = BigU32(&header[kContentTypeAt]);
    titleId = BigU32(&header[kTitleIdAt]);
    displayName = Utf8Of(&header[kDisplayNameAt], kDisplayNameLength);
    const size_t imageBytes = std::min<size_t>(BigU32(&header[kThumbnailSizeAt]), kThumbnailRoom);
    thumbnail.assign(&header[kThumbnailAt], &header[kThumbnailAt] + imageBytes);

    *why = "a damaged list of files";
    const uint32_t tableBlocks =
        static_cast<uint32_t>(header[kFileTableBlocksAt + 1]) << 8 | header[kFileTableBlocksAt];
    uint32_t block = LittleU24(&header[kFileTableStartAt]);
    std::vector<uint8_t> table(kBlockBytes);
    for (uint32_t i = 0; i < tableBlocks; ++i)
    {
        if (block >= blockCount || !ReadAt(BlockAt(block), kBlockBytes, table.data()))
            return false;
        for (uint32_t at = 0; at < kBlockBytes; at += kFileEntryBytes)
        {
            const uint8_t* const entry = &table[at];
            const uint8_t flags = entry[0x28];
            const size_t length = std::min<size_t>(flags & kNameLengthMask, kNameRoom);
            if (!length || (flags & kDirectory) || BigU16(entry + 0x32) != kTopFolder)
                continue;
            File file;
            file.name.assign(reinterpret_cast<const char*>(entry), length);
            file.block = LittleU24(entry + 0x2F);
            file.size = BigU32(entry + 0x34);
            file.contiguous = (flags & kContiguous) != 0;
            files.push_back(std::move(file));
        }
        if (i + 1 < tableBlocks && !NextBlock(block, &block))
            return false;
    }
    why->clear();
    return true;
}

const LivePackage::File* LivePackage::Find(std::string_view name) const
{
    const auto found = std::find_if(files.begin(), files.end(), [&](const File& file) { return file.name == name; });
    return found != files.end() ? &*found : nullptr;
}

bool LivePackage::Read(const File& file, std::vector<uint8_t>* out)
{
    if (file.size > uint64_t{blockCount} * kBlockBytes)
        return false;
    out->resize(file.size);
    uint32_t block = file.block;
    for (uint32_t at = 0; at < file.size;)
    {
        const uint32_t count = std::min(kBlockBytes, file.size - at);
        if (block == kLastBlock || block >= blockCount || !ReadAt(BlockAt(block), count, out->data() + at))
            return false;
        at += count;
        if (file.contiguous)
            ++block;
        else if (at < file.size && !NextBlock(block, &block))
            return false;
    }
    return true;
}

std::vector<uint8_t> ConfigurationImage(const std::vector<uint8_t>& configuration, uint64_t id)
{
    if (configuration.size() < kXdbfHeaderBytes || std::memcmp(configuration.data(), "XDBF", 4) != 0)
        return {};
    const uint64_t entryRoom = BigU32(&configuration[8]);
    const uint64_t entryCount = BigU32(&configuration[12]);
    const uint64_t freeRoom = BigU32(&configuration[16]);
    const uint64_t dataAt = kXdbfHeaderBytes + entryRoom * kXdbfEntryBytes + freeRoom * kXdbfFreeBytes;
    if (entryCount > entryRoom || dataAt > configuration.size())
        return {};
    for (uint64_t i = 0; i < entryCount; ++i)
    {
        const uint8_t* const entry = &configuration[kXdbfHeaderBytes + i * kXdbfEntryBytes];
        if (BigU16(entry) != kXdbfImages || (uint64_t{BigU32(entry + 2)} << 32 | BigU32(entry + 6)) != id)
            continue;
        const uint64_t start = dataAt + BigU32(entry + 10);
        const uint64_t size = BigU32(entry + 14);
        if (start + size > configuration.size())
            return {};
        return {configuration.begin() + static_cast<ptrdiff_t>(start),
                configuration.begin() + static_cast<ptrdiff_t>(start + size)};
    }
    return {};
}
} // namespace install
