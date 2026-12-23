#include "game/packed_fields.h"

#include <bit>

// 0x82CEFBF0, the static initializer that fills all but the first entry
PackedField unk_82DA21B0[3] = {{0, -31, 31, 62, 0, 0}, {0, -31, 31, 62, 0, 0}, {0, -31, 31, 62, 0, 0}};
// 0x82CF0010, the static initializer that fills the second entry
PackedField unk_82DA21F8[2] = {
    {1, 0, 1, 1, 0, 0},
    {2, std::bit_cast<int32_t>(-1.0f), std::bit_cast<int32_t>(1.0f), std::bit_cast<uint32_t>(2.0f), 6, 0},
};

namespace
{
uint32_t BitLength(uint32_t value)
{
    uint32_t bits = 0;
    for (; value; value >>= 1)
        ++bits;
    return bits;
}
} // namespace

// 0x8236C778
void PackedFields_Init(PackedField* fields, int32_t count)
{
    for (; count; --count, ++fields)
    {
        if (fields->kind == 0 || fields->kind == 1)
        {
            fields->bits = BitLength(fields->range);
        }
        else if (fields->kind == 2)
        {
            uint32_t mask = 0;
            uint32_t bit = 1;
            for (uint32_t i = 0; i < fields->bits; ++i, bit <<= 1)
                mask |= bit;
            fields->mask = mask;
        }
    }
}
