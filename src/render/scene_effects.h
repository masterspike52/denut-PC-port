#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "render/backend.h"
#include "render/draw_state.h"
#include "render/passes.h"
#include "render/ray_passes.h"
#include "render/shader_library.h"
#include "render/shine.h"
#include "render/surfaces.h"

namespace render
{
// What the graphics options add to the scene: shade in its corners, itself in its shiny surfaces, and smoother edges once
// it's finished.
class SceneEffects
{
public:
    SceneEffects(Backend& backend, ShaderObjects& shaders, Surfaces& surfaces)
        : m_backend(backend), m_shaders(shaders), m_surfaces(surfaces), m_images(backend, kImageCount)
    {
    }

    void Occlude(const ScenePassCommand& command);
    void BeginReflections(const TargetStates& targets, bool isOfGlass, ShineNotes* notes); // off when there's no room
    void Reflect(const ScenePassCommand& command, const ShineNotes& notes, RayPasses& rays); // once those are drawn
    void SmoothEdges(const SmoothEdgesCommand& command);
    void EndFrame(bool ages); // lets go of the textures that haven't been drawn to for a while

private:
    enum Image
    {
        kDistances, // from the eye, in the size that the shade is worked out in
        kFewDistances, // some of them, spread evenly
        kShade,
        kBlurredShade,
        kSceneShine, // with as many samples as the scene, like the next two
        kSceneTints,
        kGlassDepths,
        kShines,     // these in the size that the reflections are worked out in
        kMirrorDistances,
        kBlockDistances, // the nearest and the farthest in each block of those
        kMirrored,
        kBlurredMirrored,
        kPicture,
        kEdges,
        kEdgeWeights,
        kImageCount,
    };

    // What kDistances has at the moment, for the reflections to use when they're worked out in the same size.
    struct KnownDistances
    {
        TextureId depth = TextureId::None;
        bool isHalfSize = false;
        std::array<float, 8> view{}; // the command's viewport and projection

        bool operator==(const KnownDistances&) const = default;
    };

    static KnownDistances KnownFor(const ScenePassCommand& command, const BoundTargets& bound);

    DrawCall Make(std::string_view pixelShader, TextureId target, Format format, const Rect& area);
    bool LoadTables();

    Backend& m_backend;
    ShaderObjects& m_shaders;
    Surfaces& m_surfaces;
    PassImages m_images;
    KnownDistances m_known;
    TextureId m_areas = TextureId::None; // SMAA's tables
    TextureId m_searches = TextureId::None;
};
} // namespace render
