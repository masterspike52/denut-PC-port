#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "render/backend.h"
#include "render/draw_constants.h"
#include "render/draw_state.h"
#include "render/passes.h"
#include "render/ray_effects.h"
#include "render/ray_instance.h"
#include "render/shader_library.h"
#include "render/surfaces.h"

namespace render
{
// A light near a model in the registers' order, with a cone's cosine of kNoCone for one that shines everywhere.
struct RayLamp
{
    static constexpr float kNoCone = -2.0f;

    float position[3];
    float inverseRange;
    float colour[3];
    float radiusOverRange;
    float direction[3];
    float coneCosine;

    bool operator==(const RayLamp&) const = default;
};
constexpr size_t kMostRayLamps = 32; // shaders/rays.hlsli has the same

// What the models' shaders have in common, in the order of b0 of shaders/rays.hlsli.
struct RayColours
{
    float ambient[3][4];
    float fillColour[4];
    float fillDirection[4];
    float tint[4];
};

// b0 of shaders/rays.hlsli.
struct RayConstants
{
    float area[4]; // the viewport in texels
    float projection[4];
    float lastProjection[4];
    float view[3][4];
    float lastView[3][4];
    float sun[3][4];
    uint32_t effects;
    uint32_t frame;
    uint32_t raysAround;
    uint32_t lampCount;
    uint32_t size[2];
    int32_t step;
    uint32_t hasLast;
    float texelAngle;
    uint32_t tones;
    float waterHeight;
    uint32_t shown; // a RayView
    float waterSize[2];
    float texelsPerPixel;
    uint32_t isNight;
    NaturalLight natural;
    float adaptation;
    float skyLight;
    uint32_t glowCount;
    float lightAmount;
    RayColours colours;
    RayLamp lamps[kMostRayLamps];
    RayGlow glows[kMostRayGlows];
};
static_assert(sizeof(RayConstants) % 16 == 0 && sizeof(RayLamp) == 48);

// What light the scene's models are drawn with, which they each bring along.
class RayLights
{
public:
    // Of a draw of models that are lit: its pixel shader's float constants and all its switches.
    void Note(const ConstantBlock& constants, const uint32_t (&switches)[8]);
    void Add(const RayLights& others);
    void Clear();

    bool IsKnown() const { return m_isKnown; }
    const float (&Sun() const)[3][4] { return m_sun; } // its colour, the direction to it and the shadow map's depth
    const float (&View() const)[3][4] { return m_view; } // to the eye's right, up and back
    std::array<float, 3> Eye() const;
    std::span<const RayLamp> Lamps() const { return m_lamps; }
    const RayColours& Colours() const { return m_colours; }
    uint32_t Tones() const { return m_tones; } // shaders/rays.hlsli's kTints and kExposes

private:
    void Add(const RayLamp& lamp);

    bool m_isKnown = false;
    uint64_t m_version = 0; // of the constants that were noted last
    uint32_t m_switches = 0;
    float m_sun[3][4] = {};
    float m_view[3][4] = {};
    RayColours m_colours{};
    uint32_t m_tones = 0;
    std::vector<RayLamp> m_lamps;
};

// The scene drawn once more ahead of itself, for only its depths. While there's a texture, draws go nowhere else.
struct RayDepths
{
    TextureId texture = TextureId::None;
    TextureId scene = TextureId::None; // the depth target that the draws would have
    uint32_t width = 0;
    uint32_t height = 0;
    float scale = 1.0f; // of the scene's pixels
};

// What the models' shaders read instead of their shadows, for draws that have this depth target.
struct RayPicture
{
    TextureId texture = TextureId::None;
    TextureId scene = TextureId::None;
    uint32_t constants[4] = {}; // PixelDrawConstants::rayLight
    NaturalLight natural{};
};

// What Mirror reads and draws, all of the size of the rays' depths but the scene.
struct RayMirror
{
    TextureId target;    // of kRayLightFormat: the colour times how much of it there is, and that
    TextureId distances; // from the eye
    TextureId shines;    // shaders/shine.hlsli's
    TextureId scene;     // the picture so far
    bool isOfGlass;
};
constexpr Format kRayLightFormat = 10; // R16G16B16A16_FLOAT

// The light that rays find on each place of the scene, for the RTX options: which of it the sun and the lamps reach, how
// closed in it is, and what comes from the surfaces around it. It takes several frames to get smooth. Then what's mirrored.
class RayPasses
{
public:
    RayPasses(Backend& backend, ShaderObjects& shaders, Surfaces& surfaces)
        : m_backend(backend), m_shaders(shaders), m_surfaces(surfaces), m_images(backend, kImageCount)
    {
    }

