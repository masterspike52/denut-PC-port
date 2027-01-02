#pragma once

#include <cstddef>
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

    float shine;      // how bright its glow is on average
    float cover;      // and how opaque it is
    uint32_t isAimed; // it's one of the scene's RayGlows
    float marked;     // how bright its colours are on average where the opacity of something solid says that they shine
};
static_assert(sizeof(RaySurface) == 15 * 16);

struct RayPlace
{
    float toWorld[3][4];
};

// Something that shines by itself, which rays are aimed at instead of finding it by luck. shaders/rays.hlsli has the same.
struct RayGlow
{
    float middle[3]; // in the world, like all of it
    float radius;
    float power; // its brightness times its area
    uint32_t surface; // the instance's number
    uint32_t triangles;
    float turn; // 1 when it shines to where the cross product of its sides points, -1 the other way, 0 both
    float toWorld[3][4];
};
static_assert(sizeof(RayGlow) == 80);
constexpr size_t kMostRayGlows = 64;
} // namespace render
