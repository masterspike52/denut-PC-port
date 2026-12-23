#pragma once

#include <cstdint>

// The start of a DDS file with a DX10 header, all little endian. The levels of a slice follow each other, then those
// of the next slice.
namespace assets
{
constexpr uint32_t kDdsMagic = 0x20534444;     // "DDS "
constexpr uint32_t kDdsFourCcDx10 = 0x30315844; // "DX10"
constexpr uint32_t kDdsHeaderBytes = 124;
constexpr uint32_t kDdsFormatBytes = 32;
constexpr uint32_t kDdsFormatFourCc = 0x4;
constexpr uint32_t kDdsNeeded = 0x1007;        // flags: caps, height, width and format
constexpr uint32_t kDdsPitch = 0x8;
constexpr uint32_t kDdsLinearSize = 0x80000;
constexpr uint32_t kDdsMipCount = 0x20000;
constexpr uint32_t kDdsCapsTexture = 0x1000;
constexpr uint32_t kDdsCapsMips = 0x400008;
constexpr uint32_t kDdsCapsComplex = 0x8;
constexpr uint32_t kDdsCaps2Cube = 0xFE00;     // with all six faces
constexpr uint32_t kDdsDimension2d = 3;
constexpr uint32_t kDdsMiscCube = 4;

struct DdsHeader
{
    uint32_t magic;
    uint32_t size; // from here to dxgiFormat
    uint32_t flags;
    uint32_t height;
    uint32_t width;
    uint32_t pitch; // a row's bytes, or the first level's when it has blocks
    uint32_t depth;
    uint32_t levels;
    uint32_t reserved1[11];
    uint32_t formatSize;
    uint32_t formatFlags;
    uint32_t fourCc;
    uint32_t formatBits[5];
    uint32_t caps;
    uint32_t caps2;
    uint32_t caps3;
    uint32_t caps4;
    uint32_t reserved2;
    uint32_t dxgiFormat;
    uint32_t dimension;
    uint32_t miscFlags;
    uint32_t arraySize; // in cubes when it's a cube
    uint32_t miscFlags2;
};
static_assert(sizeof(DdsHeader) == 148);
} // namespace assets
