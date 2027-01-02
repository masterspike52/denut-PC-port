#include "render/ray_passes.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace render
{
namespace
{
constexpr uint8_t kWriteAll = 0xF;
constexpr uint8_t kWriteColour = 7;
constexpr uint8_t kBlendOne = 2;
constexpr uint8_t kBlendAdd = 1;
constexpr uint8_t kFilterLinear = 0x15; // between the levels too
constexpr uint8_t kAddressWrap = 1;
constexpr uint8_t kAddressClamp = 3;
constexpr uint8_t kAllLevels = 0xFF;
constexpr uint32_t kSmoothings = 4;

// The models' pixel shader constants, as shaders/model_constants.hlsli has them.
constexpr uint32_t kSunColour = 32;
constexpr uint32_t kAmbient[] = {35, 37, 39};
constexpr uint32_t kTint = 45;
constexpr uint32_t kSunDirection = 51;
constexpr uint32_t kSunDepth = 59; // of the nearest cascade
constexpr uint32_t kViewRows = 53;
constexpr uint32_t kFillColour = 81;
constexpr uint32_t kFillDirection = 82;
constexpr uint32_t kNearLights = 83;
constexpr uint32_t kNearLightCount = 6;
constexpr uint32_t kToneSwitchWord = 4;       // which of the words has switches 128 to 159
constexpr uint32_t kFirstToneSwitch = 1;      // that's 129, whether there's a tint, and the next whether it's for exposure
constexpr uint32_t kLightSwitchWord = 7;      // the same for switches 224 to 255
constexpr uint32_t kFirstLightSwitch = 19;    // that's 243: for each light whether it's there, then whether it has a cone
constexpr uint32_t kLightSwitches = 0xFFFu << kFirstLightSwitch;

template <typename T>
void CopyRow(T& to, const float (&from)[4])
{
    static_assert(sizeof(to) == sizeof(from));
    std::memcpy(&to, from, sizeof(to));
}

TextureBinding Read(uint8_t slot, TextureId texture)
{
    return {Stage::Pixel, ViewKind::Flat, slot, 0, texture};
}

SamplerBinding Smoothly(uint8_t slot, uint8_t address)
{
    SamplerBinding sampler{Stage::Pixel, slot, {}};
    sampler.state.filter = kFilterLinear;
    std::fill(std::begin(sampler.state.address), std::end(sampler.state.address), address);
    sampler.state.maxLevel = kAllLevels;
    return sampler;
}

// The game's sun shines as much at night, which the overhaul has a moon for.
NaturalLight NaturalLightFrom(const float (&sunColour)[4], bool isNight)
{
    constexpr float kSun[3] = {1.75f, 1.55f, 1.27f}; // times the game's, which is white
    constexpr float kMoon[3] = {0.13f, 0.19f, 0.3f};
    NaturalLight natural{};
    for (size_t i = 0; i < std::size(natural.sun); ++i)
        natural.sun[i] = std::pow(std::max(sunColour[i], 0.0f), 2.2f) * (isNight ? kMoon[i] : kSun[i]);
    natural.lamps = 1.6f;
    natural.exposure = 1.0f;
    natural.whiter = 0.08f;
    natural.most = 1.45f;
    natural.rest = 1.0f;
    natural.bumps = 1.3f;
    natural.gleam = 0.14f;
    natural.relief = 0.025f;
    natural.contrast = 1.5f;
    return natural;
}
} // namespace

void RayLights::Note(const ConstantBlock& constants, const uint32_t (&switches)[8])
{
    const uint32_t lights = switches[kLightSwitchWord] & kLightSwitches;
    if (m_isKnown && m_version == constants.version && m_switches == lights)
        return;
    m_version = constants.version;
    m_switches = lights;
    if (!m_isKnown)
    {
        m_isKnown = true;
        CopyRow(m_sun[0], constants.values[kSunColour]);
        CopyRow(m_sun[1], constants.values[kSunDirection]);
        CopyRow(m_sun[2], constants.values[kSunDepth]);
        std::memcpy(m_view, constants.values[kViewRows], sizeof(m_view));
        for (size_t i = 0; i < std::size(kAmbient); ++i)
            CopyRow(m_colours.ambient[i], constants.values[kAmbient[i]]);
        CopyRow(m_colours.fillColour, constants.values[kFillColour]);
        CopyRow(m_colours.fillDirection, constants.values[kFillDirection]);
        CopyRow(m_colours.tint, constants.values[kTint]);
        m_tones = switches[kToneSwitchWord] >> kFirstToneSwitch & 3;
    }
    for (uint32_t i = 0; i < kNearLightCount && lights >> (kFirstLightSwitch + 2 * i) & 1; ++i)
    {
        RayLamp lamp;
        std::memcpy(&lamp, constants.values[kNearLights + 3 * i], sizeof(lamp));
        if (!(lights >> (kFirstLightSwitch + 2 * i + 1) & 1))
            lamp.coneCosine = RayLamp::kNoCone;
        Add(lamp);
    }
}

void RayLights::Add(const RayLamp& lamp)
{
    if (m_lamps.size() < kMostRayLamps && std::ranges::find(m_lamps, lamp) == m_lamps.end())
        m_lamps.push_back(lamp);
}

void RayLights::Add(const RayLights& others)
{
    if (!others.m_isKnown)
        return;
    if (!m_isKnown)
    {
        m_isKnown = true;
        std::memcpy(m_sun, others.m_sun, sizeof(m_sun));
        std::memcpy(m_view, others.m_view, sizeof(m_view));
        m_colours = others.m_colours;
        m_tones = others.m_tones;
    }
    for (const RayLamp& lamp : others.m_lamps)
        Add(lamp);
}

std::array<float, 3> RayLights::Eye() const
{
    std::array<float, 3> eye{};
    for (size_t i = 0; i < eye.size(); ++i)
    {
        for (const float (&row)[4] : m_view)
            eye[i] -= row[i] * row[3];
    }
    return eye;
}

void RayLights::Clear()
{
    m_isKnown = false;
    m_lamps.clear();
}

DrawCall RayPasses::Make(std::string_view pixelShader, std::span<const TextureId> targets, const Rect& area)
{
    DrawCall draw = MakePass(area);
    draw.pipeline.vertex = m_shaders.Get("rays.FullVertex");
    draw.pipeline.pixel = m_shaders.Get(pixelShader);
    for (size_t i = 0; i < targets.size(); ++i)
    {
        draw.pipeline.targets[i] = kRayLightFormat;
        draw.pipeline.blend[i].writeMask = kWriteAll;
        draw.targets[i] = targets[i];
    }
    return draw;
}

void RayPasses::Pass(DrawCall draw, std::span<const TextureBinding> textures)
{
    static const SamplerBinding kSamplers[] = {Smoothly(0, kAddressWrap), Smoothly(1, kAddressClamp)};
    draw.textures = textures;
    draw.samplers = kSamplers;
    SetPassConstants(m_backend, &m_constants, sizeof(m_constants), &draw);
    m_backend.Draw(draw);
}

Rect RayPasses::Area() const
{
    const float (&area)[4] = m_constants.area;
    return {static_cast<int32_t>(area[0]), static_cast<int32_t>(area[1]),
            static_cast<int32_t>(std::ceil(area[0] + area[2])), static_cast<int32_t>(std::ceil(area[1] + area[3]))};
}

void RayPasses::BeginDepths(const RayPassCommand& command)
{
    m_depths = {};
    m_picture = {};
    m_isReady = false;
    BoundTargets bound;
    if (!m_surfaces.Bind(command.targets, 0, &bound) || bound.depth == TextureId::None)
        return;
    const uint32_t perTexel = command.settings.quality == RayQuality::High ? 1 : 2;
    const uint32_t width = (bound.width + perTexel - 1) / perTexel;
    const uint32_t height = (bound.height + perTexel - 1) / perTexel;
    const TextureId depths = m_images.Get(kDepths, kDepthFormat, width, height);
    if (depths == TextureId::None)
        return;
    m_backend.ClearDepth(depths, true, true, 0.0f, 0);
    m_command = command;
    m_depths = {depths, bound.depth, width, height, 1.0f / static_cast<float>(perTexel)};
}

void RayPasses::Trace(const RayLights& lights, std::span<const RayGlow> glows)
{
    if (m_depths.scene == TextureId::None || m_images.Last(kDepths) == TextureId::None || !lights.IsKnown())
        return;
    Prepare(lights, glows);
    m_isReady = true;
    if (m_constants.effects & kRayLightEffects)
        TraceLight();
}

void RayPasses::Prepare(const RayLights& lights, std::span<const RayGlow> glows)
{
    RayConstants& constants = m_constants;
    constants = {};
    for (uint32_t i = 0; i < 4; ++i)
        constants.area[i] = m_command.viewport[i] * m_depths.scale;
    const float projection[4] = {m_command.projection[0] + 1.0f, m_command.projection[1], m_command.projection[2],
                                 m_command.projection[3]};
    std::memcpy(constants.projection, projection, sizeof(projection));
    std::memcpy(constants.view, lights.View(), sizeof(constants.view));
    std::memcpy(constants.sun, lights.Sun(), sizeof(constants.sun));
    constants.effects = m_command.settings.effects;
    constants.shown = static_cast<uint32_t>(m_command.settings.view);
    constants.isNight = m_command.settings.isNight;
    constants.skyLight = std::pow(m_command.settings.skyLight, 2.2f); // as the sun's colour is taken
    constants.lightAmount = 0.1f + 0.45f * (constants.skyLight + std::pow(m_command.settings.sunlight, 2.2f));
    constants.natural = NaturalLightFrom(lights.Sun()[0], m_command.settings.isNight);
    constants.texelsPerPixel = m_depths.scale;
    constants.frame = ++m_frame;
    constants.raysAround = m_command.settings.quality == RayQuality::Low ? 1 : 2;
    constants.size[0] = m_depths.width;
    constants.size[1] = m_depths.height;
    constants.texelAngle = 2.0f * projection[3] / std::max(constants.area[3], 1.0f);
    constants.tones = lights.Tones();
    constants.colours = lights.Colours();
    constants.lampCount = static_cast<uint32_t>(lights.Lamps().size());
    std::ranges::copy(lights.Lamps(), constants.lamps);
    constants.glowCount = static_cast<uint32_t>(std::min(glows.size(), kMostRayGlows));
    std::ranges::copy(glows.first(constants.glowCount), constants.glows);
}

TextureBinding RayPasses::Exposure() const
{
    return Read(10, m_images.Last(kMeter + m_turn));
}

void RayPasses::TraceLight()
{
    const uint32_t width = m_depths.width;
    const uint32_t height = m_depths.height;
    const uint32_t now = m_turn ^= 1;
    const uint32_t before = now ^ 1;
    const auto get = [&](uint32_t image) { return m_images.Get(image, kRayLightFormat, width, height); };
    const TextureId traced[] = {get(kTracedSoft), get(kTracedSharp), get(kSurfaces + now)};
    const TextureId kept[] = {get(kSoft + now), get(kSharp + now)};
    const TextureId smooth[2][2] = {{get(kSmoothSoft), get(kSmoothSharp)}, {get(kSmoothSoft + 1), get(kSmoothSharp + 1)}};
    const TextureId light = m_images.Get(kLight, kRayLightFormat, 3 * width, height);
    const TextureId meter = m_images.Get(kMeter + now, kRayLightFormat, 1, 1);
    for (const TextureId each : {traced[0], traced[1], traced[2], kept[0], kept[1], smooth[0][0], smooth[0][1],
                                 smooth[1][0], smooth[1][1], light, meter})
    {
        if (each == TextureId::None)
            return;
    }
    const TextureId last[] = {m_images.Last(kSoft + before), m_images.Last(kSharp + before),
                              m_images.Last(kSurfaces + before)};

    std::memcpy(m_constants.lastProjection, m_last.projection, sizeof(m_last.projection));
    std::memcpy(m_constants.lastView, m_last.view, sizeof(m_last.view));
    const uint32_t effects = m_constants.effects & kRayLightEffects;
    m_constants.hasLast = m_last.isKnown && m_last.width == width && m_last.height == height &&
                          m_last.effects == effects && std::ranges::find(last, TextureId::None) == std::end(last);
    m_last = {true, width, height, effects};
    std::memcpy(m_last.projection, m_constants.projection, sizeof(m_last.projection));
    std::memcpy(m_last.view, m_constants.view, sizeof(m_last.view));

    const Rect area = Area();
    DrawCall trace = Make("rays.Trace", traced, area);
    trace.tracesRays = true;
    const TextureBinding tracedFrom[] = {Read(0, m_images.Last(kDepths)), Read(4, last[0]), Read(6, last[2])};
    Pass(trace, tracedFrom);
    const TextureBinding gathered[] = {Read(1, traced[0]), Read(2, traced[1]), Read(3, traced[2]),
                                       Read(4, last[0]),   Read(5, last[1]),   Read(6, last[2])};
    Pass(Make("rays.Gather", kept, area), gathered);
    const TextureId* from = kept;
    for (uint32_t i = 0; i < kSmoothings; ++i)
    {
        m_constants.step = 1 << i;
        const TextureBinding smoothed[] = {Read(1, from[0]), Read(2, from[1]), Read(3, traced[2])};
        Pass(Make("rays.Smooth", smooth[i % 2], area), smoothed);
        from = smooth[i % 2];
    }
    const auto time = std::chrono::steady_clock::now();
    const float seconds = std::chrono::duration<float>(time - std::exchange(m_lastMeter, time)).count();
    const TextureId lastMeter = m_images.Last(kMeter + before);
    m_constants.adaptation = lastMeter == TextureId::None || seconds > 0.5f ? 1.0f : 1.0f - std::exp(-seconds / 0.6f);
    const TextureBinding metered[] = {Read(1, from[0]), Read(2, from[1]), Read(3, traced[2]), Read(10, lastMeter)};
    Pass(Make("rays.Meter", {&meter, 1}, {0, 0, 1, 1}), metered);
    const TextureBinding joined[] = {Read(1, from[0]), Read(2, from[1]), Read(3, traced[2]), Exposure()};
    Pass(Make("rays.Join", {&light, 1}, {0, 0, static_cast<int32_t>(3 * width), static_cast<int32_t>(height)}), joined);
    m_picture = {light, m_depths.scene,
                 {m_constants.effects & kRayLightEffects, static_cast<uint32_t>(1.0f / m_depths.scale), width, height},
                 m_constants.natural};

    // What's mirrored later looks the light up in what's now this frame's.
    std::memcpy(m_constants.lastProjection, m_constants.projection, sizeof(m_constants.projection));
    std::memcpy(m_constants.lastView, m_constants.view, sizeof(m_constants.view));
    m_constants.hasLast = 1;
}

void RayPasses::Mirror(const RayMirror& mirror)
{
    DrawCall draw = Make("rays.Mirror", {&mirror.target, 1}, Area());
    draw.tracesRays = true;
    const TextureBinding textures[] = {Read(0, m_images.Last(kDepths)), Read(4, m_images.Last(kSoft + m_turn)),
                                       Read(6, m_images.Last(kSurfaces + m_turn)), Read(7, mirror.distances),
                                       Read(8, mirror.shines), Read(9, mirror.scene), Exposure()};
    Pass(draw, textures);
    if (m_command.settings.view == (mirror.isOfGlass ? RayView::Glass : RayView::Reflections))
        KeepMirrored(mirror.target, kRayLightFormat, m_depths.width, m_depths.height, 1);
}

void RayPasses::KeepMirrored(TextureId mirrored, Format format, uint32_t width, uint32_t height, uint32_t samples)
{
    m_mirrored = m_images.Get(kMirrored, format, width, height);
    if (m_mirrored == TextureId::None)
        return;
    if (samples > 1)
        m_backend.ResolveTexture(m_mirrored, mirrored);
    else
        m_backend.CopyTexture(m_mirrored, 0, 0, 0, 0, mirrored, 0, 0,
                              {0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)});
}

