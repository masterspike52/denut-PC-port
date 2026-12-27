#pragma once

#include <atomic>
#include <cstdint>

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
    std::atomic<EffectLevel> occlusion{EffectLevel::Off};
    std::atomic<EffectLevel> screenReflections{EffectLevel::Off}; // of the scene in its solid surfaces
    std::atomic<EdgeSmoothing> edgeSmoothing{EdgeSmoothing::Off};
    std::atomic<uint32_t> multiSample{1};     // of the scene's targets: 0 to 3 for 1, 2, 4 and 8 samples
    std::atomic<uint32_t> shadowScale{1};     // times the size of the shadow maps, or 0 to go with the picture's
    std::atomic<uint32_t> reflectionShare{4}; // the picture's size over that of the water's reflections
};

inline GraphicsQuality g_graphicsQuality;