    void BeginDepths(const RayPassCommand& command); // no depths are there after it when there's no room for them
    void EndDepths() { m_depths.texture = TextureId::None; }
    bool Wants(uint32_t effects) const { return (m_command.settings.effects & effects) != 0; } // since BeginDepths
    void Trace(const RayLights& lights, std::span<const RayGlow> glows); // once the scene for the rays is built
    bool CanMirror(uint32_t width, uint32_t height) const // for the rest of the frame, in that size
    {
        return m_isReady && m_depths.width == width && m_depths.height == height;
    }
    bool Traces(uint32_t effects) const { return m_isReady && (m_constants.effects & effects); } // any of those
    void Mirror(const RayMirror& mirror);
    void MirrorInWater(const RayWaterCommand& command);
    void AddSunbeams(const TargetStates& targets); // to the first of them, for the overhaul
    void Show(const TargetStates& targets);        // the debug view, over the first of them
    void EndFrame(bool ages);

    const RayDepths& Depths() const { return m_depths; }
    const RayPicture& Picture() const { return m_picture; }

private:
    enum Image
    {
        kDepths,
        kTracedSoft, // the light from around and the corners' shade
        kTracedSharp, // how much of the sun and of the lamps
        kSurfaces, // two in turn, as the last frame's are read, like the next two
        kSoft = kSurfaces + 2,
        kSharp = kSoft + 2,
        kSmoothSoft = kSharp + 2, // two that take turns in getting smoother
        kSmoothSharp = kSmoothSoft + 2,
        kLight = kSmoothSharp + 2, // all of it side by side
        kScene, // for the water
        kMirrored, // for the debug view
        kAir, // two that take turns in getting smoother
        kMeter = kAir + 2, // a single texel, two in turn
        kImageCount = kMeter + 2,
    };

    // What the frame before was looked at with.
    struct LastView
    {
        bool isKnown = false;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t effects = 0;
        float projection[4] = {};
        float view[3][4] = {};
    };

    DrawCall Make(std::string_view pixelShader, std::span<const TextureId> targets, const Rect& area);
    void Pass(DrawCall draw, std::span<const TextureBinding> textures);
    void Prepare(const RayLights& lights, std::span<const RayGlow> glows);
    void TraceLight();
    TextureBinding Exposure() const; // this frame's, for shaders/rays.hlsl
    void KeepMirrored(TextureId mirrored, Format format, uint32_t width, uint32_t height, uint32_t samples);
    Rect Area() const; // the viewport in texels

    Backend& m_backend;
    ShaderObjects& m_shaders;
    Surfaces& m_surfaces;
    PassImages m_images;
    RayPassCommand m_command{};
    RayDepths m_depths;
    RayPicture m_picture;
    LastView m_last;
    RayConstants m_constants{};
    bool m_isReady = false; // the frame has those, and a scene for the rays
    TextureId m_mirrored = TextureId::None; // this frame's kMirrored
    uint32_t m_turn = 0;
    uint32_t m_frame = 0;
    std::chrono::steady_clock::time_point m_lastMeter{};
};
} // namespace render
