#pragma once

#include <cstdint>

#include "libraries/d3d.h"

// Two 16-bit values, which stay in their order in memory: their D3DDECLTYPEs (0x2C235F, 0x1A2360) swap by 16 bits.
constexpr uint32_t VertexHalves(uint16_t first, uint16_t second)
{
    return (static_cast<uint32_t>(second) << 16) | first;
}

// Four bytes, which the GPU reads as one word (0x1A2286, 0x182886), the first being its high end on the Xbox.
constexpr uint32_t VertexBytes(uint8_t first, uint8_t second, uint8_t third, uint8_t fourth)
{
    return (static_cast<uint32_t>(first) << 24) | (static_cast<uint32_t>(second) << 16) |
           (static_cast<uint32_t>(third) << 8) | fourth;
}

// The second half of a word VertexHalves packed.
constexpr uint16_t VertexSecondHalf(uint32_t word)
{
    return static_cast<uint16_t>(word >> 16);
}

// Common_util_826FDEC0 into vertex words, two floats to each.
template <uint32_t Words>
void VertexFloatsToHalves(uint32_t (&out)[Words], const float (&in)[Words * 2])
{
    for (uint32_t i = 0; i < Words; ++i)
    {
        uint16_t halves[2];
        Common_util_826FDEC0(halves, &in[i * 2], 2);
        out[i] = VertexHalves(halves[0], halves[1]);
    }
}
