#pragma once

#include <cstdint>

// What rays can hit, as shaders/ray_scene.hlsli reads it.
namespace render
{
constexpr uint32_t kNoRayNumber = 0xFF;

// What a ray looks for.
constexpr uint8_t kRayMaskSolid = 1;
constexpr uint8_t kRayMaskCaster = 2; // it keeps the sun away
constexpr uint8_t kRayMaskSky = 4;
constexpr uint8_t kRayMaskSeeThrough = 8; // it's blended over what's behind it

// The alpha reference of what's see-through: -1, or lower by these.
constexpr uint32_t kSeeThroughByOpacity = 1; // its colour is times its opacity
constexpr uint32_t kSeeThroughCovers = 2;    // and what's behind it is times what that leaves

constexpr uint32_t kRayReadIsPainted = 0x10000; // times the vertices' colour, whose components are in the bits above

// Which of the things that a pass draws the rays are to know.
enum class RayNotes : uint8_t
{
    None,
    Drawn,
    Unseen, // and they aren't drawn, as they're outside the picture
};

// A texture's value times a scale, plus a number.
struct RayPart
{
    float scale[3];
    uint32_t read; // which of the model's textures or kNoRayNumber, then from bit 8 on two bits for each component
    float number[3];
    uint32_t place;   // where a vertex has the texture's coordinates; above 8 bits the interpolator, and at 16 two of its parts
    float across[4];  // how those are moved: what the first and the second are times, then what's added
    float down[4];
};

struct RaySurface
{
    RayPart colour; // what light falls on
    RayPart glow;   // what shines by itself
    RayPart opacity;
    uint32_t stride;
    uint32_t wholeFloats;
    uint32_t colours; // where a vertex has its colour, or kNoRayNumber
    uint32_t copies;  // of each vertex, one after the other

    // The backend's.
    uint32_t table;
    uint32_t bent; // where the positions are of what bones have moved, or UINT32_MAX
    uint32_t indexSize;
    float alphaReference; // what's less opaque isn't there; below 0 it's see-through
};
static_assert(sizeof(RaySurface) == 14 * 16);

struct RayPlace
{
    float toWorld[3][4];
};
} // namespace render
