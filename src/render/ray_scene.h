#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "render/backend.h"
#include "render/geometry_cache.h"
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
    void Build(); // of what was noted since the last time
    void Clear() { m_notes.clear(); }

private:
    Backend& m_backend;
    ModelObjects& m_models;
    GeometryCache& m_geometry;
    std::vector<RayNote> m_notes;
    std::vector<RayInstance> m_instances; // kept for their memory
    std::vector<RayPlace> m_places;
};
} // namespace render
