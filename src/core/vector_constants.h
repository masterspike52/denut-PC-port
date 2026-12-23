#pragma once

#include <cstdint>

// 0x82369AD0 loads these into VMX128 registers v64-v77 on every Xbox thread; code that reads one of those
// registers uses the matching constant here.
struct Vec4Constant
{
    float x, y, z, w;
};

struct Vec4MaskConstant
{
    uint32_t x, y, z, w;
};

inline constexpr Vec4Constant kVecEpsilon = {0.001f, 0.001f, 0.001f, 0.001f};      // v64
inline constexpr Vec4MaskConstant kVecSignMask = {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u}; // v65
inline constexpr Vec4MaskConstant kVecMaskXY = {0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0u};  // v66
inline constexpr Vec4MaskConstant kVecMaskW = {0u, 0u, 0u, 0xFFFFFFFFu};            // v67
inline constexpr Vec4Constant kVecNegUnitZ = {0.0f, 0.0f, -1.0f, 0.0f};             // v68
inline constexpr Vec4Constant kVecNegUnitY = {0.0f, -1.0f, 0.0f, 0.0f};             // v69
inline constexpr Vec4Constant kVecNegUnitX = {-1.0f, 0.0f, 0.0f, 0.0f};             // v70
inline constexpr Vec4Constant kVecUnitZ = {0.0f, 0.0f, 1.0f, 0.0f};                 // v71
inline constexpr Vec4Constant kVecUnitY = {0.0f, 1.0f, 0.0f, 0.0f};                 // v72
inline constexpr Vec4Constant kVecUnitX = {1.0f, 0.0f, 0.0f, 0.0f};                 // v73
inline constexpr Vec4Constant kVecNegOneXYZ = {-1.0f, -1.0f, -1.0f, 0.0f};          // v74
inline constexpr Vec4Constant kVecOne = {1.0f, 1.0f, 1.0f, 1.0f};                   // v75
inline constexpr Vec4Constant kVecUnitW = {0.0f, 0.0f, 0.0f, 1.0f};                 // v76
inline constexpr Vec4Constant kVecZero = {0.0f, 0.0f, 0.0f, 0.0f};                  // v77
