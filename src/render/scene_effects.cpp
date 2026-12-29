#include "render/scene_effects.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "thirdparty/smaa/AreaTex.h"
#include "thirdparty/smaa/SearchTex.h"

namespace render
{
namespace
{
// D3D11's and DXGI's numbers.
constexpr Format kDistanceFormat = 41; // R32_FLOAT
constexpr Format kDistanceRangeFormat = 34; // R16G16_FLOAT, which the card reads twice as fast as R32G32_FLOAT
constexpr Format kShadeFormat = 61;    // R8_UNORM
constexpr Format kEdgeFormat = 49;     // R8G8_UNORM
constexpr Format kWeightFormat = 28;   // R8G8B8A8_UNORM
constexpr Format kMirroredFormat = kRayLightFormat; // R16G16B16A16_FLOAT
constexpr uint8_t kBlendZero = 1;
constexpr uint8_t kBlendOne = 2;
constexpr uint8_t kBlendSourceColour = 3;
constexpr uint8_t kBlendWithoutSourceAlpha = 6;
constexpr uint8_t kBlendAdd = 1;
constexpr uint8_t kWriteAll = 0xF;
constexpr uint8_t kWriteColour = 7; // without alpha, which has how much each pixel glows
constexpr uint8_t kFilterPoint = 0;
constexpr uint8_t kFilterLinear = 0x14;
constexpr uint8_t kAddressClamp = 3;

// b0 of shaders/scene_depth.hlsli.
struct ScenePassConstants
{
    float area[4];
    float projection[4];
    int32_t direction[2];
    int32_t pixelsPerTexel;
    int32_t sampleCount;
};

// b0 of shaders/edges.hlsl.
struct EdgeConstants
{
    float size[4];
};

SamplerBinding SamplerFor(uint8_t slot, uint8_t filter)
{
    SamplerState state{};
    state.filter = filter;
    std::fill(std::begin(state.address), std::end(state.address), kAddressClamp);
    return {Stage::Pixel, slot, state};
}

struct PassSizes
{
    uint32_t width; // of the textures that the pass is worked out in
    uint32_t height;
    Rect whole; // the viewport in the scene's pixels, and in the pass's texels
    Rect area;
    ScenePassConstants constants;
};

constexpr int32_t kBlockSize = 4; // shaders/reflections.hlsl has the same

uint32_t BlocksIn(uint32_t texels)
{
    return (texels + kBlockSize - 1) / kBlockSize;
}

PassSizes SizesOf(const ScenePassCommand& command, const BoundTargets& bound)
{
    const uint32_t scale = command.isHalfSize ? 2 : 1;
    const auto perTexel = static_cast<float>(scale);
    const auto [x, y, across, down] = command.viewport;
    return {(bound.width + scale - 1) / scale,
            (bound.height + scale - 1) / scale,
            {static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(x + across),
             static_cast<int32_t>(y + down)},
            {static_cast<int32_t>(x / perTexel), static_cast<int32_t>(y / perTexel),
             static_cast<int32_t>(std::ceil((x + across) / perTexel)),
             static_cast<int32_t>(std::ceil((y + down) / perTexel))},
            {{x / perTexel, y / perTexel, across / perTexel, down / perTexel},
             {command.projection[0] + 1.0f, command.projection[1], command.projection[2], command.projection[3]},
             {},
             static_cast<int32_t>(scale),
             static_cast<int32_t>(command.samples)}};
}

Rect BlocksOf(const Rect& area)
{
    return {area.left / kBlockSize, area.top / kBlockSize, static_cast<int32_t>(BlocksIn(area.right)),
            static_cast<int32_t>(BlocksIn(area.bottom))};
}
} // namespace

SceneEffects::KnownDistances SceneEffects::KnownFor(const ScenePassCommand& command, const BoundTargets& bound)
{
    KnownDistances known{bound.depth, command.isHalfSize};
    std::copy(std::begin(command.viewport), std::end(command.viewport), known.view.begin());
    std::copy(std::begin(command.projection), std::end(command.projection), known.view.begin() + 4);
    return known;
}

DrawCall SceneEffects::Make(std::string_view pixelShader, TextureId target, Format format, const Rect& area)
{
    DrawCall draw = MakePass(area);
    draw.pipeline.vertex = m_shaders.Get("occlusion.FullVertex");
    draw.pipeline.pixel = m_shaders.Get(pixelShader);
    draw.pipeline.targets[0] = format;
    draw.pipeline.blend[0].writeMask = kWriteAll;
    draw.targets[0] = target;
    return draw;
}

void SceneEffects::Occlude(const ScenePassCommand& command)
{
    BoundTargets bound;
    if (!m_surfaces.Bind(command.targets, 1, &bound) || bound.colors[0] == TextureId::None ||
        bound.depth == TextureId::None)
        return;
    auto [width, height, whole, area, constants] = SizesOf(command, bound);
    const TextureId distances = m_images.Get(kDistances, kDistanceFormat, width, height);
    const TextureId shade = m_images.Get(kShade, kShadeFormat, width, height);
    const TextureId blurred = m_images.Get(kBlurredShade, kShadeFormat, width, height);
    const TextureId few = m_images.Get(kFewDistances, kDistanceFormat, BlocksIn(width), BlocksIn(height));
    if (distances == TextureId::None || shade == TextureId::None || blurred == TextureId::None || few == TextureId::None)
        return;
    const bool isSampled = bound.samples > 1;
    const TextureBinding sceneDepth{Stage::Pixel, isSampled ? ViewKind::Multisample : ViewKind::Flat, 0, 0,
                                    bound.depth};
    const auto pass = [&](DrawCall draw, TextureId shadeRead, TextureId fewRead)
    {
        const TextureBinding textures[] = {sceneDepth,
                                           {Stage::Pixel, ViewKind::Flat, 1, 0, distances},
                                           {Stage::Pixel, ViewKind::Flat, 2, 0, shadeRead},
                                           {Stage::Pixel, ViewKind::Flat, 3, 0, fewRead}};
        draw.textures = textures;
        SetPassConstants(m_backend, &constants, sizeof(constants), &draw);
        m_backend.Draw(draw);
    };

    DrawCall first = Make(isSampled ? "occlusion.DistancesOfSamples" : "occlusion.Distances", distances,
                          kDistanceFormat, area);
    first.textures = {&sceneDepth, 1};
    SetPassConstants(m_backend, &constants, sizeof(constants), &first);
    m_backend.Draw(first);
    m_known = KnownFor(command, bound);
    if (!command.isHalfSize)
        pass(Make("occlusion.FewDistances", few, kDistanceFormat, BlocksOf(area)), TextureId::None, TextureId::None);
    pass(Make("occlusion.Shade", shade, kShadeFormat, area), TextureId::None, few);
    constants.direction[0] = 1;
    pass(Make("occlusion.Blur", blurred, kShadeFormat, area), shade, TextureId::None);
    constants.direction[0] = 0;
    constants.direction[1] = 1;
    pass(Make("occlusion.Blur", shade, kShadeFormat, area), blurred, TextureId::None);

    DrawCall last = Make(isSampled ? "occlusion.DarkenSamples" : "occlusion.Darken", bound.colors[0],
                         bound.formats[0], whole);
    last.pipeline.samples = bound.samples;
    last.pipeline.blend[0] = {1,          kBlendZero, kBlendSourceColour, kBlendAdd,
                              kBlendZero, kBlendOne,  kBlendAdd,          kWriteColour};
    pass(last, shade, TextureId::None);
}

void SceneEffects::BeginReflections(const TargetStates& targets, bool isOfGlass, ShineNotes* notes)
{
    m_known = {};
    BoundTargets bound;
    if (!m_surfaces.Bind(targets, 0, &bound) || bound.colors[0] == TextureId::None || bound.depth == TextureId::None)
        return;
    const TextureId shine = m_images.Get(kSceneShine, kShineFormat, bound.width, bound.height, bound.samples);
    const TextureId tint = m_images.Get(kSceneTints, kShineTintFormat, bound.width, bound.height, bound.samples);
    if (shine == TextureId::None || tint == TextureId::None)
        return;
    const float none[4] = {};
    if (isOfGlass)
    {
        notes->glassDepth = m_images.Get(kGlassDepths, kGlassDepthFormat, bound.width, bound.height, bound.samples);
        if (notes->glassDepth == TextureId::None)
            return;
        m_backend.ClearColor(notes->glassDepth, none);
    }
    m_backend.ClearColor(shine, none);
    m_backend.ClearColor(tint, none);
    notes->isOn = true;
    notes->tint = tint;
    notes->isOfGlass = isOfGlass;
    notes->colour = bound.colors[0];
    notes->depth = bound.depth;
    notes->shine = shine;
}

void SceneEffects::Reflect(const ScenePassCommand& command, const ShineNotes& notes, RayPasses& rays)
{
    BoundTargets bound;
    if (!m_surfaces.Bind(command.targets, 1, &bound) || bound.colors[0] != notes.colour || bound.depth != notes.depth)
        return;
    auto [width, height, whole, area, constants] = SizesOf(command, bound);
    const TextureId shines = m_images.Get(kShines, kShineFormat, width, height);
    const bool tracesRays = command.tracesRays && rays.CanMirror(width, height);
    if (notes.isOfGlass && !tracesRays)
        return;
    if (tracesRays)
        constants.sampleCount = 0;
    const TextureId depth = notes.isOfGlass ? notes.glassDepth : bound.depth;
    const bool isKnown = std::exchange(m_known, {}) == KnownFor(command, bound) && !notes.isOfGlass;
    const TextureId distances =
        isKnown ? m_images.Last(kDistances) : m_images.Get(kMirrorDistances, kDistanceFormat, width, height);
    const TextureId blocks = m_images.Get(kBlockDistances, kDistanceRangeFormat, BlocksIn(width), BlocksIn(height));
    const TextureId mirrored = m_images.Get(kMirrored, kMirroredFormat, width, height);
    const TextureId blurred = m_images.Get(kBlurredMirrored, kMirroredFormat, width, height);
    const TextureId picture = m_images.Get(kPicture, bound.formats[0], bound.width, bound.height);
    for (const TextureId each : {shines, distances, blocks, mirrored, blurred, picture})
    {
        if (each == TextureId::None)
            return;
    }
    const bool isSampled = bound.samples > 1;
    if (isSampled)
        m_backend.ResolveTexture(picture, bound.colors[0]);
    else
        m_backend.CopyTexture(picture, 0, 0, 0, 0, bound.colors[0], 0, 0,
                              {0, 0, static_cast<int32_t>(bound.width), static_cast<int32_t>(bound.height)});

    const ViewKind sceneView = isSampled ? ViewKind::Multisample : ViewKind::Flat;
    const SamplerBinding smooth = SamplerFor(0, kFilterLinear);
    const auto pass = [&](DrawCall draw, std::span<const TextureBinding> textures)
    {
        draw.textures = textures;
        draw.samplers = {&smooth, 1};
        SetPassConstants(m_backend, &constants, sizeof(constants), &draw);
        m_backend.Draw(draw);
    };
    const TextureBinding ofScene[] = {{Stage::Pixel, sceneView, 0, 0, depth},
                                      {Stage::Pixel, sceneView, 2, 0, notes.shine}};
    if (!isKnown)
        pass(Make(isSampled ? "occlusion.DistancesOfSamples" : "occlusion.Distances", distances, kDistanceFormat, area),
             std::span(ofScene).first(1));
    pass(Make(isSampled ? "reflections.ShinesOfSamples" : "reflections.Shines", shines, kShineFormat, area),
         std::span(ofScene).last(1));

    const TextureBinding distancesRead{Stage::Pixel, ViewKind::Flat, 1, 0, distances};
    const TextureBinding shinesRead{Stage::Pixel, ViewKind::Flat, 3, 0, shines};
    if (tracesRays)
    {
        rays.Mirror({mirrored, distances, shines, picture, notes.isOfGlass});
    }
    else
    {
        pass(Make("reflections.Blocks", blocks, kDistanceRangeFormat, BlocksOf(area)), {&distancesRead, 1});
        const TextureBinding traced[] = {distancesRead, shinesRead, {Stage::Pixel, ViewKind::Flat, 4, 0, picture},
                                         {Stage::Pixel, ViewKind::Flat, 6, 0, blocks}};
        pass(Make("reflections.Trace", mirrored, kMirroredFormat, area), traced);
    }
    const auto blur = [&](TextureId from, TextureId to, int32_t across)
    {
        constants.direction[0] = across;
        constants.direction[1] = 1 - across;
        const TextureBinding textures[] = {distancesRead, shinesRead, {Stage::Pixel, ViewKind::Flat, 5, 0, from}};
        pass(Make("reflections.Blur", to, kMirroredFormat, area), textures);
    };
    blur(mirrored, blurred, 1);
    blur(blurred, mirrored, 0);

    DrawCall last = Make(isSampled ? "reflections.MixSamples" : "reflections.Mix", bound.colors[0], bound.formats[0],
                         whole);
    last.pipeline.samples = bound.samples;
    last.pipeline.blend[0] = {1,          kBlendOne, kBlendWithoutSourceAlpha, kBlendAdd,
                              kBlendZero, kBlendOne, kBlendAdd,                kWriteColour};
    const TextureBinding mixed[] = {ofScene[0], ofScene[1], distancesRead, shinesRead,
                                    {Stage::Pixel, ViewKind::Flat, 5, 0, mirrored},
                                    {Stage::Pixel, sceneView, 7, 0, notes.tint}};
    pass(last, mixed);
}

bool SceneEffects::LoadTables()
{
    if (m_areas == TextureId::None)
    {
        m_areas = m_backend.CreateTexture(
            {kEdgeFormat, TextureKind::Flat, AREATEX_WIDTH, AREATEX_HEIGHT, 1, 1, 1, false});
        if (m_areas != TextureId::None)
            m_backend.WriteTexture(m_areas, 0, 0, areaTexBytes, AREATEX_PITCH, AREATEX_SIZE);
    }
    if (m_searches == TextureId::None)
    {
        m_searches = m_backend.CreateTexture(
            {kShadeFormat, TextureKind::Flat, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, 1, 1, false});
        if (m_searches != TextureId::None)
            m_backend.WriteTexture(m_searches, 0, 0, searchTexBytes, SEARCHTEX_PITCH, SEARCHTEX_SIZE);
    }
    return m_areas != TextureId::None && m_searches != TextureId::None;
}

void SceneEffects::SmoothEdges(const SmoothEdgesCommand& command)
{
    BoundTargets bound;
    if (!m_surfaces.Bind(command.targets, 1, &bound) || bound.colors[0] == TextureId::None || bound.samples != 1)
        return;
    const uint32_t width = bound.width;
    const uint32_t height = bound.height;
    const Rect area{0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height)};
    const TextureId picture = m_images.Get(kPicture, bound.formats[0], width, height);
    if (picture == TextureId::None)
        return;

