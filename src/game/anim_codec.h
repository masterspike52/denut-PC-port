#pragma once

#include <cstdint>

// A codec's description in an anim; only the fields the decompiled code uses.
struct AnimCodecDesc
{
    char name[0x16]; // the codec's name, as in kAnimCodecNames
    uint16_t codec;  // 0x16, Animation_Init stores the codec's index here
};

// The anim header Animation_Init checks; its pointers are 32-bit Xbox addresses.
struct AnimHeader
{
    uint8_t unk00[0x0A];
    char version[0x12];         // 0x0A
    uint8_t lengthAndCounts[8]; // 0x1C, AnimAsset's length, bone count and key count
    uint32_t boneBlock;    // 0x24, an AnimCodecDesc
    uint32_t channelBlock; // 0x28, an AnimCodecDesc
    uint32_t switchBlock;  // 0x2C, an AnimCodecDesc
};

constexpr int kAnimCodecCount = 8;

// 36-byte entries on the Xbox: the name, then three functions.
extern const char kAnimCodecNames[kAnimCodecCount][24];

uint16_t AnimCodec_FromName(const char* name);         // 0x829FA4C0, 0 when unknown
int32_t Animation_Init(const char* type, void* anim); // 0x829FA1E0, 1 when the anim's version isn't 19.12.06.0036
