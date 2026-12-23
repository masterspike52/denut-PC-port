#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace install
{
constexpr uint32_t kLzxFrameBytes = 0x8000;

// Unpacks one independent LZX stream of 32 KB frames, the last one shorter: size bytes, appended to out.
// Each frame is a big-endian 16-bit size and its data. False when the data is damaged.
bool LzxUnpack(std::span<const uint8_t> data, uint32_t windowBits, uint32_t size, std::vector<uint8_t>& out);
} // namespace install
