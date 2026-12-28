#pragma once

#include <cstdint>
#include <span>
#include <vector>

// Port only: bytes made smaller by pointing back at what they repeat, however far back that is. Unpacking takes about as
// long as copying them would.
std::vector<uint8_t> PackBytes(std::span<const uint8_t> bytes);
bool UnpackBytes(std::span<const uint8_t> packed, std::span<uint8_t> out); // false when it isn't what fills out

// The same in blocks that are packed apart, so that any of them can be unpacked without the others.
class PackedBlocks
{
public:
    static constexpr uint32_t kBlockBytes = 4u << 20; // unpacked, of all but the last

    static std::vector<uint8_t> Pack(std::span<const uint8_t> bytes);

    explicit PackedBlocks(std::span<const uint8_t> packed); // which has to stay

    uint64_t Size() const { return m_size; } // unpacked, or 0 when it isn't one of these
    uint32_t BlockCount() const { return static_cast<uint32_t>(m_blocks.size()); }
    // Takes the whole of what's unpacked and only fills the block's place in it.
    bool UnpackBlock(uint32_t block, std::span<uint8_t> out) const;
    bool Unpack(std::span<uint8_t> out) const; // all of them

private:
    std::vector<std::span<const uint8_t>> m_blocks;
    uint64_t m_size = 0;
};