void RayPasses::MirrorInWater(const RayWaterCommand& command)
{
    BoundTargets scene;
    if (!m_isReady || !m_surfaces.Bind(command.targets, 0, &scene) || scene.colors[0] == TextureId::None ||
        scene.depth != m_depths.scene)
        return;
    const TextureId copy = m_images.Get(kScene, scene.formats[0], scene.width, scene.height);
    if (copy == TextureId::None)
        return;
    if (scene.samples > 1)
        m_backend.ResolveTexture(copy, scene.colors[0]);
    else
        m_backend.CopyTexture(copy, 0, 0, 0, 0, scene.colors[0], 0, 0,
                              {0, 0, static_cast<int32_t>(scene.width), static_cast<int32_t>(scene.height)});
    BoundTargets water;
    if (!m_surfaces.Bind(command.picture, 1, &water) || water.colors[0] == TextureId::None)
        return;
    m_constants.waterHeight = command.height;
    m_constants.waterSize[0] = static_cast<float>(water.width);
    m_constants.waterSize[1] = static_cast<float>(water.height);
    DrawCall draw = Make("rays.MirrorInWater", {water.colors, 1},
                         {0, 0, static_cast<int32_t>(water.width), static_cast<int32_t>(water.height)});
    draw.pipeline.targets[0] = water.formats[0];
    draw.pipeline.samples = std::max(water.samples, 1u);
    draw.tracesRays = true;
    const TextureBinding textures[] = {Read(0, m_images.Last(kDepths)), Read(4, m_images.Last(kSoft + m_turn)),
                                       Read(6, m_images.Last(kSurfaces + m_turn)), Read(9, copy), Exposure()};
    Pass(draw, textures);
    if (m_command.settings.view == RayView::Water)
        KeepMirrored(water.colors[0], water.formats[0], water.width, water.height, water.samples);
}

