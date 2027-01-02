#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include "render/backend.h"
#include "render/geometry_cache.h"
#include "render/glow_shape.h"
#include "render/kept_models.h"

// The scene that rays go through: all kept models around the eye, also those that aren't in the picture. The game notes
// them down with its command buffers.
namespace render
{
// A draw of a kept model as rays see it. All of it stays as long as the command buffer that it was noted in.
struct RayNote
{
    KeptModel* model;
    const float (*place)[4]; // as in KeptDraw
    uint32_t copies;         // or 0 for one that's placed by the first rows
    uint32_t indexCount;     // of one copy
    const StreamState* bones;
    const RaySurface* surface;
    float alphaReference; // 0 when it's solid all over, and below that as in RaySurface
    uint8_t mask;
    uint8_t cull; // as in PipelineState
};

class RayScene
{
public:
    RayScene(Backend& backend, ModelObjects& models, GeometryCache& geometry)
        : m_backend(backend), m_models(models), m_geometry(geometry)
    {
    }

    void Note(std::span<const RayNote> notes) { m_notes.insert(m_notes.end(), notes.begin(), notes.end()); }
    // Of what was noted since the last time. aims is whether rays are to be aimed at what shines around the eye.
    void Build(const std::array<float, 3>& eye, bool aims);
    std::span<const RayGlow> Glows() const { return m_glows; }
    void Clear() { m_notes.clear(); }

private:
    // One that shines, at all of its places.
    struct Candidate
    {
        uint32_t instance;
        float brightness;
        float score; // how much it counts where the eye is
        GlowShape shape;
    };

    GlowShape ShapeOf(const KeptModel& model, const RayInstance& instance);
    void AddCandidate(const KeptModel& model, const std::array<float, 3>& eye);
    void ChooseGlows();

    Backend& m_backend;
    ModelObjects& m_models;
    GeometryCache& m_geometry;
    std::vector<RayNote> m_notes;
    std::vector<RayInstance> m_instances; // kept for their memory
    std::vector<RayPlace> m_places;
    std::vector<Candidate> m_candidates;
    std::vector<RayGlow> m_glows;
    std::unordered_map<uint64_t, GlowShape> m_shapes; // by the revisions of both buffers
    uint32_t m_newShapes = 0;                         // of this frame
};
} // namespace render
