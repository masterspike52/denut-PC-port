#include "render/ray_scene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

namespace render
{
namespace
{
constexpr uint32_t kMostNewShapes = 16; // that a frame works out
constexpr size_t kMostShapes = 1 << 14;
constexpr float kLeastDistance = 5.0f; // in metres; what's nearer to the eye counts as if it were there
constexpr float kLeastBrightness = 0.02f;

// How a place makes a glow's shape bigger, and where it puts it.
RayGlow Placed(const GlowShape& shape, const RayPlace& place)
{
    const float (&rows)[3][4] = place.toWorld;
    RayGlow glow{};
    float lengths[3];
    for (size_t i = 0; i < 3; ++i)
    {
        glow.middle[i] = rows[i][0] * shape.middle[0] + rows[i][1] * shape.middle[1] + rows[i][2] * shape.middle[2] +
                         rows[i][3];
        lengths[i] = std::hypot(rows[0][i], rows[1][i], rows[2][i]);
    }
    glow.radius = shape.radius * std::max({lengths[0], lengths[1], lengths[2]});
    glow.power = shape.area * (lengths[0] * lengths[1] + lengths[1] * lengths[2] + lengths[2] * lengths[0]) / 3.0f;
    std::memcpy(glow.toWorld, rows, sizeof(glow.toWorld));
    return glow;
}
} // namespace

void RayScene::Build(const std::array<float, 3>& eye, bool aims)
{
    m_instances.clear();
    m_places.clear();
    m_candidates.clear();
    m_glows.clear();
    m_newShapes = 0;
    const StreamState* lastBones = nullptr;
    BufferSlice bones{};
    for (const RayNote& note : m_notes)
    {
        const ModelId id = m_models.Get(*note.model);
        if (id == ModelId::None)
            continue;
        if (note.bones && note.bones != lastBones)
        {
            lastBones = note.bones;
            const Memory memory{note.bones->buffer.data, note.bones->buffer.size, note.bones->buffer.revision};
            bones = m_geometry.Slice(m_backend, memory, note.bones->offset, UINT32_MAX, UploadKind::Raw);
        }
        const ModelVertexData& data = note.model->vertexData.data;
        RayInstance instance{};
        instance.model = id;
        instance.count = note.indexCount;
        if (note.bones)
        {
            if (bones.buffer == BufferId::None)
                continue;
            instance.bones = bones;
            instance.boneNumbers = data.bones;
            instance.boneWeights = data.weights;
        }
        instance.firstPlace = static_cast<uint32_t>(m_places.size());
        instance.placeCount = std::max(note.copies, 1u);
        instance.mask = note.mask;
        instance.cull = note.cull;
        instance.isOpaque = note.alphaReference <= 0.0f;
        instance.surface = *note.surface;
        instance.surface.alphaReference = note.alphaReference;
        if (note.alphaReference != 0.0f || note.mask == kRayMaskSky) // whose opacity says something else
            instance.surface.marked = 0.0f;
        instance.surface.shine = std::max(instance.surface.shine, instance.surface.marked);
        if (data.batched)
            instance.surface.copies = static_cast<uint32_t>(std::max(-note.place[kKeptBatchRow][1], 1.0f));
        const uint32_t first = note.copies ? static_cast<uint32_t>(note.place[kKeptBatchRow][2]) : 0;
        for (uint32_t i = 0; i < instance.placeCount; ++i)
        {
            RayPlace place;
            std::memcpy(place.toWorld, note.place + first + size_t{i} * 3, sizeof(place.toWorld));
            m_places.push_back(place);
        }
        m_instances.push_back(instance);
        if (aims && note.mask != kRayMaskSky && instance.surface.shine > 0.0f && instance.count >= 3)
            AddCandidate(*note.model, eye);
    }
    m_notes.clear();
    ChooseGlows();
    m_backend.BuildRayScene(m_instances, m_places);
}

GlowShape RayScene::ShapeOf(const KeptModel& model, const RayInstance& instance)
{
    const uint64_t key = uint64_t{model.vertices.revision} << 32 | model.indices.revision;
    if (const auto found = m_shapes.find(key); found != m_shapes.end())
        return found->second;
    if (m_newShapes == kMostNewShapes)
        return {};
    ++m_newShapes;
    if (m_shapes.size() >= kMostShapes)
        m_shapes.clear();
    const RaySurface& surface = instance.surface;
    const GlowShape shape = GlowShape_Of(model.vertices, surface.stride, surface.wholeFloats != 0, model.indices,
                                         instance.count, surface.copies);
    return m_shapes.try_emplace(key, shape).first->second;
}

// Of the last instance.
void RayScene::AddCandidate(const KeptModel& model, const std::array<float, 3>& eye)
{
    const RayInstance& instance = m_instances.back();
    const float reference = instance.surface.alphaReference;
    const bool isByOpacity = reference < 0.0f && (static_cast<uint32_t>(-0.5f - reference) & kSeeThroughByOpacity);
    const float brightness = instance.surface.shine * (isByOpacity || reference > 0.0f ? instance.surface.cover : 1.0f);
    if (!(brightness > kLeastBrightness))
        return;
    const GlowShape shape = ShapeOf(model, instance);
    if (!(shape.area > 0.0f))
        return;
    float score = 0.0f;
    for (uint32_t i = 0; i < instance.placeCount; ++i)
    {
        const RayGlow glow = Placed(shape, m_places[instance.firstPlace + i]);
        const float away = std::max(std::hypot(glow.middle[0] - eye[0], glow.middle[1] - eye[1], glow.middle[2] - eye[2]) -
                                        glow.radius,
                                    kLeastDistance);
        score = std::max(score, brightness * glow.power / (away * away));
    }
    m_candidates.push_back({static_cast<uint32_t>(m_instances.size() - 1), brightness, score, shape});
}

// The best ones, each of them with all of its places.
void RayScene::ChooseGlows()
{
    std::ranges::stable_sort(m_candidates, std::ranges::greater{}, &Candidate::score);
    for (const Candidate& candidate : m_candidates)
    {
        RayInstance& instance = m_instances[candidate.instance];
        if (m_glows.size() + instance.placeCount > kMostRayGlows)
            continue;
        instance.surface.isAimed = 1;
        for (uint32_t i = 0; i < instance.placeCount; ++i)
        {
            RayGlow glow = Placed(candidate.shape, m_places[instance.firstPlace + i]);
            glow.power *= candidate.brightness;
            glow.surface = candidate.instance;
            glow.triangles = instance.count / 3;
            glow.turn = instance.cull == kCullBackFaces ? -1.0f : instance.cull == kCullFrontFaces ? 1.0f : 0.0f;
            m_glows.push_back(glow);
        }
    }
}
} // namespace render
