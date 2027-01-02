#pragma once

#include <cstdint>

// What rays through the scene work out, on a card that can trace them. The options have a switch for each.
namespace render
{
enum RayEffect : uint32_t // bits; shaders/rays.hlsli and model_lighting.hlsli know these
{
    kRaysForCorners = 1,
    kRaysForSun = 2,
    kRaysForLights = 4,
    kRaysForBounce = 8, // and the sky's light, instead of the game's light from everywhere
    kRaysForGlow = 16,
    kRaysForReflections = 32,
    kRaysForWater = 64,
    kRaysForGlass = 128,
    kRaysForOverhaul = 256, // light that adds up as in nature, from the real sky, and sunbeams
};
constexpr uint32_t kOverhauledLights = kRaysForOverhaul | kRaysForSun | kRaysForLights | kRaysForBounce | kRaysForGlow;
constexpr uint32_t kOverhauledEffects = kOverhauledLights | kRaysForReflections | kRaysForWater | kRaysForGlass;
constexpr uint32_t kRayLightEffects = kRaysForCorners | kOverhauledLights;

enum class RayQuality : uint32_t
{
    Low,
    Medium,
    High,
    Off, // the last as the options' file has these numbers
};

// What's shown instead of the finished picture, to look at an effect by itself; shaders/rays.hlsl knows these.
enum class RayView : uint32_t
{
    Off,
    Corners,
    Sun,
    Lights,
    Bounce,
    Glow,
    Reflections,
    Water,
    Glass,
    Surfaces, // which way they face
    World, // the models as rays find them
    Lighting, // plain surfaces in only the light that rays let through or found
};

struct RaySettings
{
    uint32_t effects; // RayEffect
    RayQuality quality;
    RayView view;
    bool isNight; // the overhaul has a moon then
    float sunlight; // times the game's, which the sun's colour already is
    float skyLight; // the same, but nothing is yet
};
} // namespace render
