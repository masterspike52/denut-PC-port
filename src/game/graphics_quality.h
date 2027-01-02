#pragma once

#include <atomic>
#include <cstdint>

#include "render/ray_effects.h"

// What the graphics options choose about how the game sets up its picture, with what the Xbox had for each unless the
// option says otherwise. The workers read these while the menus change them. render/quality.h has those about draws.
enum class EffectLevel : uint32_t
{
    Off,
    Low,
    Medium,
    High,
};

enum class EdgeSmoothing : uint32_t
{
    Off,
    Fxaa,
    Smaa,
};

struct GraphicsQuality
{
    std::atomic<float> fieldOfView{1.0f}; // times the camera's own
    std::atomic<uint32_t> timeOfDay{0};   // in town, 1 to 4 from the morning to the night, or 0 for one by chance
    std::atomic<float> detailDistance{1.0f}; // times the distance that models lose details at, which 0 is for never
    std::atomic<float> grassDistance{1.0f};
    std::atomic<float> depthOfField{1.0f}; // of the game's strength
    std::atomic<float> bloom{1.0f};
    std::atomic<float> sunlight{1.0f}; // times the game's, or the moon's
    std::atomic<float> skyLight{1.0f}; // the same for the light from everywhere, and what fills in on the sun's other side
    std::atomic<EffectLevel> occlusion{EffectLevel::Off};
    std::atomic<EffectLevel> screenReflections{EffectLevel::Off}; // of the scene in its solid surfaces
    std::atomic<EdgeSmoothing> edgeSmoothing{EdgeSmoothing::Off};
    std::atomic<uint32_t> multiSample{1};     // of the scene's targets: 0 to 3 for 1, 2, 4 and 8 samples
    std::atomic<uint32_t> shadowScale{1};     // times the size of the shadow maps, or 0 to go with the picture's
    std::atomic<uint32_t> reflectionShare{4}; // the picture's size over that of the water's reflections
    std::atomic<uint32_t> rayEffects{0};      // the RayEffects that are switched on; RayTracing_Effects has those that run
    std::atomic<render::RayQuality> rayQuality{render::RayQuality::Off}; // which switches all of them off
    std::atomic<render::RayView> rayView{render::RayView::Off};
};

inline GraphicsQuality g_graphicsQuality;
