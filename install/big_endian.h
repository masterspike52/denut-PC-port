#pragma once

#include <bit>
#include <cstdint>

namespace install
{
inline uint16_t BigU16(const uint8_t* data)
{
    return static_cast<uint16_t>(data[0] << 8 | data[1]);
}

inline uint32_t BigU32(const uint8_t* data)
{
    return static_cast<uint32_t>(data[0]) << 24 | static_cast<uint32_t>(data[1]) << 16 |
           static_cast<uint32_t>(data[2]) << 8 | data[3];
}

inline float BigF32(const uint8_t* data)
{
    return std::bit_cast<float>(BigU32(data));
}
} // namespace install
