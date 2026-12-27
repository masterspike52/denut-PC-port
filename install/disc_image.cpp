#include "install/disc_image.h"

#include <algorithm>
#include <cstring>
#include <string_view>

#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr uint64_t kSectorBytes = 2048;
constexpr uint64_t kDescriptorAt = 32 * kSectorBytes;
constexpr std::string_view kDescriptorMagic = "MICROSOFT*XBOX*MEDIA";
constexpr size_t kRootSectorAt = 20; // little-endian, as everything in the file system is
constexpr size_t kRootSizeAt = 24;

// Where the game's part starts: images of only that part, and whole discs by the kind of disc.
constexpr uint64_t kStarts[] = {0, 0xFD90000, 0x2080000, 0x18300000};

constexpr size_t kEntryBytes = 14; // then its name
constexpr uint32_t kNoEntry = 0xFFFF;
constexpr uint8_t kFolder = 0x10;
constexpr uint32_t kMaxFolderBytes = 16 << 20;
constexpr uint32_t kMaxDepth = 16;

constexpr size_t kXexHeaderBytes = 24;
constexpr size_t kXexFieldCountAt = 20;
constexpr uint32_t kXexExecutionInfo = 0x40006;
constexpr uint32_t kXexTitleIdAt = 12; // in the execution info
constexpr uint32_t kMaxXexFields = 256;

uint32_t LittleU16(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) | static_cast<uint32_t>(data[1]) << 8;
}

uint32_t LittleU32(const uint8_t* data)
{
    return LittleU16(data) | LittleU16(data + 2) << 16;
}

// Whether it's safe to make a file with that name.
bool IsPlainName(std::string_view name)
{
    return !name.empty() && name != "." && name != ".." && std::all_of(name.begin(), name.end(), [](char c) {
        return c >= ' ' && c <= '~' && !std::strchr("\\/:*?\"<>|", c);
    });
}
} // namespace

bool DiscImage::Read(uint64_t at, size_t count, uint8_t* out)
{
    if (at > imageBytes || count > imageBytes - at)
        return false;
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(at));
    stream.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count));
    return stream.gcount() == static_cast<std::streamsize>(count);
}

bool DiscImage::Open(const std::filesystem::path& path, std::string* why)
{
    std::error_code error;
    stream.open(path, std::ios::binary);
    imageBytes = std::filesystem::file_size(path, error);
    if (!stream || error)
    {
        *why = "the disc image can't be read";
        return false;
    }

    uint8_t descriptor[kRootSizeAt + 4];
    const auto isStart = [&](uint64_t at) {
        return Read(at + kDescriptorAt, sizeof(descriptor), descriptor) &&
               !std::memcmp(descriptor, kDescriptorMagic.data(), kDescriptorMagic.size());
    };
    const auto found = std::find_if(std::begin(kStarts), std::end(kStarts), isStart);
    if (found == std::end(kStarts))
    {
        *why = "not an image of an Xbox 360 game disc";
        return false;
    }
    start = *found;
    if (!FindFiles(LittleU32(&descriptor[kRootSectorAt]), LittleU32(&descriptor[kRootSizeAt]), {}, 0))
    {
        *why = "the disc image is damaged";
        return false;
    }
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.at < b.at; });
    return true;
}

bool DiscImage::FindFiles(uint32_t sector, uint32_t size, const std::string& folder, uint32_t depth)
{
    if (!size)
        return true;
    std::vector<uint8_t> table(std::min(size, kMaxFolderBytes));
    if (depth > kMaxDepth || size > kMaxFolderBytes || !Read(start + sector * kSectorBytes, size, table.data()))
        return false;

    std::vector<bool> seen(size / 4 + 1);
    std::vector<uint32_t> next = {0}; // entries still to look at, in 4-byte units
    while (!next.empty())
    {
        const uint32_t place = next.back();
        next.pop_back();
        const uint64_t at = uint64_t{place} * 4;
        if (at + kEntryBytes > size || seen[place])
            return false;
        seen[place] = true;

        const uint8_t* const entry = &table[at];
        const uint32_t left = LittleU16(entry);
        if (left == kNoEntry) // a folder with nothing in it
            continue;
        const size_t length = entry[13];
        if (at + kEntryBytes + length > size)
            return false;
        for (const uint32_t other : {left, LittleU16(entry + 2)})
        {
            if (other)
                next.push_back(other);
        }

        const std::string name(reinterpret_cast<const char*>(entry + kEntryBytes), length);
        if (!IsPlainName(name))
            return false;
        const uint32_t itsSector = LittleU32(entry + 4);
        const uint32_t itsSize = LittleU32(entry + 8);
        if (entry[12] & kFolder)
        {
            if (!FindFiles(itsSector, itsSize, folder + name + "/", depth + 1))
                return false;
            continue;
        }
        const uint64_t data = start + itsSector * kSectorBytes;
        if (data + itsSize > imageBytes)
            return false;
        files.push_back({folder + name, data, itsSize});
    }
    return true;
}

uint32_t DiscImage::TitleId()
{
    const auto file = std::find_if(files.begin(), files.end(), [](const File& f) { return f.name == "default.xex"; });
    uint8_t header[kXexHeaderBytes];
    if (file == files.end() || file->size < sizeof(header) || !Read(file->at, sizeof(header), header) ||
        std::memcmp(header, "XEX2", 4) != 0)
        return 0;
    std::vector<uint8_t> fields(std::min(BigU32(&header[kXexFieldCountAt]), kMaxXexFields) * size_t{8});
    if (!Read(file->at + sizeof(header), fields.size(), fields.data()))
        return 0;
    for (size_t i = 0; i < fields.size(); i += 8)
    {
        uint8_t id[4];
        if (BigU32(&fields[i]) == kXexExecutionInfo)
            return Read(file->at + BigU32(&fields[i + 4]) + kXexTitleIdAt, sizeof(id), id) ? BigU32(id) : 0;
    }
    return 0;
}
} // namespace install