    TextureId edges = TextureId::None;
    TextureId weights = TextureId::None;
    if (command.isThorough)
    {
        edges = m_images.Get(kEdges, kEdgeFormat, width, height);
        weights = m_images.Get(kEdgeWeights, kWeightFormat, width, height);
        if (edges == TextureId::None || weights == TextureId::None || !LoadTables())
            return;
    }
    m_backend.CopyTexture(picture, 0, 0, 0, 0, bound.colors[0], 0, 0, area);

    const EdgeConstants constants{{1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height),
                                   static_cast<float>(width), static_cast<float>(height)}};
    const SamplerBinding samplers[] = {SamplerFor(0, kFilterLinear), SamplerFor(1, kFilterPoint)};
    const auto pass = [&](DrawCall draw, std::span<const TextureBinding> textures)
    {
        draw.textures = textures;
        draw.samplers = samplers;
        SetPassConstants(m_backend, &constants, sizeof(constants), &draw);
        m_backend.Draw(draw);
    };
    const TextureBinding textures[] = {{Stage::Pixel, ViewKind::Flat, 0, 0, picture},
                                       {Stage::Pixel, ViewKind::Flat, 2, 0, weights}};
    const char* last = "edges.SmoothQuickly";
    if (command.isThorough)
    {
        last = "edges.BlendEdges";
        const float none[4] = {};
        m_backend.ClearColor(edges, none);
        pass(Make("edges.FindEdges", edges, kEdgeFormat, area), std::span(textures).first(1));
        const TextureBinding tables[] = {{Stage::Pixel, ViewKind::Flat, 1, 0, edges},
                                         {Stage::Pixel, ViewKind::Flat, 3, 0, m_areas},
                                         {Stage::Pixel, ViewKind::Flat, 4, 0, m_searches}};
        pass(Make("edges.WeighEdges", weights, kWeightFormat, area), tables);
    }
    DrawCall draw = Make(last, bound.colors[0], bound.formats[0], area);
    draw.pipeline.blend[0].writeMask = kWriteColour;
    pass(draw, std::span(textures).first(command.isThorough ? 2 : 1));
}

void SceneEffects::EndFrame(bool ages)
{
    m_known = {};
    m_images.EndFrame(ages);
}
} // namespace render
