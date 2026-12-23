#include "core/bit_array.h"

namespace
{
// 0x82D7BF80
constexpr uint8_t kBitMasks[8] = {0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01};
} // namespace

// 0x8220B348
void Presence_Set(uint8_t* bits, uint32_t index)
{
    bits[index >> 3] |= kBitMasks[index & 7];
}

// 0x82223E68
bool Presence_Test(const uint8_t* bits, uint32_t index)
{
    return (bits[index >> 3] & kBitMasks[index & 7]) != 0;
}

// 0x8220B5C8
void Presence_Clear(uint8_t* bits, uint32_t index)
{
    bits[index >> 3] &= static_cast<uint8_t>(~(0x80u >> (index & 7)));
}
