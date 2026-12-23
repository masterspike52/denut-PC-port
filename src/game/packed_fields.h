#pragma once

#include <cstdint>

// A value packed into a bit stream; 24 bytes. Kinds 0 and 1 span range; kind 2 has a set width.
struct PackedField
{
    uint32_t kind;
    int32_t min;
    int32_t max;
    uint32_t range;
    uint32_t bits; // worked out from range for kinds 0 and 1
    uint32_t mask; // worked out from bits for kind 2
};

extern PackedField unk_82DA21B0[3];
extern PackedField unk_82DA21F8[2];

void PackedFields_Init(PackedField* fields, int32_t count); // 0x8236C778
