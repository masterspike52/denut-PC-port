#include "install/game_file.h"

#include <algorithm>
#include <format>
#include <span>
#include <utility>

#include "install/big_endian.h"
#include "install/lzx.h"

namespace install
{
namespace
{
constexpr uint32_t kPackedMagic = 0x0FF512ED;
constexpr size_t kPackedHeaderBytes = 16;
constexpr uint32_t kSizeWidths[4] = {20, 32, 0, 0}; // dword_82006E3C, the bits of a block's entry in the size table
} // namespace

bool GameFile::Open(const std::filesystem::path& path, std::string* why)
{
    stream.open(path, std::ios::binary);
    std::error_code error;
    size = std::filesystem::file_size(path, error);
    if (!stream || error)
    {
        *why = "can't be read";
        return false;
    }

    std::vector<uint8_t> start;
    if (size < kPackedHeaderBytes || !Read(0, kPackedHeaderBytes, &start) || BigU32(start.data()) != kPackedMagic)
        return true;
    std::vector<uint8_t> packed;
    if (!Read(0, size, &packed))
    {
        *why = "can't be read";
        return false;
    }
    stream.close();
    return Unpack(packed, why);
}

bool GameFile::Open(std::vector<uint8_t> bytes, std::string* why)
{
    if (bytes.size() >= kPackedHeaderBytes && BigU32(bytes.data()) == kPackedMagic)
        return Unpack(bytes, why);
    inMemory = true;
    unpacked = std::move(bytes);
    size = unpacked.size();
    return true;
}

bool GameFile::Read(uint64_t at, uint64_t count, std::vector<uint8_t>* out)
{
    if (at > size || count > size - at)
        return false;
    if (inMemory)
    {
        out->assign(unpacked.begin() + static_cast<ptrdiff_t>(at), unpacked.begin() + static_cast<ptrdiff_t>(at + count));
        return true;
    }
    out->resize(count);
    stream.clear();
    stream.seekg(static_cast<std::streamoff>(at));
    stream.read(reinterpret_cast<char*>(out->data()), static_cast<std::streamsize>(count));
    return stream.gcount() == static_cast<std::streamsize>(count);
}

// The header's fourth word holds the window's bits less 15, the block size as a shift of 32 KB, the block count and
// the width of the size table's entries. Each block fills its place in the file and unpacks on its own.
bool GameFile::Unpack(const std::vector<uint8_t>& packed, std::string* why)
{
    const uint32_t flags = BigU32(packed.data() + 12);
    const uint32_t windowBits = (flags & 15) + 15;
    const uint64_t blockBytes = uint64_t{0x8000} << ((flags >> 4) & 3);
    const uint32_t blockCount = (flags >> 6) & 0xFFFF;
    const uint32_t width = kSizeWidths[(flags >> 22) & 3];

    inMemory = true;
    if (!blockCount)
    {
        unpacked.assign(packed.begin() + kPackedHeaderBytes, packed.end());
        size = unpacked.size();
        return true;
    }

    const uint64_t headerBytes = kPackedHeaderBytes + (uint64_t{blockCount} * width + 31) / 32 * 4;
    if (!width || headerBytes > packed.size() || (blockCount - 1) * blockBytes >= packed.size())
    {
        *why = "a damaged packed file header";
        return false;
    }

    for (uint32_t i = 0; i < blockCount; ++i)
    {
        uint32_t blockSize = 0;
        for (uint64_t bit = uint64_t{i} * width; bit < (uint64_t{i} + 1) * width; ++bit)
            blockSize = blockSize << 1 | (packed[kPackedHeaderBytes + bit / 8] >> (7 - bit % 8) & 1);

        const uint64_t start = i ? i * blockBytes : headerBytes;
        const uint64_t end = std::min<uint64_t>((i + 1) * blockBytes, packed.size());
        const auto block = std::span(packed).subspan(start, end - start);
        if (block.size() >= 2 && !BigU16(block.data())) // stored as it is
        {
            if (blockSize > block.size() - 2)
            {
                *why = std::format("packed block {} is cut short", i);
                return false;
            }
            unpacked.insert(unpacked.end(), block.begin() + 2, block.begin() + 2 + blockSize);
        }
        else if (!LzxUnpack(block, windowBits, blockSize, unpacked))
        {
            *why = std::format("packed block {} is damaged", i);
            return false;
        }
    }
    size = unpacked.size();
    return true;
}
} // namespace install
