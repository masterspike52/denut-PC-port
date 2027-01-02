#pragma once

#include <bit>
#include <cstdint>

inline float FloatOfHalf(uint16_t half)
{
    const uint32_t sign = (half & 0x8000u) << 16;
    const uint32_t rest = half & 0x7FFFu;
    if (rest >= 0x7C00)
        return std::bit_cast<float>(sign | 0x7F800000u | (rest & 0x3FF) << 13);
    if (rest < 0x400)
        return (sign ? -1.0f : 1.0f) * static_cast<float>(rest) * 0x1p-24f;
    return std::bit_cast<float>(sign | ((rest << 13) + 0x38000000u));
}