void RayPasses::AddSunbeams(const TargetStates& targets)
{
    constexpr uint32_t kNeeded = kRaysForOverhaul | kRaysForSun;
    BoundTargets bound;
    if (!m_isReady || (m_constants.effects & kNeeded) != kNeeded || m_command.settings.view != RayView::Off ||
        !m_surfaces.Bind(targets, 1, &bound) || bound.colors[0] == TextureId::None)
        return;
    const uint32_t width = (m_depths.width + 1) / 2;
    const uint32_t height = (m_depths.height + 1) / 2;
    const TextureId air[] = {m_images.Get(kAir, kRayLightFormat, width, height),
                             m_images.Get(kAir + 1, kRayLightFormat, width, height)};
    if (air[0] == TextureId::None || air[1] == TextureId::None)
        return;
    const Rect all = {0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    DrawCall trace = Make("rays.Air", {&air[0], 1}, all);
    trace.tracesRays = true;
    const TextureBinding tracedFrom[] = {Read(0, m_images.Last(kDepths)), Exposure()};
    Pass(trace, tracedFrom);
    for (uint32_t i = 0; i < 2; ++i)
    {
        m_constants.step = 1 << i;
        const TextureBinding smoothed = Read(1, air[i]);
        Pass(Make("rays.SoftenAir", {&air[i ^ 1], 1}, all), {&smoothed, 1});
    }

    DrawCall draw = Make("rays.MixAir", {bound.colors, 1},
                         {0, 0, static_cast<int32_t>(bound.width), static_cast<int32_t>(bound.height)});
    draw.pipeline.targets[0] = bound.formats[0];
    draw.pipeline.blend[0] = {1, kBlendOne, kBlendOne, kBlendAdd, kBlendOne, kBlendOne, kBlendAdd, kWriteColour};
    draw.pipeline.samples = std::max(bound.samples, 1u);
    const TextureBinding mixed = Read(1, air[0]);
    Pass(draw, {&mixed, 1});
}

void RayPasses::Show(const TargetStates& targets)
{
    BoundTargets bound;
    if (!m_isReady || m_command.settings.view == RayView::Off || !m_surfaces.Bind(targets, 1, &bound) ||
        bound.colors[0] == TextureId::None)
        return;
    DrawCall draw = Make("rays.Show", {bound.colors, 1},
                         {0, 0, static_cast<int32_t>(bound.width), static_cast<int32_t>(bound.height)});
    draw.pipeline.targets[0] = bound.formats[0];
    draw.pipeline.blend[0].writeMask = kWriteColour;
    draw.pipeline.samples = std::max(bound.samples, 1u);
    draw.tracesRays = true;
    const TextureId surfaces = m_images.Last(kSurfaces + m_turn);
    const TextureBinding textures[] = {Read(1, m_picture.texture), Read(3, surfaces), Read(4, m_images.Last(kSoft + m_turn)),
                                       Read(6, surfaces), Read(9, m_mirrored), Exposure()};
    Pass(draw, textures);
}

void RayPasses::EndFrame(bool ages)
{
    m_depths = {};
    m_picture = {};
    m_mirrored = TextureId::None;
    m_isReady = false;
    m_images.EndFrame(ages);
}
} // namespace render
