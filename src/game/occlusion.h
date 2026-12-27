#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/math.h"

struct ModelInstance;
struct RendererFrameBuffer;

namespace render
{
struct KeptModel;
} // namespace render

// Port-only: leaves out the models of the view that are wholly behind the level, before anything is recorded for them.
// The sort pass sketches the level as the frame before drew it, small and with distances only, for them to look at.

// The triangles of a model that nothing bends, with only their places.
struct ModelMesh
{
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<uint32_t, 3>> triangles;
    std::array<float, 3> low;
    std::array<float, 3> high;
};

// The mesh of a model's first indexCount indices, made when it's first asked for. Null when there's none or when the
// calling thread made enough of them in this frame; isFinal says whether asking again is no use.
std::shared_ptr<const ModelMesh> ModelMesh_Find(const render::KeptModel& model, uint32_t indexCount, bool* isFinal);

struct OccluderDraw
{
    std::shared_ptr<const ModelMesh> mesh;
    Matrix44 toWorld;
    bool showsFronts; // which are clockwise on the screen
    bool showsBacks;
};
using OccluderDraws = std::vector<OccluderDraw>;

struct ClipPoint
{
    float x, y, w;
};

// How far away the nearest surface is, for each of a few places of the screen.
class DepthSketch
{
public:
    void Begin(const Matrix44& viewProjection);
    void Draw(const OccluderDraw& draw);
    void Finish(); // before Hides
    // Whether everything between the corners is behind what was drawn.
    bool Hides(const std::array<ClipPoint, 8>& corners) const;

    bool IsEmpty() const { return m_isEmpty; }

private:
    static constexpr int32_t kWidth = 480;
    static constexpr int32_t kHeight = 272;
    static constexpr int32_t kTile = 8;
    static constexpr int32_t kTilesAcross = kWidth / kTile;
    static constexpr int32_t kTilesDown = kHeight / kTile;

    struct Point
    {
        float x, y; // in pixels
        float nearness;
    };

    void DrawClipped(const ClipPoint (&corners)[3], bool showsFronts, bool showsBacks);
    void DrawTriangle(const Point& a, Point b, Point c, bool showsFronts, bool showsBacks);

    Matrix44 m_toScreen{};
    bool m_isEmpty = true;
    std::vector<float> m_drawn;    // one over the distance, or 0
    std::vector<float> m_nearness; // the least of each pixel and those around it
    std::array<float, kTilesAcross * kTilesDown> m_least;
    std::array<float, kTilesAcross * kTilesDown> m_most;
    std::vector<ClipPoint> m_clip;
};

// One viewport's.
class Occlusion
{
public:
    static constexpr int32_t kSlices = 3;

    // Where the pass that draws a slice of the view notes the level's models for the next frame. It's emptied for that.
    OccluderDraws* BeginSlice(int32_t slice);
    void BeginFrame(const RendererFrameBuffer* buffer, int32_t viewport, const ModelInstance* level);

private:
    friend class OcclusionView;

    void DrawLevel(const Vec4& eye);

    OccluderDraws m_draws[kSlices];
    DepthSketch m_sketches[2]; // this frame's and the one before's, by turns
    int32_t m_turn = 0;
    const ModelInstance* m_level = nullptr;
};

// For one pass, which may draw with a projection that has only a part of the screen's height, unlike the sketches.
class OcclusionView
{
public:
    OcclusionView(const Occlusion& occlusion, const Matrix44& whole, const Matrix44& projection);

    // Whether the mesh is hidden now and, with the device's motion, was where that comes from.
    bool Hides(const ModelMesh& mesh, const Matrix44& toScreen, const float (*motion)[4]) const;

private:
    // y in the pass's clip space is the whole one's times the scale, and the offset times w.
    float WholeY(float y, float w) const { return (y - w * m_offset) / m_scale; }

    const Occlusion& m_occlusion;
    float m_scale;
    float m_offset;
};
